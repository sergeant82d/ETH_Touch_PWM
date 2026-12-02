/*
  Name:    ESP32_S3_FanController_2inch.ino
  Board:   Waveshare ESP32-S3-Touch-LCD-2 (240x320 landscape, ST7789T3 + CST816D)
  Ethernet: W5500 on GPIO 9-14 (see pins.h), ESP32 core ETH driver

  2-channel PWM fan controller with:
    - DS18B20 local temperature probe (OneWire)
    - Tachometer RPM sensing on both fan channels
    - Onboard LCD dashboard (title bar shows the HA node name, tall RPM/probe
      bar gauges left+right, clock/IP/temp/readouts centered)
    - Built-in web server + config page
    - Two-way Home Assistant sync (push local telemetry, pull a network
      temperature sensor for failsafe blending)

  Code is split into modules for maintainability:
    pins.h            - all board/peripheral pin definitions
    config.h/.cpp     - persistent settings struct (LittleFS load/save)
    sensors.h/.cpp    - DS18B20, fan PWM curve, tach ISRs/RPM calc
    fan_network.h/.cpp - W5500 (core ETH driver), SNTP time, HTTP server
    display.h/.cpp    - LCD dashboard rendering
    mqtt.h/.cpp       - Home Assistant over MQTT (discovery, state, commands)
    web_server.h/.cpp - HTTP config page + AJAX telemetry endpoint
*/

#include <Arduino.h>   // the Arduino IDE adds this to .ino files automatically; PlatformIO does not
#include "pins.h"
#include "config.h"
#include "sensors.h"
#include "fan_network.h"
#if HAS_LCD
#include "display.h"
#include "touch.h"
#endif
#include "mqtt.h"
#include "web_server.h"
#include "sd_logger.h"

#include <LittleFS.h>
#include <TimeLib.h>
#include <WiFi.h>
#include <esp_task_wdt.h>

// Touch is compiled in wherever there's an LCD, unless a build overrides it
// with -DTOUCH_ENABLED=0 in its build_flags (the bench board runs with touch
// compiled out since 2026-10-21 - phantom presses, docs/TODO.md). The LCD
// itself is unaffected; HA and the web page still control it and the fans.
// This macro was once the diagnostic toggle for the overnight lockup
// investigation - RESOLVED: insufficient power (PC USB port couldn't
// sustain the LCD + Ethernet + SD card load), not touch/I2C, the original
// lead suspect. Confirmed by switching to external power. The diagnostic
// heap logging further down in this file is left in place as ongoing health
// telemetry rather than removed, since it's cheap and still useful.
#ifndef TOUCH_ENABLED
#define TOUCH_ENABLED HAS_LCD // the ESP32-S3-ETH build has no LCD/touch
#endif

// __FILE__ only reports each module's own filename when used inside a .cpp
// file - it can't see the main sketch's name from web_server.cpp or anywhere
// else. Defined once, here, at the actual source of truth; web_server.cpp
// displays this instead of trying to derive it via __FILE__.
// Update this string if the sketch is ever renamed.
const char* SKETCH_FILENAME = "ETH_Touch_PWM (PlatformIO, " BOARD_NAME ")";

// Non-blocking Wi-Fi connection handling.
// networkLoop() owns the WiFi backup: it calls WiFi.begin() when Ethernet is
// down and returns immediately. This helper only watches join progress, so
// loop() keeps running while the ESP32 WiFi driver connects.
static void wifiConnectionLoop() {
    static bool wasJoining = false;
    static unsigned long joinStartedMs = 0;
    static bool slowJoinLogged = false;

    const bool joining = isWifiJoining();
    if (joining && !wasJoining) {
        joinStartedMs = millis();
        slowJoinLogged = false;
    } else if (joining && !slowJoinLogged && millis() - joinStartedMs >= 30000) {
        Serial.println("WiFi: still joining after 30 s (loop() is still running)");
        slowJoinLogged = true;
    } else if (!joining && wasJoining && isWifiConnected()) {
        Serial.print("WiFi: connected, IP ");
        Serial.println(WiFi.localIP());
    }
    wasJoining = joining;
}

#ifdef WIFI_STANDALONE_SNIPPET
// Standalone non-blocking Wi-Fi connector for a WiFi-only test build.
// Enable with -DWIFI_STANDALONE_SNIPPET. loop() then calls this instead of
// networkLoop(), so it cannot fight the normal Ethernet/WiFi failover logic.
static void wifiStandaloneLoop() {
    static unsigned long lastAttemptMs = 0;
    static bool started = false;

    if (WiFi.status() == WL_CONNECTED) return;
    const unsigned long now = millis();
    if (started && now - lastAttemptMs < 10000) return;
    lastAttemptMs = now;

    if (!started) {
        WiFi.mode(WIFI_STA);
        started = true;
    } else {
        WiFi.disconnect();
    }
    WiFi.begin(config.wifiSsid, config.wifiPass);
}
#endif

