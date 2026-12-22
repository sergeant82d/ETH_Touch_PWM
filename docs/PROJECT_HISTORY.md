# Project history

How this project came to be, and what was learned (2026-09-27). Read this before starting
work; it saves re-discovering things.

## Current status - closed 2026-10-21, small v1.x releases since

- **Closed 2026-10-21; small v1.x releases since.** The closing wrap-up is
  `docs/Status_Reports/STATUS_REPORT_08.md`. Since the close the version comes from git tags:
  `v1.0.0` (the closed state), `v1.0.1` and `v1.1.0` (both 2026-12-02; see the Log). Open items
  (4 on 2026-12-20): `docs/TODO.md`. The status below is the state at the close.
- At the close everything was on `main` (last code commit `40c1b1`). Three builds: `waveshare_s3_lcd2`
  (Touch-LCD-2 + W5500 module), `waveshare_s3_lcd2_lite` (Touch-LCD-2 + W5500 Lite on the
  user's pins; touch compiled out, `-DTOUCH_ENABLED=0`), `waveshare_s3_eth` (ESP32-S3-ETH,
  no LCD). Settings version 11. Image ~1.49 MB (47.5 % of the 3 MB slot), free memory on
  Ethernet ~253 KB. The plain and eth builds are compile-checked only with the final code.
- Watchdog: a hung loop() restarts the board after 30 s and the BOOT event names where it hung
  (`docs/BOARDS.md`). The cause of the 2026-10-05 overnight freeze is still unknown (accepted).
- Event log (NET, MQTT, CONFIG, LOOP ...), self-heal restarts and Ethernet diagnostics:
  `docs/BOARDS.md`. Firmware audit: `docs/AUDIT_2026-10-06.md` (finished).
- **ESP32-S3-ETH (fan_controller_01, COM10):** fully tested up to 2026-09-28; not reflashed
  since, so it runs older firmware.
- **Touch-LCD-2 W5500 Lite boards (COM8/COM9/COM14/COM15 on different days):** the bench boards
  since 2026-09-29; everything since then was tested on them (`docs/TODO_DONE.md`).
- **Touch-LCD-2 (plain build):** flashed and works (user, 2026-10-04).
- **Home Assistant:** MQTT only; the network-temperature automation needs one action per
  controller name (`docs/MQTT.md`).
- Success criteria: `CLAUDE.md`. Setup of a new board: `docs/SETUP.md`.

## Origin

- Ported from the Arduino IDE sketch `ESP32_S3_FanController_2inch/` in
  https://github.com/sergeant82d/ESP32S3-Ethernet-Fan-Controller, commit `c23de85`.
  That repo stays as the Arduino reference; it is not changed from here.
- The repo held two versions of the main `.ino`:
  - `ESP32_S3_FanController_2inch.ino`: `TOUCH_ENABLED 0`, last changed 2026-09-16.
  - `TOUCH_ENABLED-COPY-INTO-ACTIVE-FILE...ino` (same content also in
    `ESP32S3-with-LCD_Remote-W5500-FanController/`): `TOUCH_ENABLED 1`, 2026-09-17.
  
  The touch version is newer and is what runs on the board, so it became `src/main.cpp`. Touch
  had been disabled only to chase overnight lockups, which turned out to be power (PC USB could
  not supply LCD + Ethernet + SD). External power fixed it.
- Changes from the Arduino source: `#include <Arduino.h>` added to `main.cpp`, and
  `SKETCH_FILENAME` (shown on the web page) set to "ETH_Touch_PWM (PlatformIO)". Nothing else.

## Build settings and why

Taken from the Arduino IDE Tools menu used for the working board:

| Setting | Value | PlatformIO |
|---|---|---|
| ESP32 core | 3.3.11 | pioarduino `55.03.311` (stock `espressif32` only has core 2.x) |
| Flash size | 16 MB | `board_upload.flash_size` |
| Partition scheme | 16M Flash (3MB APP/9.9MB FATFS) | `app3M_fat9M_16MB.csv` |
| PSRAM | OPI | `memory_type = qio_opi`, `-DBOARD_HAS_PSRAM` |
| USB CDC On Boot | Enabled | `-DARDUINO_USB_CDC_ON_BOOT=1` |

- **Partition scheme matters.** Settings live in LittleFS on the partition named `ffat`
  (`config.cpp`), which exists only in this scheme. A different scheme loses saved settings
  (login, MQTT, WiFi, ...) on the next flash. Its two 3 MB app slots are what OTA uses. The built table matches the board's: app0/app1
  3 MB, `ffat` at 0x610000.
