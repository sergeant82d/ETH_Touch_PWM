# To do

How this list works (the all-projects format, agreed 2026-10-07; started here 2026-09-28):
- **Your notes** (top): write anything for Claude here. At the start of a session Claude reads
  it, answers questions and summarises the open tasks; when the day's status report is written,
  the notes are turned into items below and this section is emptied.
- **Open**: oldest first. **Done**: newest first, with date and commit, who checked it (user /
  Claude / board) and what is UNTESTED. Done items older than about two weeks move to
  `docs/TODO_DONE.md`.
- Tags (alphabetical; the same set in every project, copy one into an item):
  - `[Board]` needs a board on the bench
  - `[Decide]` needs a decision
  - `[Docs]` documentation
  - `[Eye]` screensaver / standby eye (Wifi_Fan_Knob)
  - `[HA]` Home Assistant / MQTT
  - `[LCD]` Touch-LCD-2 screen
  - `[Net]` Ethernet / WiFi
  - `[Question]` needs an answer
  - `[SD]` SD card
  - `[Sensor]` air, light and presence sensors (Wifi_Fan_Knob)
  - `[Web]` web page

## Your notes



## Open

- `[Board]` `[Net]` Chassis (Touch-LCD-2 + full-size W5500, the COM15 bench board): the W5500
  does not answer (you, 2026-12-02: "call it hardware and work on it some more"). Code on
  branch **`chassis-w5500`** (0a41686, pushed, UNTESTED; `main` still has the old pins, so
  `git checkout chassis-w5500` before building): chassis pins in `waveshare_s3_lcd2` (W5500
  MISO 9, MOSI 14, CS 12, SCK 11, INT 13, RST 15; fans/probe as the Lite board), touch off,
  OTA refusal message fix, W5500 probe at start-up. COM15 runs that build (#27) on WiFi
  (192.168.10.190). Found: the probe reads `0xFF` at 1 MHz as wired and MISO/MOSI swapped;
  a scan of all 360 SCK/MISO/MOSI/CS assignments over GPIO 9, 11-15 got no answer; wiring
  checked by you, module's red LED on. Suspects: 3.3 V into the module's 5 V (regulator)
  pin - measure its 3.3 V pin; GND; RST held low; a dead module. Next: fix the hardware,
  reboot, look for "version 0x04" in the NET event (Network / History events), then check
  Ethernet, fans, probe and the OTA refusal message (upload the Lite build on purpose),
  merge the branch and tag v1.1.1.

- `[Board]` Back up the board's flash before editing (from a code review; HA task moved here
  2026-12-08 by AIMAX-261208, Brad: "they have no context ... need to be linked to the project"):
  esptool read_flash of the whole flash to a folder outside the repo before the next firmware
  change, with the restore line.
- `[Web]` Fix safe saves for config and fan profiles: atomic write (temp file + rename) and keep
  a damaged file instead of overwriting it (from a code review; HA task, 2026-12-08).
- `[Net]` Fix time sync to start on WiFi connect, not just at boot (from a code review; HA task,
  2026-12-08).

## Done

- [x] `[LCD]` `[Web]` LCD dashboard layout, v1.1.0 (your requests 2026-12-02, one at a time on
      the bench): Manual Control's red outline (and override flash) only around "Manual /
      Control", touch area unchanged; temperature scale out of the button: 12pt C left of the
      clock and F right of it, out by the bars, half a letter lower, the one in use green and
      the other grey (no degree circle); big temperature 2x wide by 3x tall in the freed space;
      bars 27 px with semicircular ends (radius 13; fill 23 px, radius 11; was 28/10, 24/6).
      Web page LCD preview matches. 2026-12-02, b04ccf2, tag v1.1.0. COM15 (lite build, USB):
      user checked each step on the LCD, switching C/F and back, 12/24-hour clock, and the
      override flash (only inside the outline). UNTESTED: the 10:00-12:59 12-hour clock (too
      wide, the letters move below it), the other two boards.
- [x] `[Web]` `[HA]` Firmware version from git tags (your request 2026-12-02, "defaults"):
      first tag `v1.0.0` on 8b15e15; `tools/build_info.py` adds FW_VERSION, FW_MAJOR/MINOR/PATCH,
      FW_VERSION_NUM, FW_BUILD_NUMBER, FW_BRANCH; System tab "Version" row, HA `sw_version`
      `v1.0.0 (#N)`, BOOT event and serial boot line, OTA shows from -> to (never refuses).
      2026-12-02, this commit. COM15 (lite build, USB flash): user checked the System tab row
      and HA's device page; Claude checked the builds, the marker in each image, the page
      script, /api/status and the BOOT event.
      Commit 81fe4d0; v1.0.1 (6a4ee66, main.cpp WiFi join logging) USB-flashed to COM15,
      BOOT event `firmware v1.0.1 #6` (Claude). UNTESTED: an OTA upload (the from -> to message).