void setup() {
    Serial.begin(115200);
    // Native USB (USB-Serial/JTAG): with the cable in a PC that isn't reading
    // the port (e.g. after a flash or a closed serial monitor), each write
    // retries 20x the TX timeout (100 ms default) - ~2 s per Serial.print.
    // That stalled loop() long enough to drop MQTT and the web page
    // (2026-09-27). 1 ms: output is dropped when nobody reads.
    // 1, not 0: 0 hangs core 3.0.x (global CLAUDE.md); fine on either here.
    Serial.setTxTimeoutMs(1);
    delay(2000);

    // NOTE: this partition scheme (app3M_fat9M_16MB, chosen for OTA support)
    // names its data partition "ffat", not the Arduino default "spiffs" -
    // must be passed explicitly or LittleFS.begin() fails to find it.
    // mountLittleFSWithRecovery() also force-reformats on genuine corruption,
    // since formatOnFail alone doesn't reliably catch that failure class.
    if (mountLittleFSWithRecovery()) {
        loadSettings();
    } else {
        Serial.println("Critical error: LittleFS mount/format failed.");
    }

    // networkInit() must come before displayInit(): drawTitleBar() (called
    // once inside displayInit() for the initial frame) now queries
    // Ethernet.linkStatus() for the network status dot. Querying it before
    // Ethernet.begin()/init() have actually run is an out-of-order SPI
    // transaction to a chip that isn't set up yet, and was observed to
    // corrupt the real initialization moments later - hardwareStatus()
    // came back 0 (no W5500 detected at all) and the IP stuck at
    // 255.255.255.255, even though the wiring/hardware was fine.
    networkInit();
    mqttInit();
#if HAS_LCD
    displayInit();
#endif
    sensorsInit();
#if TOUCH_ENABLED
    touchInit();
#else
    Serial.println("Touch disabled at build time (TOUCH_ENABLED=0).");
#endif

    applyTimeZone();
    // getNtpTime() sets the interval itself: 5 s until SNTP has the time,
    // then 300 s. A setSyncInterval(300) here overrode the first 5 s, so
    // after a power cut the clock waited 5 minutes (found 2026-10-04).
    setSyncProvider(getNtpTime);

    // Must come after displayInit() (shared SPI bus with MISO configured)
    // and after setSyncProvider() (so the boot-event log's timestamp can
    // benefit from a fresh sync attempt instead of always logging "notime").
    sdLoggerInit();

    Serial.print("DIAGNOSTIC: initial free heap = "); Serial.println(ESP.getFreeHeap());

    // Watchdog (2026-10-05): the board froze overnight (no log rows, no web, no
    // MQTT) until the reset button. If loop() doesn't come round for 30 s, the
    // board restarts itself; the BOOT event then reads "TASK_WDT" with the part
    // of loop() that was stuck (sdLoggerMarkStage). The core feeds it after each
    // loop(); the OTA upload and file downloads feed it themselves. 30 s is far
    // above the longest normal pass (~3 s).
    esp_task_wdt_config_t wdt = { .timeout_ms = 30000, .idle_core_mask = 1 << 0, .trigger_panic = true };
    esp_task_wdt_reconfigure(&wdt);
    enableLoopWDT();

    Serial.println("\n==================================================");
    Serial.println("System initialized and running.");
    Serial.println("==================================================\n");
}

// DIAGNOSTIC (2026-10-04): loop() stalled for minutes with the Ethernet cable
// out. Each part is timed; one taking over 500 ms is printed by name, and over
// 5 s also goes to the event log with the last stage inside it (2026-10-06:
// a 21 s pause at boot that only serial could have named).
static void slowCheck(const char* part, unsigned long startedMs) {
    char inner[12];
    strlcpy(inner, sdLoggerStage(), sizeof(inner));
    sdLoggerMarkStage("loop");
    unsigned long took = millis() - startedMs;
    if (took > 500) { Serial.print("SLOW: "); Serial.print(part); Serial.print(" took "); Serial.print(took); Serial.println(" ms"); }
    if (took > 5000) sdLogEvent("LOOP", String(part) + " took " + String(took / 1000.0, 1) + " s (last stage " + inner + ")");
}