- **SD library:** the Adafruit ST7789 library declares `SD` as a dependency, so PlatformIO
  installs the generic Arduino SD 1.3.0 and prefers it over the core's. `platformio.ini`
  points `SD` at the core's own library (3.3.11), as the Arduino IDE uses.
- Library versions are pinned to `Documents\Arduino\libraries` at the time of the port.

## Build environment gotchas (Windows)

- Windows long paths must be enabled (`LongPathsEnabled = 1`), or the 3.3.11 core fails to unpack.
- Build from PowerShell. pioarduino's tool installer refuses Git Bash ("MSys/Mingw is not
  supported") and the build then fails with `xtensa-esp32s3-elf-g++ not recognized`.
- "Firmware metrics can not be shown": console codepage; `chcp 65001` shows them.
- **USB serial stalls loop()** (found 2026-09-27): with the USB cable in a PC that isn't
  reading the port (after a flash, or a closed serial monitor), each `Serial.print` on the
  native USB-Serial/JTAG retries 20 x 100 ms. A dozen prints dropped the MQTT connection.
  `Serial.setTxTimeoutMs(1)` in `setup()` fixes it (output is dropped when nobody reads).
  1, not 0: 0 was fine on this core (3.3.11), but on core 3.0.x it wraps to ~4 billion
  retries and hangs every print (Wifi_Fan_Knob, 2026-09-28); 1 works on both.
  The Arduino builds still have it. Also: a test that waits for `<node>/status = online`
  right after a flash sees the retained message of the previous session; wait for a small
  `uptime` instead.
- `HTTPClientError` installing a library (PubSubClient, 2026-09-27) while curl downloads the
  same URL fine: download the archive, check its sha256 against the registry API, `pio pkg
  install --no-save -l file://<archive>`, then set its `.piopm` spec to the registry owner/id
  (e.g. `{"owner": "knolleary", "id": 89, "name": "PubSubClient", ...}`), or `pio run` tries
  to download it again.
- **`pio pkg install -l <lib>` rewrites `platformio.ini`** (drops every comment, and gives
  the `extends` environment its own `lib_deps`, which replaces the inherited list): always add
  `--no-save`, or add the library to `platformio.ini` by hand and just build (2026-09-28).
- Wifi_Fan_Knob is pinned to pioarduino 51.03.04 (core 3.0.4) and shares the one core
  folder with this project, so the first build after switching projects re-downloads the
  core (~3 min). Both are pinned by URL, so each gets its own version back.
- The board profile header reads "8 MB, No PSRAM"; that is the generic devkit description.
  The `platformio.ini` overrides apply.

## Size

The original port's criterion (close to the Arduino build):

| | Arduino IDE | PlatformIO (`be88824`) |
|---|---|---|
| Program | 549,279 B | ~566,700 B (+3 %) |
| Global variables | 26,956 B | 27,028 B |

The +17 KB was unexplained (likely build option differences); accepted as close. Since then
(2026-09-27, `firmware.bin`): ESP32-S3-ETH 1,358,144 B, Touch-LCD-2 1,390,736 B of the
3,145,728 B app slot; the ESP-IDF network stack (+246 KB) and WiFi (+466 KB) are most of the
growth. Current limit: `CLAUDE.md`, success criteria.

## Secrets

- Two Home Assistant tokens were once committed to the Arduino repo (a `HA_Token-6.txt` and
  one hard-coded in an old `.ino`). Both, and all other old tokens, were revoked 2026-09-27.
- Since MQTT Phase 3 the firmware needs no HA token; its stored copy is wiped at boot. The
  MQTT, web and WiFi passwords are entered on the web page and never sent back to it. The
  simulator's login is in git-ignored `tools/mqtt_secrets.json`, anything else secret in
  git-ignored `secrets.h`. Never commit tokens or passwords. Flash backups (they contain
  settings) live outside the repo (`../ETH_Touch_PWM_backups`).

## Log

- 2026-09-27: port created, builds, size close to the Arduino build (`be88824`). Comparing it
  on the board with the Arduino build (the original criterion 2) was overtaken by the MQTT
  work; the Touch-LCD-2 checks are now in `docs/TODO.md`.
- 2026-09-27: fixed the sensor-blackout failsafe (**untested on the board**). With both probes
  down, `evaluateSensorFailsafes()` set full duty but `calculateFanCurve(0)` ran right after
  and set duty 0 (0 °C < tMin), so fans stopped instead of running flat out. The check now
  lives in `calculateFanCurve()`. First deliberate change from the Arduino source; the Arduino
  repo still has the bug.
