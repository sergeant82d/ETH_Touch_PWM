# Cline-Q4-1 — a review of ETH_Touch_PWM

Written 2026-12-12 by Cline, on request. This is a read-only review: **no code, no
`platformio.ini`, no settings were changed to produce it.** The recommendations at the end
are suggestions only and were deliberately not implemented.

## Who wrote this, and which "me" that is

- **Integration:** Cline, running as an extension.
- **Program:** Visual Studio Code, working directory
  `d:\GitHub\VSCodeProjects\ETH_Touch_PWM`.
- **Model name and version:** I can't tell you reliably. I don't have introspective access
  to the exact underlying model identifier or version string from inside a session, and
  guessing one would be a fabrication rather than an answer. The authoritative value is the
  model selector in the Cline panel, which reads it from your configuration. I'd rather say
  "unknown, here's where to look" than invent a plausible-looking version number.

## What this project is

A two-channel (architecturally up to four) **25 kHz PWM fan controller** built on ESP32-S3
boards, which reads temperature, spins fans accordingly, tells you about it four different
ways, and logs the whole thing to an SD card.

Concretely, from `CLAUDE.md`, `README.md` and the source:

- **Sensing:** a local DS18B20 on OneWire, plus a network temperature pulled from Home
  Assistant. The two are blended, and each is health-checked.
- **Actuation:** LEDC PWM at 25 kHz, 8-bit, with a tachometer interrupt per channel giving
  RPM. A fan curve maps blended temperature to duty between `tMin` and `tMax`.
- **Failsafes:** if both probes die, fans go to full speed. If thresholds are corrupt
  (`tMax <= tMin`), also full speed. Fail-safe-to-loud is the right default for a cooling
  device.
- **Reporting:** an ST7789T3 touch LCD dashboard, a built-in web server with tabs/themes/
  login/OTA, Home Assistant over MQTT with discovery, and per-minute SD logging with a
  daily rollup.
- **Networking:** W5500 Ethernet on the core ETH driver, with a WiFi backup and a setup
  hotspot when Ethernet is down.
- **Boards:** three PlatformIO environments — `waveshare_s3_lcd2`, `waveshare_s3_lcd2_lite`
  (touch compiled out), and `waveshare_s3_eth` (no LCD) — sharing one code base via
  `pins.h` and `HAS_LCD` / `BOARD_*` macros.

It is a port of an earlier Arduino IDE sketch (`ESP32_S3_FanController_2inch`, commit
`c23de85`), and the docs are careful to keep that repo as an untouched reference.

## How it does it

**Build.** PlatformIO with the pioarduino platform (55.03.311 = Arduino-ESP32 core 3.3.11),
chosen specifically to match the Arduino IDE build the original used. Library versions are
pinned. The core's own `SD`, `Ethernet` and `Network` libraries are pulled in by symlink
rather than letting PlatformIO install generic substitutes — a subtle and correct choice,
since the generic `SD 1.3.0` would otherwise win as an ST7789-library dependency.

**Structure.** Cleanly split by concern: `pins.h` (all pins), `config` (persistent settings),
`sensors` (probe, curve, tach), `fan_network` (W5500, SNTP, HTTP), `display`, `mqtt`,
`web_server`, `sd_logger`. `main.cpp` is a thin scheduler.

**The web page** is a single 135 KB `web/index.html` compiled into the firmware via
`board_build.embed_txtfiles`, served by `web_server.cpp`. `CLAUDE.md` records the decision
to stop building HTML with `client.print`, which is the right call.

**Settings** are a raw `SystemConfig` struct written to LittleFS, versioned
(`CONFIG_STRUCT_VERSION 11`), with `loadSettings()` upgrading older files in place. New
fields are appended at the end so an older file can be read as a prefix.

**The loop** is non-blocking: `millis()`-gated stages, a 30 s task watchdog, and a
`slowCheck()` helper that times each stage and names any that exceed 500 ms.

## What is genuinely good

Worth saying before the criticisms, because this project is unusually well-documented for
firmware:

- **The comments explain *why*, with dates and evidence.** `main.cpp` records that
  `networkInit()` must precede `displayInit()` because querying `Ethernet.linkStatus()`
  before the chip is initialised caused an out-of-order SPI transaction that corrupted
  initialisation. That is a bug story, not a comment, and it will save someone an evening.