void loop() {
    unsigned long t0;
    // --- Local temperature sampling + fan curve (every 1s) ---
    static unsigned long lastThermalSample = 0;
    if (millis() - lastThermalSample >= 1000) {
        lastThermalSample = millis();

        t0 = millis();
        sdLoggerMarkStage("probe");
        sampleLocalTemperature();
        slowCheck("probe", t0);
        evaluateSensorFailsafes();
        calculateFanCurve(blendedAverageC);
        sdLoggerUpdateSnapshot(); // keep the RTC last-known-state snapshot current
    }

    // --- Tachometer RPM calculation (strict 1s window) ---
    static unsigned long lastRPMCalcTime = 0;
    if (millis() - lastRPMCalcTime >= 1000) {
        unsigned long timeElapsed = millis() - lastRPMCalcTime;
        lastRPMCalcTime = millis();
        calculateRPMs(timeElapsed);
    }

#if HAS_LCD
    // --- Display refresh (full dashboard, every 2s) ---
    static unsigned long lastDisplayUpdate = 0;
    if (millis() - lastDisplayUpdate >= REFRESH_PERIOD_MS) {
        lastDisplayUpdate = millis();
        t0 = millis();
        sdLoggerMarkStage("dashboard");
        updateMainDashboardUI();
        slowCheck("dashboard", t0);
    }

    // --- Bar gauge fast refresh (every 200ms) ---
    // Independent of the 2s full refresh above - this is what makes the
    // near-limit bar flash (see display.cpp: resolveBarFill()) actually
    // read as a flash instead of crawling along at the slower cadence.
    static unsigned long lastBarRefresh = 0;
    const unsigned long BAR_REFRESH_PERIOD_MS = 200;
    if (millis() - lastBarRefresh >= BAR_REFRESH_PERIOD_MS) {
        lastBarRefresh = millis();
        refreshBarsOnly();
    }
#endif

    // --- Web traffic handling ---
    t0 = millis();
    sdLoggerMarkStage("web");
    webServerLoop();
    slowCheck("web", t0);

    // --- Home Assistant over MQTT (every pass; rate-limited inside) ---
    // State out, thresholds/override/network temperature in (mqtt.cpp).
    t0 = millis();
    sdLoggerMarkStage("network");
#ifdef WIFI_STANDALONE_SNIPPET
    wifiStandaloneLoop(); // WiFi-only test build; networkLoop() is not called
#else
    networkLoop(); // WiFi backup / hotspot (fan_network.cpp)
    wifiConnectionLoop(); // non-blocking join progress; never waits for WL_CONNECTED
#endif
    slowCheck("network", t0);
    t0 = millis();
    sdLoggerMarkStage("mqtt");
    mqttLoop();
    slowCheck("mqtt", t0);

    // --- Touch input (every 30ms) ---
    // Fast enough to feel responsive for slider dragging, without hammering
    // the I2C bus on every single loop() pass.
#if TOUCH_ENABLED
    static unsigned long lastTouchPoll = 0;
    const unsigned long TOUCH_POLL_MS = 30;
    if (millis() - lastTouchPoll >= TOUCH_POLL_MS) {
        lastTouchPoll = millis();
        t0 = millis();
        sdLoggerMarkStage("touch");
        handleTouchInput();
        slowCheck("touch", t0);
    }
#endif

    // --- SD card data logging ---
    // Internally rate-limited (per-minute rows, daily rollup on day change,
    // SD-absent retry every 15 s, card check every 10 s) - safe and cheap to call every iteration.
    t0 = millis();
    sdLoggerMarkStage("sd");
    sdLoggerLoop();
    slowCheck("sd", t0);

    // --- DIAGNOSTIC: heap logging (every 60s) ---
    // Testing the memory-overflow theory directly: a steadily declining
    // free-heap number that bottoms out around the same time as a lockup
    // would confirm a leak/fragmentation issue; a flat number right up
    // until a sudden freeze would rule memory out and point back to some
    // blocking call instead. Remove once the overnight lockup is resolved.
    static unsigned long lastHeapLog = 0;
    const unsigned long HEAP_LOG_PERIOD_MS = 60000;
    if (millis() - lastHeapLog >= HEAP_LOG_PERIOD_MS) {
        lastHeapLog = millis();
        Serial.print("DIAGNOSTIC: uptime=");
        Serial.print(millis() / 1000);
        Serial.print("s  freeHeap=");
        Serial.print(ESP.getFreeHeap());
        Serial.print("  minFreeHeap=");
        Serial.print(ESP.getMinFreeHeap());
        Serial.print(" (during "); Serial.print(heapLowStage());
        Serial.print(")  largestBlock="); Serial.print(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
        Serial.print("  psramFree="); Serial.print(ESP.getFreePsram());
        Serial.print("  ");
        Serial.println(networkDiagText()); // network, DNS, time sync (NTP after switches, 2026-10-04)
    }
}