- 2026-09-27: MQTT replacement for the HA REST link designed (`docs/MQTT.md`); HA side
  verified with the simulator `tools/mqtt_sim.py`.
- 2026-09-27: MQTT Phase 1 (later tested on the ESP32-S3-ETH): settings version 5 (v4 files upgraded,
  settings kept), default node ID `fanController_xx` (MQTT off until changed), web page MQTT
  section, read-only sensors. NTP back to `pool.ntp.org`. Build: 582,995 B flash, 27,596 B
  RAM (+16 KB / +0.6 KB over `be88824`, mostly PubSubClient and the MQTT code).
- 2026-09-27: The Claude web handoff (`archive/web_changes.md`) turned out to be already in
  `c23de85`; its open questions are in `docs/TODO.md`.

- 2026-09-27: second board, Waveshare ESP32-S3-ETH (fan_controller_01), build
  `waveshare_s3_eth` (`docs/BOARDS.md`); flashed after a full flash backup. MQTT Phase 2
  (thresholds, override) and Phase 3 (REST removed, network temperature and daily summary over
  MQTT, stored HA token wiped) tested on it. Touch-LCD-2 still untested with any of this.
  Build sizes: Touch-LCD-2 574,839 B, ESP32-S3-ETH 544,455 B.

- 2026-09-27: web page rebuilt: `web/index.html` (layout from esp32-nut, left tabs, themes as
  CSS variables) compiled in, JSON API under `/api`, web login (settings version 6, v4/v5
  files upgraded), OTA with a board-name check. The `client.print` page is gone. Tested on the
  ESP32-S3-ETH, including two OTA installs (607 KB in ~2.5 s, back in ~9 s). Screenshots:
  headless Edge (`msedge --headless=new --screenshot=... --window-size=W,H URL`; its minimum
  width is ~500 px, narrower shots are cropped, not reflowed).

- 2026-09-27: time zone picker (settings version 7: `tzName`, `tzPosix`). The clock stays in
  local time for the rest of the firmware; `getNtpTime()` converts UTC with the POSIX rule
  at each sync, so daylight saving follows within 5 minutes. `tzOffset` is only a fallback.

- 2026-09-27: Ethernet moved from the Arduino Ethernet library (own socket stack) to the
  core's ETH driver (lwIP): `NetworkServer`/`NetworkClient` for web and MQTT, SNTP instead of
  the UDP NTP code (and its first-packet retry). Unique MAC per board. Image +246 KB (network
  stack), still ~28 % of the app slot. Gotchas: our `network.h` shadowed the core's
  `Network.h` on case-insensitive Windows (renamed `fan_network.h`); `ETH.h` includes
  "Network.h" in quotes, so the library finder misses it (`-I${PROJECT_PACKAGES_DIR}/...`
  in build_flags; `${platformio.packages_dir}` there loses its backslashes); SNTP must start
  after the link is up (started earlier, its first lookup fails and it backs off).

- 2026-09-27: WiFi backup + setup hotspot + device name (settings version 8), WiFi tab like
  Wifi_Fan_Knob's. State machine in `networkLoop()` (fan_network.cpp). Image 1.32 MB (WiFi
  stack +466 KB), 42 % of the app slot. Failover tested with the cable pulled and back.
- 2026-09-27: Ethernet DHCP option (settings version 9; new boards start on DHCP, upgraded ones
  keep their static address) and the fan channel table; both tested by the user. HA cleanup
  (Phase 4) done by the user. Docs and success criteria updated (Phase 5).

- 2026-09-29: Third build `waveshare_s3_lcd2_lite` (W5500 Lite, user's pins; GPIO 19/20 are
  USB and must stay free). First-time setup: Setup tab while no login is set (one form, one
  restart, suggested name from the MAC) and an LCD setup screen with QR codes. Flash reads over
  these boards' USB fail with the esptool stub; `--no-stub` works, slowly. esptool's progress bar
  crashes when its output is captured on Windows: set `PYTHONIOENCODING=utf-8`.