- [x] `[LCD]` `[Web]` Official MQTT icon in the LCD top bar (your request 2026-10-27, after the
      project close): the homemade icon replaced by the official one from
      github.com/mqtt/mqttorg-graphics (`svg/mqtt-icon-transparent.svg`, free to use), scaled to
      14 x 14 in the usual 16 x 16 1-bit box; the web page's LCD preview has the same bitmap.
      Old vs new: `docs/images/mqtt_icon_preview.png`. Checked by you on COM15 (LCD and web
      page) and Claude (BOOT/NET/MQTT clean, settings kept, heap 257 KB). No full flash backup
      this time (your choice: the read kept dropping COM15). UNTESTED: the plain
      waveshare_s3_lcd2 build (compile only) (this commit)
- [x] `[LCD]` Watch: phantom touches (open since 2026-10-05): the CST816D reports phantom
      presses - a sweeping band at y 105-133 (up to 2926 readings blocked an hour), wakes
      and lit-screen button presses ~26-56 s after the backlight switches (last: 10-19
      00:23 wake y 89-95, 10-21 08:00 QR page y 48). Contained step by step (1 s hold,
      150 ms gap rule, 5 min idle, band ignore, Keep-On-only confirm, panel locks - see
      the 2026-10-15/17 Done entries and PROJECT_HISTORY). Resolved on this board by your
      decision 2026-10-21: touch compiled out on the waveshare_s3_lcd2_lite build
      (`-DTOUCH_ENABLED=0`); the LCD stays and follows HA/web, the LCD override panel and
      QR page are gone (touch-only). Checked by you on COM15 (OTA install, taps in many
      places ignored, screen still follows HA/web) and Claude (BOOT/NET/MQTT clean, heap
      253 KB). UNTESTED: the plain waveshare_s3_lcd2 and waveshare_s3_eth builds (compile
      only, behavior unchanged). Replacing the Touch-LCD-2 board stays the hardware fix
      if touch is ever wanted again (this commit)
- [x] `[LCD]` `[HA]` Phantom presses on the override panel (your report, 2026-10-15): only Keep
      On confirms an LCD override; every press on the panel logged with position and the
      touch chip's report; readings in the phantom band y 105-133 ignored (hourly count);
      Manual Control locked 1 s after any override action; QR page openings logged; Cancel /
      Keep On touch areas down to the bottom of the screen. COM15 (you, 2026-10-15): + no
      longer confirms (stopped at 60 s), Keep On does, the band ignored presses there, three
      Cancels without a restart; 48 h running (Claude). UNTESTED: the taller Cancel / Keep On
      areas (added 2026-10-17); the plain Touch-LCD-2 (compile) (2026-10-17, this commit)
- [x] `[Web]` `[HA]` Firmware version shown (your request, 2026-10-14: the System tab said
      "Oct 10" for days, `__DATE__` only changed when web_server.cpp was recompiled).
      `tools/build_info.py` writes the build time and git commit on every build, "+ changes"
      when the code differs from that commit; shown on the System tab (Build), in every BOOT
      event (`firmware ...`) and on HA's device page (Firmware). Checked by you on COM15
      (web, HA); BOOT line read by Claude. Also the first real test of the clock fix: after
      28.7 h up, only the BOOT line (written before the network time) was ~3 min off, the
      next events right. UNTESTED: the other two builds (compile) (2026-10-14, this commit)
- [x] `[Docs]` Status report 07 (covers 2026-10-12 and 10-13); no notes to turn into items
      (2026-10-13, this commit)
- [x] `[Web]` History tab, Downloads (your question, 2026-10-13): the month logs grow by one a
      month, so the card lists the current and previous month, and every month sits in one
      collapsed row "All monthly logs (/logs, N files)", by year, newest first (hover a month
      for its size). Month files sorted newest first (the board sends them in card order);
      `daily.csv` described as "every day" (was "30 days"); sizes over 1 MB in MB. Page only,
      no firmware web-code change. Checked by you on COM15 (2026-10-13, `f1ae7d8`)
- [x] `[Web]` Cards keep a fixed width (900 px) on large monitors, as on Wifi_Fan_Knob (your
      request, 2026-10-13): `.main > * { max-width: 900px; }`; rule added to `WEB_STYLE.md`
      ("Content width"). Checked by you on COM15; History charts and the Fan Control table fit,
      phones unchanged. UNTESTED: the other two builds (compile) (2026-10-13, `194abd7`)