- **`Serial.setTxTimeoutMs(1)`** with the explanation that native USB retries 20× the TX
  timeout when nobody is reading the port, stalling `loop()` for ~2 s per print and dropping
  MQTT. Excellent diagnosis.
- **The DS18B20 read is split across two calls** so `loop()` never blocks for the 750 ms
  conversion.
- **Secrets are handled correctly.** `tools/mqtt_secrets.json` is git-ignored and only the
  `.example` is tracked; I verified with `git ls-files` that no secret file is committed.
  Passwords are entered on the web page and never sent back to it.
- **The fan-curve smoothing** (30 s exponential average, 1.1 °C hysteresis, asymmetric
  2 %/s up and 0.5 %/s down slew) is thoughtful, and the per-fan RPM trim refuses to act
  without a tach reading so a missing wire can't drive a fan to full speed.
- **`docs/` is a real archive** — `PROJECT_HISTORY.md`, `AUDIT_2026-10-06.md`, `TODO_DONE.md`,
  `BOARDS.md`, `MQTT.md`. The institutional memory is intact.

## Recommendations

Offered in the requested spirit of good humour. None of these were actioned.

1. **`docs/PROJECT_HISTORY.md` declares the project complete; `docs/TODO.md` disagrees.**
   The history file's status header says "PROJECT COMPLETE" and "docs/TODO.md has no open
   items", but TODO.md carries an open `[Board]`/`[Net]` item about a W5500 that will not
   answer, with code sitting on the `chassis-w5500` branch. Two documents now contradict
   each other about whether there is work to do. The status header is the one that is stale.

2. **`compile_commands.json` is ignored only by `.git/info/exclude`.** That file is local to
   this clone and is never committed, so a fresh clone gets no protection and a 6 MB
   generated file becomes a candidate for `git add .`. Moving that one line into the tracked
   `.gitignore` would make the ignore rule travel with the repository.

3. **`.clinerules` is untracked.** `git status` reports it as `?? .clinerules`. The project
   tracks `CLAUDE.md` but not `.clinerules`, so the rules one assistant follows are versioned
   and the other's are not. Either commit it or ignore it deliberately; being an accident is
   the one option that is hard to defend later.

4. **`README.md` undersells the project.** It is a short feature list next to a
   `CLAUDE.md` and a `docs/` folder that are genuinely excellent. A visitor arriving from
   GitHub sees the thin version. A paragraph pointing at `docs/PROJECT_HISTORY.md` and
   `docs/BOARDS.md` would fix the mismatch.

5. **`sensors.cpp` numbers its phantom channels differently from `pins.h`.** The comment
   "Channels 2/3: no physical pins on this board revision" is zero-indexed, while `pins.h`
   says the spare pins are for "fan channels 3/4", which is one-indexed. Both are correct
   in their own frame and neither is wrong enough to matter — but a reader will pause, and
   the pause is the bug.

6. **`NUM_FANS = 4` while two channels are wired.** The arrays are sized 4 with `-1`
   placeholders and the guards handle it, so this is not a defect. It is worth a single line
   in `sensors.h` stating that 4 is the ceiling and 2 is what exists, so nobody assumes the
   third fan is merely misconfigured.

7. **The watchdog is configured late in `setup()`.** `esp_task_wdt_reconfigure()` runs after
   LittleFS, network, MQTT, display, sensors and SD init. A hang *during* initialisation is
   therefore not covered by the task watchdog — which is roughly the class of failure the
   watchdog was added for. Moving it earlier, or accepting the gap in a comment, would close
   the hole either way.

8. **`config.h` carries roughly half a kilobyte of `unusedHa*` fields.** Keeping them is a
   defensible layout-compatibility decision and the comment says so. At some point a
   migration that drops them would reclaim the space and the confusion; until then the comment
   is doing good work.

9. **`WIFI_STANDALONE_SNIPPET` is a compile-time test path living in `main.cpp`.** It is
   clearly marked and off by default. Fine as-is; just noting that it is the kind of thing
   that quietly rots because nothing builds it.

## What I did not do

- I did not change any source file, `platformio.ini`, `.gitignore` or document other than
  creating this one.
- I did not run `pio run`, so nothing here is verified against a current build. The line
  counts, git state and ignore rules were checked directly; the behavioural claims are read
  from the code and the existing docs, not observed on hardware.
- I did not re-audit `docs/AUDIT_2026-10-06.md`, which already covers firmware concerns in
  far more depth than this note. Where the two overlap, that document is the better one.