- 2026-10-04: Network: WiFi joins at once without a W5500 (was 30 s) and the hotspot waits
  for a WiFi join. **lwIP has one global DNS server:** network switches can leave it wrong and
  SNTP then can't resolve pool.ntp.org; the firmware now sets the network's DNS again and
  restarts SNTP after every switch. **`MDNS.end()` panics** (LoadProhibited in mdns_free) once
  the setup hotspot has been on and off (it follows the deleted AP netif): mDNS is started
  once and renamed with `mdns_hostname_set()`. **TimeLib:** `setSyncInterval(300)` right after
  `setSyncProvider()` overrode the provider's own 5 s retry, so after a power cut the clock
  waited ~5 minutes. "SLOW: <part> took N ms" in main.cpp finds loop() stalls.
- 2026-10-04: LCD: the CST816D reads taps 30-60 px low near the top edge (centre is accurate);
  the gear's touch area is the whole top-right corner. Closing a full-screen page must wipe
  and redraw the whole dashboard (its own redraws leave gaps). LCD standby (HA switch).
- 2026-10-04: Fans: curve input averaged ~30 s, hysteresis, rate limit; per-fan RPM offset by
  an integral trim on averaged RPMs (single tach readings jump 60-120 RPM). Settings v10; an
  upgrade used to reset `ethDhcp` for every older file (now only before v9).
- 2026-10-05: The board froze overnight (no crash, no log rows until the reset button): a 30 s
  task watchdog on loop() now restarts it, and the RTC snapshot keeps the running part of
  loop() and the heap for the BOOT event. Tested with a deliberate hang. **pyserial resets the
  board** on open/close unless DTR and RTS are set low before `open()`.
- 2026-10-05: **The CST816D reports phantom taps** (0.2-0.6 s, mostly one row) in bursts
  16-25 s after the backlight goes off, ~19 in 2 minutes; very rarely with it on. They woke
  the standby screen; now a 1 s press wakes it. Anything touch-triggered that matters needs a
  hold (Restart on the QR page: 2 s).
- 2026-10-05: Override Cancel looked broken: after the override the smoothed curve eased down
  from 100 % at 0.5 %/s (~2.5 min). An override's end now jumps to the curve's speed.
- 2026-10-05: LCD flicker gone: each dashboard part caches what it drew and redraws only on a
  change; bars draw over their old fill instead of clearing to black. `clearScreen()` bumps a
  generation counter that makes everything draw once after a full-screen page.
- 2026-10-05: Web: Network and WiFi tabs merged, System tab reordered, Restart button; LCD
  Override has - / + (held = repeat) instead of the slider.
- 2026-10-06: Overnight: watchdog restart at 03:16 `stage=network` while HA rebooted after its
  backup; 05:57 the board went 73 min without MQTT (HA/Mosquitto logs clean: the board thought
  it had no network). NET/MQTT/CONFIG events and a self-heal restart added. HA history CSVs are
  in UTC (local is UTC-5 in summer).
- 2026-10-06: **Both networks are on one subnet**, so after Ethernet returns lwIP keeps a new
  connection on WiFi while WiFi is up; MQTT now moves once, when the WiFi backup goes off.
  Log the connection's local address, not the preferred network.
- 2026-10-06: Memory: no leak. The WiFi backup's driver takes ~110 KB, which explains the
  143-147 KB lows; a WiFi scan holds ~30 KB until collected (now dropped after 30 s). Target
  ~200 KB on Ethernet, ~120 KB on WiFi.
