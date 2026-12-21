# ETH_Touch_PWM

Two-channel 25 kHz PWM fan controller (ESP32-S3): DS18B20 probe plus a network temperature from Home Assistant, fan curve with failsafes, SD logging, a web page (tabs, themes, login, OTA), Home Assistant over MQTT (discovery), Ethernet with a WiFi backup and a setup hotspot, and a touch LCD on the boards that have one.

Status: v1.1.0 (git tag, 2026-12-02). The project closed 2026-10-21; work since then is small v1.x releases. Open items: `docs/TODO.md`.

**Read `docs/PROJECT_HISTORY.md` first:** status, build settings and why, gotchas, what was learned. Boards, pins, which board is on which port and address, OTA, login recovery, event log, crash dump: `docs/BOARDS.md`. MQTT topics, entities and the HA automations it needs: `docs/MQTT.md`. LCD ideas: `docs/LCD_DESIGN.md`. A new board: `docs/SETUP.md`.
The house rules are the global file. Before firmware or display work read claude-shared `ESP32_NOTES.md`; before web page work `WEB_STYLE.md` (this page is that standard's reference: a change to the shared look goes into that file too).

## Boards and builds

- Three builds from one code base: `waveshare_s3_lcd2` (Touch-LCD-2 + W5500 module; the default, so `pio run` alone builds only this one), `waveshare_s3_lcd2_lite` (Touch-LCD-2 + W5500 Lite on the user's pins; the bench boards), `waveshare_s3_eth` (ESP32-S3-ETH, no LCD).
- Always pass `-e <build>` when uploading: flashing over USB has no board check.
- Pins only in `include/pins.h`. LCD and SD share one SPI bus; the W5500 has its own.
- Power: the board locks up on PC USB power with LCD + Ethernet + SD running. Use external power.
- Platform pioarduino 55.03.311 (Arduino-ESP32 core 3.3.11); the library versions in `platformio.ini` are pinned. Change them deliberately.
- Partition table `app3M_fat9M_16MB.csv`: the settings are in LittleFS on its `ffat` partition. Changing the table wipes saved settings.
- Settings are a raw struct (`config.h`): new fields go at the end with a version bump; `loadSettings()` upgrades older files in place.
- The firmware version comes from the git tags (`tools/build_info.py`). Full flash backup: `tools/backup_flash.py`.

## Web page

- `web/index.html` (HTML + CSS + JS in one file) is compiled into the firmware; `src/web_server.cpp` serves it and the JSON API. Never build HTML with `client.print`.
- After editing the script: extract the `<script>` block and run `node --check`. Opened from disk the page shows demo data.
- Themes are the `[data-theme]` blocks at the top of the file; Custom is edited on the System tab.

## Secrets

- The MQTT, web and WiFi passwords are entered on the web page and never sent back to it. The simulator's login is in git-ignored `tools/mqtt_secrets.json`; anything else goes in git-ignored `secrets.h`.

## Success criteria

1. All three builds compile with no new warnings.
2. On each board a change touches:
   - Fans: PWM and RPM per active channel, fan curve, manual override, both-probes-failed failsafe (full speed).
   - Temperatures: local probe, network temperature from HA, blending.
   - Home Assistant: entities appear, controls work both ways, availability, daily summary.
   - Web page: every tab, login, OTA (and its refusal of another board's firmware).
   - Network: Ethernet (static and DHCP), WiFi backup and back, hotspot, device name (.local).
   - SD logging; LCD and touch (Touch-LCD-2 only).
3. Settings survive every firmware update (older settings files upgrade in place).
4. Size: the app image stays under ~2.5 MB (80 % of the 3 MB OTA slot). Free internal memory (System tab) stays above ~200 KB on Ethernet and ~120 KB while the WiFi backup is joined.