- 2026-10-06: Ethernet without an address: DHCP restarted after 20 s and every 3 min, then a
  backed-off restart without WiFi. The DHCP client state (`esp_netif_dhcpc_get_status`) and the
  W5500's PHYCFGR (`esp_eth_ioctl(ETH.handle(), ETH_CMD_READ_PHY_REG)`, register 0x2E << 16)
  go into the NET events. Time to address comes from the driver events: loop() can be busy
  when it polls (MQTT's first connect sends ~30 discovery messages, 3 s).
- 2026-10-06: LCD top-bar icons (1-bit, 16 x 16, `drawBitmap()`), no LVGL needed; the design
  note is `docs/LCD_DESIGN.md`.
- 2026-10-07: **The W5500 Lite resets itself / talks garbage.** 18:04 a 2 s link drop left
  17 h without an address: PHYCFGR read `0xBF`, OPSEL clear = the chip's power-on value, its
  whole setup lost. 16:45 a watchdog restart `stage=probe` was really the W5500 driver's
  receive task (priority 15) looping on SPI reads (`w5500_get_rx_received_size` reads until
  two reads agree) and starving loop(). Found with the crash dump the core keeps in flash
  (`coredump` partition, on by default in the Arduino core); `esp_core_dump_get_summary()`
  now puts it in the BOOT event. A lease not renewed for hours lets the router give the
  address away.
- 2026-10-07: **MQTT with Nagle off** (`net.setNoDelay(true)` after connect, `mqtt.cpp`).
  TCP's Nagle algorithm holds back a small message while an earlier one is still waiting for
  its acknowledgement, to bundle it with the next. The broker delays its acknowledgements on
  purpose (tens to hundreds of ms, hoping to piggyback them on a reply), so each side waits
  for the other. After every connect the board sends ~30 small discovery messages in a row,
  each waiting its turn: 8.9 s (21 s once), with loop() stuck in the send, so LCD, touch and
  web stalled (fans not: PWM is hardware). With Nagle off each message goes out at once; the
  cost, a few more small packets, is nothing on a LAN. Discovery 2.6 s on the first boot,
  0.1 s on the two since (COM15, 2026-10-07; timed in the `discovery sent in` MQTT event).
  2026-10-08: not the whole story. Two later boots took 2.7 s and 8.7 s, and one stalled
  8.5 s on the first state publish instead; always the first burst right after boot. ~8 s
  fits TCP retransmit waits (a lost packet) better than Nagle. Still open (`docs/TODO.md`,
  audit 4.1). Nagle stays off: it costs nothing here.
- 2026-10-08: **Full flash read of COM15 fails** at 0x10A000 with esptool's stub ("Packet
  content transfer stopped", any baud: 0x10A000, 0x10E000, 0x185000; on 2026-10-10
  0x83000, 0xAD000, 0x185000, so not always the same ones). Those blocks read fine with `--no-stub` (slow, ~15 kbit/s). Read the rest with
  the stub and only the failing blocks without it (scratchpad script `backup_flash.py`, kept
  in the session only; the method is the point).
- 2026-10-08: **SD writes are checked** (audit 3.1/3.2). The Arduino `File` layer ignores
  the result of its final flush (core `vfs_api.cpp`), so `f.print(); f.close();` "worked" on
  a card that was gone. `sdAppendChecked()` uses `fopen("/sd...")`, `fwrite`, `fflush`,
  `fsync`, `fclose` and checks each. The internal buffer is deleted only when all of it is
  on the card; the drain stays one pass (1 KB took under a second on COM15; a full
  200 KB buffer is not measured).
- 2026-10-08: **Day's hi/lo in RTC memory** (audit 3.6). `RTC_NOINIT_ATTR` variables can
  move between builds, so the magic word and the date sit in one struct with the values
  (`DailyRtc`); a build that moves or changes it starts the day over instead of reading
  garbage. Flashing over USB keeps RTC memory (the BOOT event after a USB flash still had
  `lastState`, when the layout hadn't moved).
- 2026-10-08: **`daily.csv` kept for good; the all-time record is derived** (audit 3.3).
  One row a day is ~30 KB a year, so the 30-day purge (a delete-then-rewrite) went. The
  record is recomputed from every daily row and swapped in through `alltime.tmp` (FAT
  `rename` won't overwrite: remove, then rename). Nothing reads the old record, so it can't
  carry damage forward. The download adds the column names to old files that lack them
  (`daily.csv` from before 2026-09-28): the listed size is smaller than the download.
- 2026-10-08: **First MQTT connection after a boot stalls; connect 15 s later.** ~80 restarts
  from an MQTT test script (Restart button), each boot's events read back. Connecting at
  the address: 70-90 % of boots stalled one send 1-10 s (2.5-3, ~4.5, 8.5, 10 s = gave up),
  0.1-0.4 s into the first burst (discovery, subscribe, first state). Steps of ~3 s = lwIP
  resending after `CONFIG_LWIP_TCP_RTO_TIME` 3000 ms, then doubling. Ruled out, one test
  each: W5500 SPI at 10 vs 20 MHz; the W5500 driver's 200 us send timeout (raised to the
  10 Mbps 1500 us through `mac->set_speed()`); a 5 ms gap between messages; the broker
  (a PC's 35-message bursts: 40-50 ms every time, also reconnecting under the same client
  ID without a goodbye); a fixed local port (random per boot); Ethernet itself (WiFi
  stalled the same way). Pings went through during a stall. Connecting 5 s after the
  address: 3 of 7 stalled; 15 s or more: 0 of 16. So the board waits 15 s
  (`NET_SETTLE_MS`). Cause still unknown; something in the board's first seconds online.
- 2026-10-08: **No W5500 at boot crashed the board in a loop** (`assert failed:
  xQueueSemaphoreTake`, from `NetworkServer::begin()`): WiFi starts later and ETH never
  started, so the lwIP stack didn't exist yet. `Network.begin()` before `server.begin()`.
  Found by switching Ethernet off in a test build; the board was down ~15 min, a test that
  should have been watched from its first boot.
- 2026-10-10: **Gauge ranges are settings** (settings version 11: `fanMaxRpm[4]` appended, v10
  files upgraded, each fan starting at the old fixed 2200). The temperature bars' range already
  lived in the settings (`tempGaugeMinF/MaxF`, in F) but nothing could change it; now the web
  page (Fan Control) and HA do. `fanRpmGaugeMax` is unused (kept for the layout). HA gets the
  gauge range in °F, its stored unit, and converts it to the user's unit itself.
- 2026-10-10: **`daily.csv` rebuilt** from the minute logs (`tools/rebuild_daily.py`), 2026-09-27
  to 10-09; copied to the card on the PC. 10-09 came out identical to the firmware's own row
  (the check that the script works the same way). The all-time record was recalculated on
  card-in. Old file and logs: `ETH_Touch_PWM_backups/daily_rebuild_2026-10-10/`.
- 2026-10-10: **Web request limits** (audit 5.1): 3 s for all header lines, 512 characters
  per line, 60 s per page or download, and a short `client.write()` ends the send.
  `client.setTimeout(2000)` stays: it also bounds each write, which the core retries while
  the client's window is full (a slow reader was dropped after ~15 s that way). The board
  sends ~200 KB/s on Ethernet (W5500 Lite, 20 MHz SPI).
- 2026-10-10: **Audit 5.2/5.3**: the spillover buffer's size is cached (`spillBytes`, -1 =
  measure on the next ask), and uptime comes from `esp_timer_get_time()` (`uptimeSeconds()`,
  sd_logger.h); the RTC restart record stores seconds (`SNAPSHOT_MAGIC` bumped, so the first
  boot after the flash says "no prior state"). Only uptime shown as a number needed it:
  `millis()` differences are wrap-safe.
- 2026-10-10: **No-card retry measured** (audit 3.4): `SD.begin()` with an empty slot holds the
  loop 0.5-1.0 s, every 15 s (timed from the PC through /api/status; the audit estimated
  1-1.5 s from the driver code).
- 2026-10-10: **SD at 16 MHz** (was 4 MHz, audit; on trial). COM15, three runs each: month log
  380 KB 1.75 -> 1.21 s, Sept log 105 KB 0.52 -> 0.33 s, a History day 1.39 -> 1.2 s (that
  one is mostly the line-by-line parsing); file identical. Downloads now ~315 KB/s, so the
  card was the limit before. `SD_CLOCK_HZ` in sd_logger.cpp; back to 4 MHz if a card
  misbehaves.
- 2026-10-10: **LCD woke itself in the dark** 4 times in 5 days despite the 1 s hold, twice
  exactly 56 s after HA turned it off. The hold counted any two consecutive finger-down
  readings, so two phantom taps on either side of a busy loop() could add up to 1 s; now a
  gap over 150 ms restarts it, and each wake logs `DISPLAY wake press: ...`. A real 1 s hold
  read 35 times at one exact point (x 168 y 136), so a still position does not mark a phantom.
- 2026-10-15/17: **Phantom band.** The CST816D's phantoms sweep along one line (y 109-130 in
  screen space, sliding in x; the chip even reports slide gestures), likely a faulty sense line.
  Readings at y 105-133 now count as no finger; nothing on the dashboard or QR page is
  touch-active there, and - / + keep their upper halves. Blocked up to 2926 readings an hour.
  The chip's event flag (XposH bits 7-6) and gesture code don't tell a finger from a phantom:
  real presses came as "down" or "contact", a phantom even reported a long press (0x0C).
  Override panel: only Keep On confirms (+ sat on the phantom row and confirmed a phantom
  override); Manual Control locked 1 s after an override action (Cancel overlaps it);
  Cancel / Keep On touch areas reach the bottom of the screen (presses read 20-40 px low).
- 2026-10-14: **Firmware version.** `__DATE__ __TIME__` in web_server.cpp only updated when
  that file was recompiled, so a page-only change kept an old date. `tools/build_info.py`
  (`extra_scripts = pre:`) writes `src/build_info.cpp` (git-ignored) on every build:
  `BUILD_INFO` = "YYYY-MM-DD HH:MM, commit <short hash>[ + changes]" (`git status
  --untracked-files=no`). Used by `/api/status` (System tab), the BOOT event and HA discovery
  (`sw_version`). Commit first, then flash, so the board shows a clean hash.
- 2026-10-14: the clock fix tested after a long uptime (28.7 h): the BOOT event, written before
  the network time arrives, still carries the remembered time (~3 min slow); everything after
  the first SNTP sync is right. Read BOOT times after a flash with that in mind.
- 2026-10-13: **Phantom presses also hit buttons on the lit screen.** 45 s after HA's morning
  routine turned the LCD on, one started the override at 100 % (45 min until the user noticed);
  a phantom wake at 04:40 stayed lit 12.5 min because more phantoms reset the 5 min timer.
  Many phantoms come ~45-56 s after the backlight switches. LCD overrides now stop after 60 s
  unless confirmed, and log the press position.
- 2026-10-13: **Touch release debounce.** One empty or failed reading of the CST816D in the
  middle of a tap looked like lift + new press: a tap that stopped the override started it
  again. Lifted = 2 empty readings in a row (60 ms at the 30 ms poll).
- 2026-10-13: **TimeLib vs SNTP after a reset.** `time()` survives a reset, kept by the RTC
  timer, which drifts ~1 % of the uptime (12.5 min slow after 21 h, 7 min fast after the
  5 min flash read). `getNtpTime()` accepted it and TimeLib re-read only every 300 s, so the
  log was wrong for up to 5 min although SNTP had fixed the system clock within seconds. The
  SNTP callback (its own task) sets a flag; `networkLoop()` calls `setSyncProvider()`, which
  re-reads at once.
- 2026-10-13: one MQTT first-connect stall (8.7 s) at a power-on boot (10-12 12:13), despite
  the 15 s wait: the first in ~20 boots since the fix. Noted only.
- 2026-10-12: **Phantom presses are whole 1 s presses.** Two more self-wakes after the 150 ms
  rule (10-10 22:35, 53 s after off; 10-12 03:29, 2.4 h after off), each 34-35 readings with
  no gap, on one row (y 124-126) at the right side. So no hold rule can tell them from a
  finger; instead a touch wake goes dark again after 5 min without a touch
  (`TOUCH_WAKE_IDLE_MS`, display.cpp). HA and web "on" are not timed.
- 2026-10-10: after the ~5 min full flash read, the board's first boot logged events ~7 min
  fast until NTP set the clock (the time kept through the reset drifted while the chip sat in
  the ROM loader). Only the event times; harmless.

- 2026-10-21: **Touch compiled out on the bench board** (user decision after two weeks of
  phantom presses): `TOUCH_ENABLED` is now a build switch - the environment adds
  `-DTOUCH_ENABLED=0` (waveshare_s3_lcd2_lite) and main.cpp defaults it to `HAS_LCD` only
  when the build doesn't set it. Every touch call site already sat behind the macro, so
  nothing else changed; the linker drops `handleTouchInput()` and touch.cpp when
  unreferenced (verified: the lite image has no touch strings). The LCD itself is untouched
  and still follows HA/web; the LCD wake, the override panel and the QR page are touch-only
  and gone from the LCD. Checked on COM15 by the user (OTA install, taps in many places
  ignored) and Claude (BOOT/NET/MQTT clean, heap 253 KB). UNTESTED: the other two builds
  (compile only, behavior unchanged).

- 2026-10-27: **Official MQTT icon** (small change after the close, user request): the LCD
  top bar's homemade MQTT icon replaced by the official one (github.com/mqtt/mqttorg-graphics,
  `svg/mqtt-icon-transparent.svg`; free to use, no endorsement implied). The SVG is a rounded
  square cut by three rings centred on its bottom-left corner; it was rasterised to 14 x 14
  (8x8 supersampling, 50 % threshold, corner pixels cleared to hint at the rounding) inside
  the 16 x 16 box. Gotcha: the icons exist twice - `ICON_MQTT` in display.cpp and
  `LCD_ICONS.mqtt` in web/index.html (the web page's LCD preview); change both. Old vs new:
  `docs/images/mqtt_icon_preview.png`. Checked on COM15 by the user (LCD and web) and Claude.
  Full flash backup failed: block 0x185000 needed `--no-stub` again, and after a few stalled
  reads COM15 dropped off USB until replugged (twice); the user chose to flash without it.
- 2026-12-02: **Firmware version from git tags** (user request, after the close): first tag
  `v1.0.0` on 8b15e15. `tools/build_info.py` now also writes FW_VERSION (`git describe`),
  FW_MAJOR/MINOR/PATCH, FW_VERSION_NUM, FW_BRANCH and FW_BUILD_NUMBER (git-ignored
  `.build_number`, this PC only) into `src/build_info.cpp`. They are constants, not macros, so a
  new build number recompiles one file. Shown on the System tab, in HA's `sw_version`, the BOOT
  event; OTA finds `@@VER=...@@` in the image and reports from -> to (newer / OLDER / same),
  never refusing, so rollbacks stay one upload (docs/BOARDS.md). Checked on COM15 (USB flash):
  System tab and HA by the user, BOOT event and /api/status by Claude; OTA message UNTESTED.
  Gotchas on the way:
  - The VS Code **ESP Crash Decoder** extension (jason2866.esp-decoder) is a serial monitor:
    while connected it holds COM15 ("Access is denied" on upload). Disconnect it to flash.
  - The upload button builds `default_envs` (waveshare_s3_lcd2), the wrong pins for COM15; USB
    flashing has no board-name check, so always `-e waveshare_s3_lcd2_lite` for COM15.
  - esptool could not reset the running firmware into download mode (no serial data); hold BOOT
    while plugging in. Afterwards esptool's hard reset brought it back into download mode again;
    `--after watchdog-reset` (or a replug) starts the firmware.
  - **Full flash backup works now** with `tools/backup_flash.py` (board already in download
    mode): 256 KB reads with the stub, a stalled read is split down to 512 bytes. 31 splits, all
    at 0x16F000-0x185000 and 0x46F000-0x470000 (the same data in both app slots, so it is the
    data, not the chip). Backup: `D:\Backups\ETH_Touch_PWM\COM15-20261202\flash_16MB.bin` + .sha256.
- 2026-12-02: **LCD dashboard layout, v1.1.0** (user, one change at a time on COM15):
  Manual Control's outline only around "Manual / Control" (`MANUAL_BOX_OFFSET`, touch area
  still `MANUAL_BTN_*`); the temperature scale left the button: 12pt "C" left of the clock and
  "F" right of it, the one in use green, the other `ICON_GREY`; the big number is 2x wide by 3x
  tall (`TEMP_SCALES`; the 112 px column is too narrow for 3x3, so it can only grow taller);
  bars 27 px with semicircular ends. Gotchas:
  - Adafruit GFX draws a true half-circle end (radius w/2) only on an odd width (it needs a
    centre column), hence 27, not 28.
  - The letters sit 4 px outside the centre column: the bar value labels' wipe (drawBarLabel)
    ends at x 95 and starts at 225, so that is as close to the bars as they can go. The clock
    and temperature only clear the centre column, so the letters clear their own old spot when
    they move (clock too wide to fit between them: 10:00-12:59 on the 12-hour clock).
  - The web preview's canvas metrics depend on textBaseline: measure with the same baseline
    you draw with, or the letter lands a line too high.
- 2026-12-02 evening: **Chassis with a full-size W5500** (user built it on the COM15 bench
  board), work on branch `chassis-w5500` (0a41686, UNTESTED, see TODO). How it went:
  - An OTA upload said "Upload failed (connection)": the user's pin edit had landed in the
    ESP32-S3-ETH block (`#if defined(BOARD_S3_ETH)`, the first one in pins.h), and the image
    was the `waveshare_s3_lcd2` build, so the board-name check refused it - but the board
    answered and closed while the browser was still sending, so the page only saw a dropped
    connection. Fix on the branch: read the rest of the upload, then answer.
  - The user chose to put the chassis pins into `waveshare_s3_lcd2` (the original-module
    wiring, fan_controller_02 / .54, is kept only as a comment) with the Lite board's fan and
    probe pins, touch off.
  - A USB flash of a new board name needs USB (OTA refuses other names); the first attempt
    stopped mid-write ("chip stopped responding") and left the board needing the BOOT-button
    download mode; from there `--before no-reset` wrote it fine.
  - `ETH.begin()` failed. A start-up probe (VERSIONR at 1 MHz, should be 0x04) read 0xFF as
    wired and with MISO/MOSI swapped, and a temporary scan of all 360 SCK/MISO/MOSI/CS
    assignments over GPIO 9, 11-15 found none: not a pin or speed problem, the module isn't
    answering (power / GND / RST / dead module). The scan build took minutes to show up on
    the network (it fell back to the setup hotspot first): check the serial log before
    deciding a board is stuck. User: "call it hardware and work on it some more".

Open items: the chassis W5500 (docs/TODO.md).
