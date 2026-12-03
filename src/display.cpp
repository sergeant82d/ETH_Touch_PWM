#include "display.h"
#include "pins.h"
#include "config.h"
#include "sensors.h"
#include "touch.h"
#include "sd_logger.h"
#include "fan_network.h"
#include "mqtt.h"
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <SPI.h>
#include <TimeLib.h> // same clock source as web_server.cpp - see note in updateMainDashboardUI()
#include <math.h>
#include <qrcode.h>
#include <LittleFS.h>
#include <Fonts/FreeSansBold24pt7b.h> // bundled with Adafruit_GFX - smoother/proportional, used for the big temp number
#include <Fonts/FreeSansBold18pt7b.h> // smaller sibling, same family - used for the clock/button (a real size step down from the temp number)
#include <Fonts/FreeSansBold12pt7b.h> // temperature unit F/C by the clock (2026-12-02)

#ifndef ST77XX_DARKGRAY
#define ST77XX_DARKGRAY 0x7BEF
#endif

// Panel: 240x320 native (portrait) - rotated to 320x240 landscape below.
static const int PANEL_NATIVE_W = 240;
static const int PANEL_NATIVE_H = 320;
static const int LCD_WIDTH  = 320;  // landscape: width/height swapped after rotation
static const int LCD_HEIGHT = 240;

// Dedicated SPI bus for the onboard LCD, separate from the W5500 SPI bus.
// Note: this bus is physically shared with the SD card (same MOSI/SCLK,
// different CS) - only one device should be selected/active at a time.
static SPIClass LcdSPI(HSPI);
static Adafruit_ST7789 screenMain(&LcdSPI, PIN_LCD_CS, PIN_LCD_DC, PIN_LCD_RST);

// LCD and the SD card physically share this SPI bus (same MOSI/SCLK,
// different CS - see pins.h). sd_logger.cpp needs the same SPIClass
// instance, not a second independent one, to avoid bus contention.
SPIClass& getDisplaySPI() { return LcdSPI; }

// Layout (320x240 landscape): tall bar gauges on the left (fans) and right
// (probes, mirrored), text readouts in the center column.
static const int TITLE_H     = 26;
static const int LEFT_ZONE_X = 4;
static const int LEFT_ZONE_W = 88;
static const int RIGHT_ZONE_W = 88;
static const int RIGHT_ZONE_X = LCD_WIDTH - RIGHT_ZONE_W - 4;
static const int CENTER_X    = LEFT_ZONE_X + LEFT_ZONE_W + 8;
static const int CENTER_W    = RIGHT_ZONE_X - 8 - CENTER_X;

// Row above each bar column showing its current value(s), and a footer row
// below the (now shorter) bars showing plain text - IP under the Fan RPM
// column, date under the Temperature column. Raising the bar floor to make
// room for both was the whole point of this layout pass.
static const int VALUE_ROW_Y = TITLE_H + 14;
static const int FOOTER_Y    = LCD_HEIGHT - 14;

static void drawFanRpmBars(int x0, int y0, int zoneWidth, int zoneHeight);
static void drawTempProbeBars(int x0, int y0, int zoneWidth, int zoneHeight);

// Vertical extent of the bar-gauge zones, shared between updateMainDashboardUI()
// (full redraw, 2s cadence) and refreshBarsOnly() (fast redraw, for flashing).
static const int BARS_TOP = TITLE_H + 26;
static int barsHeight() { return (FOOTER_Y - 6) - BARS_TOP; }

// True while the Manual Control override overlay is showing full-screen.
// See handleTouchInput() for the state machine; updateMainDashboardUI()
// and refreshBarsOnly() no-op while this is true.
static bool overlayOpen = false;
// An override started from the LCD stops by itself unless confirmed with Keep On
// within 60 s (user, 2026-10-13): a phantom press on Manual Control started one
// 45 s after HA turned the screen on, and it ran 45 min at full speed.
static bool lcdOverrideUnconfirmed = false;
static unsigned long lcdOverrideStartMs = 0;
static const unsigned long LCD_OVERRIDE_CONFIRM_MS = 60000;
// Manual Control is ignored for 1 s after any override action: Cancel sits where the
// button is on the dashboard behind the panel, so the same press (or its bounce) started
// a new override 1 s after Cancel (2026-10-15)
static unsigned long manualLockUntil = 0;
static void lockManualButton() { manualLockUntil = millis() + 1000; }
static bool infoOpen = false;   // QR code info page (gear icon)

// Flicker (2026-10-05): every part of the dashboard remembers what it last
// drew and redraws only when that changes; before, the bars were wiped and
// redrawn every 200 ms and everything else every 2 s. A full-screen clear
// (clearScreen()) bumps dashGen, so each part draws in full once afterwards.
static uint32_t dashGen = 1;
static void clearScreen() {
    screenMain.fillScreen(ST77XX_BLACK);
    dashGen++;
}
static bool setupOpen = false;  // setup screen: shown while no web login is set
static void updateSetupScreen();

// Gauge scales live in config (config.fanRpmGaugeMin to each fan's fanMaxRpm,
// config.tempGaugeMinF/MaxF; the last three set on the web page and from HA)
// so they're adjustable from the LCD settings menu, web page, and Home Assistant
// rather than fixed at compile time.

// Bar geometry, shared between the gauge-drawing functions and the column
// header labels so the labels center over the actual bars, not the zone.
// Odd widths: Adafruit GFX only draws a true half-circle end (radius w/2) on an odd
// width, which has a centre column (user, 2026-12-02: semicircular ends; was 28).
static const int BAR_WIDTH   = 27;
static const int BAR_SPACING = 20;
static const int BAR_SPAN_W  = BAR_WIDTH * 2 + BAR_SPACING; // total width of the 2-bar cluster

// Settings gear icon (Lucide "settings", 24x24, 1-bit), drawn top-right of the title bar.
static const int ICON_SETTINGS_SIZE = 24;
static const unsigned char PROGMEM icon_settings_24x24[] = {
    0x00, 0x00, 0x00,
    0x00, 0x18, 0x00,
    0x00, 0x18, 0x00,
    0x03, 0x7E, 0xC0,
    0x03, 0xFF, 0xC0,
    0x03, 0xC1, 0xC0,
    0x1F, 0xC0, 0xF8,
    0x1E, 0xE0, 0x78,
    0x0C, 0x60, 0x30,
    0x18, 0x7C, 0x18,
    0x18, 0x7E, 0x18,
    0x78, 0x67, 0xFE,
    0x78, 0x67, 0xFE,
    0x18, 0x7E, 0x18,
    0x18, 0x7C, 0x18,
    0x0C, 0x60, 0x30,
    0x1E, 0xE0, 0x78,
    0x1F, 0xC0, 0xF8,
    0x03, 0xC1, 0xC0,
    0x03, 0xFF, 0xC0,
    0x03, 0x7E, 0xC0,
    0x00, 0x18, 0x00,
    0x00, 0x18, 0x00,
    0x00, 0x00, 0x00,
};

// Status icons in the title bar (user's design, approved 2026-10-06,
// docs/LCD_DESIGN.md and docs/images/icon_preview.png): 16 x 16, 1 bit.
// Ethernet, WiFi, hotspot left of the name; MQTT, SD card right of it.
static const unsigned char PROGMEM ICON_ETHERNET[] = { // Ethernet
    0x00, 0x00, 0x00, 0x00, 0x7F, 0xFE, 0x40, 0x02,
    0x55, 0x52, 0x55, 0x52, 0x40, 0x02, 0x40, 0x02,
    0x40, 0x02, 0x78, 0x1E, 0x08, 0x10, 0x0F, 0xF0,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};
static const unsigned char PROGMEM ICON_WIFI[] = { // WiFi
    0x00, 0x00, 0x07, 0xE0, 0x18, 0x18, 0x60, 0x06,
    0x80, 0x01, 0x07, 0xE0, 0x18, 0x18, 0x20, 0x04,
    0x00, 0x00, 0x03, 0xC0, 0x04, 0x20, 0x00, 0x00,
    0x01, 0x80, 0x01, 0x80, 0x00, 0x00, 0x00, 0x00,
};
static const unsigned char PROGMEM ICON_HOTSPOT[] = { // Hotspot
    0x00, 0x00, 0x20, 0x04, 0x48, 0x12, 0x90, 0x09,
    0x91, 0x89, 0x93, 0xC9, 0x91, 0x89, 0x49, 0x92,
    0x21, 0x84, 0x01, 0x80, 0x01, 0x80, 0x03, 0xC0,
    0x07, 0xE0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};
// MQTT: the official icon (github.com/mqtt/mqttorg-graphics svg/mqtt-icon-transparent.svg,
// free to use) scaled to 14 x 14, corners cleared to hint at its rounding (2026-10-27).
static const unsigned char PROGMEM ICON_MQTT[] = { // MQTT
    0x3E, 0x1C, 0x1F, 0x86, 0x03, 0xE2, 0x40, 0xF2,
    0x7C, 0x78, 0x7E, 0x38, 0x0F, 0x1C, 0x03, 0x8C,
    0x71, 0xCE, 0x78, 0xE6, 0x7C, 0xE6, 0x7E, 0x66,
    0x7E, 0x62, 0x3E, 0x70, 0x00, 0x00, 0x00, 0x00,
};
static const unsigned char PROGMEM ICON_SD[] = { // SD card
    0x3F, 0xC0, 0x2A, 0xA0, 0x2A, 0x90, 0x2A, 0x88,
    0x20, 0x04, 0x20, 0x04, 0x20, 0x04, 0x20, 0x04,
    0x20, 0x04, 0x20, 0x04, 0x20, 0x04, 0x20, 0x04,
    0x3F, 0xFC, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};
static const uint16_t ICON_GREY = 0x6B71;   // inactive (RGB 110,110,140)
static const int ICON_Y = 5;
static const int ICON_X_ETH = 4, ICON_X_WIFI = 24, ICON_X_AP = 44, ICON_X_MQTT = 248, ICON_X_SD = 268;

// Flash timing for near-limit gauge bars (independent of the 2s dashboard
// refresh - see refreshBarsOnly()).
static const unsigned long BLINK_PERIOD_MS = 500; // ~1Hz flash
static bool blinkPhaseOn() { return (millis() % BLINK_PERIOD_MS) < (BLINK_PERIOD_MS / 2); }

// Bar alert thresholds, as a fraction of the gauge's configured range.
// Firmware-defined, not user-configurable.
static const float BAR_FLASH_THRESHOLD = 0.90; // starts flashing in its normal (identity) color
static const float BAR_RED_THRESHOLD   = 0.95; // flashes red instead

// Decides the fill color and whether this bar should be flashing right now,
// given its identity color (e.g. cyan for fans, orange/magenta for probes).
// Returns true if the fill should be drawn this instant (false = blank/off
// phase of a flash, so the caller skips drawing to create the blink).
static bool resolveBarFill(float value, float minV, float maxV, uint16_t identityColor, uint16_t &outColor) {
    if (maxV <= minV) { outColor = identityColor; return true; }

    float pct = (value - minV) / (maxV - minV);
    if (pct < 0.0) pct = 0.0;

    if (pct >= BAR_RED_THRESHOLD) {
        outColor = ST77XX_RED;
        return blinkPhaseOn();
    }
    if (pct >= BAR_FLASH_THRESHOLD) {
        outColor = identityColor;
        return blinkPhaseOn();
    }
    outColor = identityColor;
    return true;
}

// Small inset between the outline and the fill (keeps fill from touching
// the outline stroke). Outer bar footprint is unchanged either way.
static const int BAR_OUTLINE_INSET = 2;
static const int BAR_CORNER_RADIUS = BAR_WIDTH / 2; // 13: semicircular top and bottom (was 10)

// What a bar last showed, so it is redrawn only when that changes
struct BarCache { uint32_t gen = 0; int fillH = -1; uint16_t fillColor = 0; uint16_t outline = 0; };

// Draws one gauge bar: thin rounded outline (identityColor), black interior,
// and - if hasValue is true - a single-color fill (identityColor normally;
// flashes per resolveBarFill() near/at the configured max). Fill is drawn
// with a small rounded radius of its own (clamped to fit) so it never has
// square corners poking past the bar's own rounded outline.
// Flicker-free: nothing if unchanged; otherwise only the part above the new
// fill is cleared and the fill drawn over the old one (no black frame).
static void drawGaugeBar(BarCache &cache, int x, int y, int w, int h, uint16_t identityColor, bool hasValue, float value, float minV, float maxV) {
    int innerX = x + BAR_OUTLINE_INSET;
    int innerY = y + BAR_OUTLINE_INSET;
    int innerW = w - 2 * BAR_OUTLINE_INSET;
    int innerH = h - 2 * BAR_OUTLINE_INSET;

    int fillH = 0;
    uint16_t fillColor = identityColor;
    if (hasValue && resolveBarFill(value, minV, maxV, identityColor, fillColor)) { // false = blink "off" phase
        float clampedVal = constrain(value, minV, maxV);
        fillH = (maxV > minV) ? (int)map((long)(clampedVal * 100), (long)(minV * 100), (long)(maxV * 100), 0, innerH) : 0;
    }
    if (cache.gen == dashGen && cache.fillH == fillH && cache.fillColor == fillColor && cache.outline == identityColor) return;
    cache.gen = dashGen; cache.fillH = fillH; cache.fillColor = fillColor; cache.outline = identityColor;

    // The fill is a pill too: radius half its width (23 px wide -> 11, semicircular
    // ends inside the outline's; was 6), clamped to half its height so a short fill
    // stays safe.
    int fillTop = innerY + innerH - fillH;
    int fillRadius = min(innerW / 2, fillH / 2);
    // Black above the fill, down through its rounded top corners
    int blackH = fillH > 0 ? min(innerH, fillTop - innerY + fillRadius) : innerH;
    if (blackH > 0) screenMain.fillRect(innerX, innerY, innerW, blackH, ST77XX_BLACK);
    if (fillH > 0) screenMain.fillRoundRect(innerX, fillTop, innerW, fillH, fillRadius, fillColor);

    // Outline drawn LAST, on top of the fill - its rounded corners then
    // correctly mask the fill's square corners underneath (the fill is a
    // plain rectangle even though the bar is rounded), instead of the
    // fill's corners visually poking past the curve like they did when
    // the outline was drawn first and the fill painted over it.
    screenMain.drawRoundRect(x, y, w, h, BAR_CORNER_RADIUS, identityColor);
}

// Prints text centered within [x0, x0+w) at the given baseline y, at the given text size.
static void printCentered(int x0, int w, int y, const String &text, uint8_t size = 1) {
    int16_t bx, by;
    uint16_t bw, bh;
    screenMain.setTextSize(size);
    screenMain.getTextBounds(text, 0, 0, &bx, &by, &bw, &bh);
    screenMain.setCursor(x0 + (w - (int)bw) / 2, y);
    screenMain.print(text);
}

// Attempts to render `text` centered within [x0,x0+w) x [y0,y0+h) using the
// bundled smoother font (FreeSansBold24pt7b @ scale 1) - measured for real
// via getTextBounds() rather than assumed, since exact glyph metrics are
// only known once compiled against the real font data. Draws and returns
// true if it fits; leaves the screen untouched and returns false (caller
// should fall back to the classic font) if it doesn't. Always reverts to
// the classic font before returning either way.
static bool tryDrawWithBigFont(const String &text, int x0, int w, int y0, int h, uint16_t color, uint16_t bgColor = ST77XX_BLACK, const GFXfont *font = &FreeSansBold18pt7b) {
    screenMain.setFont(font);
    screenMain.setTextSize(1);
    int16_t bx, by;
    uint16_t bw, bh;
    screenMain.getTextBounds(text, 0, 0, &bx, &by, &bw, &bh);

    if (bw > (uint16_t)(w - 4) || bh > (uint16_t)(h - 2)) {
        screenMain.setFont(NULL);
        return false;
    }

    screenMain.setTextColor(color, bgColor);
    int textX = x0 + (w - (int)bw) / 2 - bx;
    int textY = y0 + (h - (int)bh) / 2 - by;
    screenMain.setCursor(textX, textY);
    screenMain.print(text);
    screenMain.setFont(NULL);
    return true;
}

// Manual Control button: top edge stays fixed where it's always been; the
// bottom now extends down to near the screen edge (a small margin kept,
// matching the margin used elsewhere on this screen) rather than being a
// short strip - per request, tall enough for a two-line, larger label.
static const int MANUAL_BTN_Y = 150;
static const int MANUAL_BTN_BOTTOM_MARGIN = 6;
static const int MANUAL_BTN_H = LCD_HEIGHT - MANUAL_BTN_BOTTOM_MARGIN - MANUAL_BTN_Y;
// The red outline covers only "Manual" / "Control": it starts this far below the touch
// area's top (user, 2026-12-02). The band above it belongs to the big temperature.
static const int MANUAL_BOX_OFFSET = 37;
static const int MANUAL_BOX_Y = MANUAL_BTN_Y + MANUAL_BOX_OFFSET;

// Big temperature and unit letter: red from 75 % of the way from the fan curve
// start to its top, green below (user, 2026-10-04; was a fixed 5 C below the top)
static const float TEMP_ALERT_FRACTION = 0.75;
static uint16_t tempAlertColor() {
    float alertC = config.tMin + TEMP_ALERT_FRACTION * (config.tMax - config.tMin);
    return blendedAverageC >= alertC ? ST77XX_RED : ST77XX_GREEN;
}

// Draws the Manual Control button: red outline when idle, flashing solid
// red/black when override is active, around "Manual" / "Control". x, y, w, h is
// the touch area (MANUAL_BTN_*); the outline starts MANUAL_BOX_OFFSET lower. The
// temperature unit moved out to the right of the clock (2026-12-02).
static void drawManualControlButton(int x, int y, int w, int h) {
    const int radius = 4;
    uint16_t fg, bg;
    if (!manualOverrideActive) {
        bg = ST77XX_BLACK;
        fg = ST77XX_RED;
    } else {
        bool on = blinkPhaseOn();
        bg = on ? ST77XX_RED : ST77XX_BLACK;
        fg = on ? ST77XX_BLACK : ST77XX_RED;
    }
    // Redrawn only when its look changes (flash phase)
    static uint32_t drawnGen = 0;
    static uint16_t drawnBg = 0;
    if (drawnGen == dashGen && drawnBg == bg) return;
    drawnGen = dashGen; drawnBg = bg;

    const int boxY = y + MANUAL_BOX_OFFSET;
    screenMain.fillRoundRect(x, boxY, w, y + h - boxY, radius, bg);
    screenMain.drawRoundRect(x, boxY, w, y + h - boxY, radius, ST77XX_RED);

    // --- Manual / Control ---
    // Try the bundled smoother font for both; if either doesn't fit, fall
    // back to the classic font for both (never mix - consistent either way).
    int labelTop = boxY + 1;
    int labelH = y + h - labelTop;
    int lineZoneH = labelH / 2;
    bool topOk = tryDrawWithBigFont("Manual", x, w, labelTop, lineZoneH, fg, bg);
    bool botOk = topOk && tryDrawWithBigFont("Control", x, w, labelTop + lineZoneH, lineZoneH, fg, bg);

    if (!topOk || !botOk) {
        screenMain.fillRect(x + 2, labelTop, w - 4, labelH - 2, bg); // wipe any partial big-font attempt
        screenMain.setTextColor(fg, bg);
        const int lineH = 16, lineGap = 4;
        int blockTop = labelTop + (labelH - (lineH * 2 + lineGap)) / 2;
        printCentered(x, w, blockTop, "Manual", 2);
        printCentered(x, w, blockTop + lineH + lineGap, "Control", 2);
    }
}

// Converts a node ID (e.g. "fan_controller_01", "fanController_02") into
// words for the title bar ("Fan Controller 01", "FanController 02"): first
// letter of each word upper case, the rest kept as typed.
static String titleCaseFromNodeId(const char* nodeId) {
    String s(nodeId);
    s.replace('_', ' ');
    bool startOfWord = true;
    for (size_t i = 0; i < s.length(); i++) {
        if (s[i] == ' ') { startOfWord = true; continue; }
        if (startOfWord) s[i] = toupper(s[i]);
        startOfWord = false;
    }
    return s;
}

// One icon, redrawn only when its colours change. bg is the title bar blue
// except the hotspot's orange box. The box is 2 px wider than the icon all round.
struct IconCache { uint32_t gen = 0; uint16_t fg = 0, bg = 0; };
static void drawIcon(IconCache &cache, bool force, int x, const unsigned char *bmp, uint16_t fg, uint16_t bg) {
    if (!force && cache.gen == dashGen && cache.fg == fg && cache.bg == bg) return;
    cache.gen = dashGen; cache.fg = fg; cache.bg = bg;
    screenMain.fillRect(x - 2, ICON_Y - 2, 20, 20, ST77XX_BLUE);
    if (bg != ST77XX_BLUE) screenMain.fillRoundRect(x - 2, ICON_Y - 2, 20, 20, 3, bg);
    screenMain.drawBitmap(x, ICON_Y, bmp, 16, 16, fg);
}

// Status icons (states in docs/LCD_DESIGN.md). Called from drawTitleBar()
// and every 200 ms from refreshBarsOnly() for the flashing ones.
//   Ethernet / WiFi: green = in use, grey = not; WiFi flashes while joining
//   Hotspot: grey = off; on = flashing, black on orange
//   MQTT: grey = off (not set up), green = connected, orange = not connected
//   SD card: green = OK; orange, slow flash = getting full (>= 90 %); red,
//   fast flash = missing or failing (user decision 2026-09-28)
static void drawStatusIcons(bool force = false) {
    static IconCache eth, wifi, ap, mq, sd;
    bool slow = (millis() % 1200) < 600, fast = (millis() % 400) < 200;
    const char* net = activeNetwork();
    drawIcon(eth, force, ICON_X_ETH, ICON_ETHERNET, strcmp(net, "Ethernet") == 0 ? ST77XX_GREEN : ICON_GREY, ST77XX_BLUE);
    uint16_t wifiC = strcmp(net, "WiFi") == 0 ? ST77XX_GREEN : (isWifiJoining() && slow) ? ST77XX_GREEN : ICON_GREY;
    drawIcon(wifi, force, ICON_X_WIFI, ICON_WIFI, wifiC, ST77XX_BLUE);
    if (isHotspotActive() && slow) drawIcon(ap, force, ICON_X_AP, ICON_HOTSPOT, ST77XX_BLACK, ST77XX_ORANGE);
    else drawIcon(ap, force, ICON_X_AP, ICON_HOTSPOT, isHotspotActive() ? ST77XX_ORANGE : ICON_GREY, ST77XX_BLUE);
    String mqtt = mqttStatusText();
    drawIcon(mq, force, ICON_X_MQTT, ICON_MQTT,
             mqtt.startsWith("Connected") ? ST77XX_GREEN : mqtt.startsWith("Off") ? ICON_GREY : ST77XX_ORANGE, ST77XX_BLUE);
    SdState st = sdState();
    uint16_t sdC = st == SD_STATE_OK ? ST77XX_GREEN
                 : st == SD_STATE_MISSING ? (fast ? ST77XX_RED : ST77XX_BLUE)
                 : (slow ? ST77XX_ORANGE : ST77XX_BLUE);           // off phase = title bar colour
    drawIcon(sd, force, ICON_X_SD, ICON_SD, sdC, ST77XX_BLUE);
}

// Redraws the blue title bar with the current Home Assistant node name
// and the settings gear icon (top-right).
// Only what changed is redrawn: the whole bar when the name changes (or after
// a full clear), otherwise just an icon whose colour changed.
static void drawTitleBar() {
    static uint32_t drawnGen = 0;
    static String drawnTitle;
    String title = titleCaseFromNodeId(config.nodeID);
    bool full = drawnGen != dashGen || title != drawnTitle;
    if (full) {
        drawnGen = dashGen; drawnTitle = title;
        screenMain.fillRect(0, 0, LCD_WIDTH, TITLE_H, ST77XX_BLUE);
        screenMain.setTextColor(ST77XX_WHITE);
        // Between the icons there's room for ~14 letters at size 2 (12 px
        // each); a longer name uses size 1 rather than run into them
        // Centred in the space between the icons (x 62-246)
        int left = ICON_X_AP + 18, room = ICON_X_MQTT - 2 - left;
        bool fits = (int)title.length() * 12 <= room - 4;
        printCentered(left, room, fits ? 5 : 9, title, fits ? 2 : 1);
        int iconX = LCD_WIDTH - ICON_SETTINGS_SIZE - 6;
        int iconY = (TITLE_H - ICON_SETTINGS_SIZE) / 2;
        screenMain.drawBitmap(iconX, iconY, icon_settings_24x24, ICON_SETTINGS_SIZE, ICON_SETTINGS_SIZE, ST77XX_WHITE);
    }
    drawStatusIcons(full); // the bar fill covered them
}

// Static labels for the bar gauge zones, centered over the actual bar span
// (not the full zone) so they line up with the bars drawn below. Called
// both at init and every dashboard redraw - the latter matters because the
// override overlay does a full-screen wipe, and this makes the dashboard
// self-healing on close rather than needing special-case redraw logic there.
static const int LABEL_X_NUDGE = 6; // one letter-width at size 1 - fixes a slight left-offset look

static void drawColumnHeaders() {
    static uint32_t drawnGen = 0;
    if (drawnGen == dashGen) return;
    drawnGen = dashGen;
    screenMain.setTextColor(ST77XX_WHITE, ST77XX_BLACK);
    printCentered(LEFT_ZONE_X + LABEL_X_NUDGE, BAR_SPAN_W, TITLE_H + 4, "Fan RPM");
    printCentered(RIGHT_ZONE_X + LABEL_X_NUDGE, BAR_SPAN_W, TITLE_H + 4, "Temperature");
}

void displayInit() {
    pinMode(PIN_LCD_BL, OUTPUT);
    digitalWrite(PIN_LCD_BL, HIGH);

    // MISO (PIN_SD_MISO) is wired even though the LCD itself never reads
    // data back - the SD card shares this bus and needs it. Omitting it
    // here would leave the bus's MISO line unconfigured, and SD reads
    // would silently fail even though writes might appear to work.
    LcdSPI.begin(PIN_LCD_SCLK, PIN_SD_MISO, PIN_LCD_MOSI, -1);
    delay(20);

    screenMain.init(PANEL_NATIVE_W, PANEL_NATIVE_H);
    screenMain.setRotation(1); // landscape: 320 wide x 240 tall
    clearScreen();

    drawTitleBar();
    drawColumnHeaders();
}

void updateMainDashboardUI() {
    if (overlayOpen || infoOpen) return; // an overlay owns the screen while open - see handleTouchInput()
    updateSetupScreen();
    if (setupOpen) return;

    int cy = TITLE_H + 6;

    drawTitleBar();
    drawColumnHeaders();

    // --- Time line, enlarged - tries the bundled smoother font first ---
    char tStr[16];
    bool haveTime = (timeStatus() != timeNotSet);
    if (haveTime) {
        if (config.is24Hour) {
            snprintf(tStr, sizeof(tStr), "%02d:%02d", hour(), minute());
        } else {
            snprintf(tStr, sizeof(tStr), "%d:%02d %s", hourFormat12(), minute(), isAM() ? "AM" : "PM");
        }
    } else {
        strncpy(tStr, "syncing...", sizeof(tStr));
    }

    // Clock: the top of the digits level with the top of the "Fan RPM" /
    // "Temperature" labels (user, 2026-10-04). The big temperature below is
    // centred between the clock's bottom and the Manual Control button.
    const int CLOCK_TOP = TITLE_H + 4;   // = drawColumnHeaders()' text top
    const int CLOCK_MAX_H = 30;

    // Temperature scale (12pt, half the old 24pt unit letter in the button): C left of
    // the clock, F right of it, each as close to its bars as it can go; the one in use
    // green, the other grey (user, 2026-12-02). Half a letter lower than the clock's
    // top, between the clock and the big temperature; if the clock is too wide to fit
    // between them, they go just below it.
    int16_t fbx, fby, cbx, cby;
    uint16_t fbw, fbh, cbw, cbh;
    screenMain.setFont(&FreeSansBold12pt7b);
    screenMain.setTextSize(1);
    screenMain.getTextBounds("F", 0, 0, &fbx, &fby, &fbw, &fbh);
    screenMain.getTextBounds("C", 0, 0, &cbx, &cby, &cbw, &cbh);
    screenMain.setFont(NULL);
    const int uby = min(fby, cby);                               // top of the taller letter
    const int ubh = max(fby + (int)fbh, cby + (int)cbh) - uby;
    // 4 px into the gaps beside the centre column: the bar value labels' wipe
    // (drawBarLabel) ends at x 95 on the left and starts at 225 on the right.
    const int cX = CENTER_X - 4;
    const int fX = CENTER_X + CENTER_W + 4 - (int)fbw;
    const int CLOCK_GAP = 4;                       // between the clock and either letter
    const int midX = CENTER_X + CENTER_W / 2;
    const int clockBetweenW = 2 * (min(midX - (cX + (int)cbw), fX - midX) - CLOCK_GAP);
    bool unitDirty = false;                        // clock or temperature cleared part of it

    static uint32_t clockGen = 0;
    static String clockShown;
    static int clockBottom = CLOCK_TOP;
    static bool clockBetween = false;
    String clockKey = String(tStr);
    if (clockGen == dashGen && clockShown == clockKey) {
        cy = clockBottom;                 // unchanged: not redrawn
    } else {
    clockGen = dashGen; clockShown = clockKey;
    unitDirty = true;
    screenMain.fillRect(CENTER_X, TITLE_H + 2, CENTER_W, CLOCK_MAX_H + 4, ST77XX_BLACK);
    int16_t tbx, tby;
    uint16_t tbw, tbh;
    screenMain.setFont(&FreeSansBold18pt7b);
    screenMain.setTextSize(1);
    screenMain.getTextBounds(tStr, 0, 0, &tbx, &tby, &tbw, &tbh);
    screenMain.setTextColor(ST77XX_YELLOW, ST77XX_BLACK);
    if (tbw <= (uint16_t)(CENTER_W - 4) && tbh <= CLOCK_MAX_H) {
        clockBetween = (int)tbw <= clockBetweenW;
        screenMain.setCursor(CENTER_X + (CENTER_W - (int)tbw) / 2 - tbx, CLOCK_TOP - tby);
        screenMain.print(tStr);
        cy = CLOCK_TOP + tbh;
    } else {
        // Bundled font too wide (e.g. "12:45 PM"): classic font, size 3 if it fits, else 2
        screenMain.setFont(NULL);
        uint8_t timeSize = (strlen(tStr) * 18 <= (size_t)(CENTER_W - 4)) ? 3 : 2; // 6 px per letter per size
        clockBetween = (int)(strlen(tStr) * 6 * timeSize) - timeSize <= clockBetweenW; // last letter's gap is blank
        printCentered(CENTER_X, CENTER_W, CLOCK_TOP, tStr, timeSize);
        cy = CLOCK_TOP + 7 * timeSize; // classic glyphs: 7 of their 8 rows are inked
    }
    screenMain.setFont(NULL);
    clockBottom = cy;
    }
    const int unitTop = clockBetween ? CLOCK_TOP + (int)ubh / 2 : cy + 2;
    const int unitBottom = unitTop + (int)ubh;

    // --- Big blended-average temperature ---
    // Vertically centered in the space between the rows above and the
    // Manual Control button below. Tries the bundled smoother font at 2x
    // scale first, then 1x, then falls back to the classic font at
    // decreasing sizes - each attempt measured for real via
    // getTextBounds() and only used if it genuinely fits, so this
    // maximizes size without risking overflow regardless of exactly how
    // large the real compiled glyphs turn out to be.
    bool crit = !localSensorHealthy && !networkSensorHealthy;
    float dispAvgNow = config.isFahrenheit ? ((blendedAverageC * 9.0 / 5.0) + 32.0) : blendedAverageC;
    String tempKey = crit ? String("CRIT") : String((int)round(dispAvgNow)) + " " + String(tempAlertColor());
    tempKey += " " + String(cy) + " " + String(unitBottom);
    static uint32_t tempGen = 0;
    static String tempShown;
    if (tempGen != dashGen || tempShown != tempKey) {
    tempGen = dashGen; tempShown = tempKey;
    unitDirty = true;
    screenMain.fillRect(CENTER_X, cy, CENTER_W, MANUAL_BOX_Y - cy, ST77XX_BLACK);
    const int TEMP_GAP = 3; // clear of the clock and unit above and the outline below
    int tempAreaTop = max(cy, unitBottom) + TEMP_GAP;
    int tempAreaHeight = (MANUAL_BOX_Y - TEMP_GAP) - tempAreaTop;

    if (!localSensorHealthy && !networkSensorHealthy) {
        screenMain.setTextColor(ST77XX_RED, ST77XX_BLACK);
        int critY = tempAreaTop + (tempAreaHeight - 24) / 2; // ~24px tall at size 3
        printCentered(CENTER_X, CENTER_W, critY, "CRIT!", 3);
    } else {
        float dispAvg = config.isFahrenheit ? ((blendedAverageC * 9.0 / 5.0) + 32.0) : blendedAverageC;
        uint16_t tempColor = tempAlertColor();
        String numStr = String((int)round(dispAvg)); // integer only, no decimal

        int16_t bx, by;
        uint16_t bw, bh;
        bool placed = false;

        // Bundled font, largest first: 2x wide by 3x tall (the column is too narrow for
        // 3x3, so it grows taller only; user, 2026-12-02), then 2x2, then 1x1.
        screenMain.setFont(&FreeSansBold24pt7b);
        screenMain.setTextColor(tempColor, ST77XX_BLACK);
        static const uint8_t TEMP_SCALES[][2] = {{2, 3}, {2, 2}, {1, 1}};
        for (uint8_t i = 0; i < 3 && !placed; i++) {
            screenMain.setTextSize(TEMP_SCALES[i][0], TEMP_SCALES[i][1]);
            screenMain.getTextBounds(numStr, 0, 0, &bx, &by, &bw, &bh);
            if (bw <= (uint16_t)(CENTER_W - 8) && bh <= (uint16_t)(tempAreaHeight - 4)) {
                int textX = CENTER_X + (CENTER_W - (int)bw) / 2 - bx;
                int textY = tempAreaTop + (tempAreaHeight - (int)bh) / 2 - by;
                screenMain.setCursor(textX, textY);
                screenMain.print(numStr);
                placed = true;
            }
        }

        if (!placed) {
            // Neither custom-font scale fit - fall back to the classic
            // font, trying the largest size known to be safe first.
            screenMain.setFont(NULL);
            uint8_t classicSize = 8;
            screenMain.setTextSize(classicSize);
            screenMain.getTextBounds(numStr, 0, 0, &bx, &by, &bw, &bh);
            if (bw > (uint16_t)(CENTER_W - 8) || bh > (uint16_t)(tempAreaHeight - 4)) {
                classicSize = 6;
            }
            int classicY = tempAreaTop + (tempAreaHeight - 8 * classicSize) / 2;
            printCentered(CENTER_X, CENTER_W, classicY, numStr, classicSize);
        }
        screenMain.setFont(NULL); // always revert - everything else uses the classic font
    }
    }

    // --- Temperature scale: C left, F right (layout above, by the clock) ---
    static uint32_t unitGen = 0;
    static int unitShownTop = -1;
    static bool unitShownF = false;
    if (unitDirty || unitGen != dashGen || unitShownTop != unitTop || unitShownF != config.isFahrenheit) {
        // The letters reach 4 px outside the centre column, which the clock and
        // temperature don't clear: wipe where they were if they moved
        if (unitGen == dashGen && unitShownTop >= 0 && unitShownTop != unitTop) {
            screenMain.fillRect(cX, unitShownTop, cbw, ubh, ST77XX_BLACK);
            screenMain.fillRect(fX, unitShownTop, fbw, ubh, ST77XX_BLACK);
        }
        unitGen = dashGen; unitShownTop = unitTop; unitShownF = config.isFahrenheit;
        screenMain.fillRect(cX, unitTop, cbw, ubh, ST77XX_BLACK);
        screenMain.fillRect(fX, unitTop, fbw, ubh, ST77XX_BLACK);
        screenMain.setFont(&FreeSansBold12pt7b);
        screenMain.setTextSize(1);
        screenMain.setTextColor(config.isFahrenheit ? ICON_GREY : ST77XX_GREEN);
        screenMain.setCursor(cX - cbx, unitTop - uby);
        screenMain.print("C");
        screenMain.setTextColor(config.isFahrenheit ? ST77XX_GREEN : ICON_GREY);
        screenMain.setCursor(fX - fbx, unitTop - uby);
        screenMain.print("F");
        screenMain.setFont(NULL);
    }

    // --- Manual Control button ---
    // The Fan 1/Fan 2/Local/Net/Average label-value rows that used to live
    // here are gone - that data's already shown via the bar-top value
    // labels and the big average number above, so repeating it as text
    // rows was redundant. Freed space means the button gets a roomier,
    // better-centered position instead of hugging the old row stack.
    drawManualControlButton(CENTER_X, MANUAL_BTN_Y, CENTER_W, MANUAL_BTN_H);

    // --- Tall bar gauges: fans on the left, probes on the right (mirrored) ---
    drawFanRpmBars(LEFT_ZONE_X, BARS_TOP, LEFT_ZONE_W, barsHeight());
    drawTempProbeBars(RIGHT_ZONE_X, BARS_TOP, RIGHT_ZONE_W, barsHeight());

    // --- Footer text: IP under Fan RPM column, date under Temperature column ---
    // Plain text, no labels, per spec.
    static uint32_t footGen = 0;
    static String footLeft, footRight;
    String left = localIP().toString();
    String right;
    if (isHotspotActive()) right = "Hotspot on"; // the IP on the left is the hotspot's: say so
    else if (haveTime) {
        char dStr[12];
        snprintf(dStr, sizeof(dStr), "%04d/%02d/%02d", year(), month(), day());
        right = dStr;
    } else right = "----/--/--";
    bool all = footGen != dashGen;
    footGen = dashGen;
    if (all || left != footLeft) {
        footLeft = left;
        screenMain.setTextColor(ST77XX_YELLOW, ST77XX_BLACK);
        screenMain.fillRect(LEFT_ZONE_X, FOOTER_Y, LEFT_ZONE_W, 10, ST77XX_BLACK);
        printCentered(LEFT_ZONE_X, LEFT_ZONE_W, FOOTER_Y, left, 1);
    }
    if (all || right != footRight) {
        footRight = right;
        screenMain.setTextColor(right == "Hotspot on" ? ST77XX_ORANGE : ST77XX_YELLOW, ST77XX_BLACK);
        screenMain.fillRect(RIGHT_ZONE_X, FOOTER_Y, RIGHT_ZONE_W, 10, ST77XX_BLACK);
        printCentered(RIGHT_ZONE_X, RIGHT_ZONE_W, FOOTER_Y, right, 1);
    }
}

// Fast, bars-only redraw - call on an independent ~150-250ms timer so the
// near-limit flash (see resolveBarFill()) and the Manual Control button's
// active-state flash actually read as a flash rather than crawling along
// at the main dashboard's 2s refresh rate.
void refreshBarsOnly() {
    if (overlayOpen || infoOpen || setupOpen) return; // an overlay owns the screen while open

    drawFanRpmBars(LEFT_ZONE_X, BARS_TOP, LEFT_ZONE_W, barsHeight());
    drawTempProbeBars(RIGHT_ZONE_X, BARS_TOP, RIGHT_ZONE_W, barsHeight());
    drawManualControlButton(CENTER_X, MANUAL_BTN_Y, CENTER_W, MANUAL_BTN_H); // redraws only on a change
    drawStatusIcons();
}

// Value label above a bar, redrawn only when its text or colour changes. The
// wipe is a little wider than the bar: a 4-digit RPM is 24 px of a 28 px bar.
struct LabelCache { uint32_t gen = 0; String text; uint16_t color = 0; };
static void drawBarLabel(LabelCache &cache, int x, const String &text, uint16_t color) {
    if (cache.gen == dashGen && cache.text == text && cache.color == color) return;
    cache.gen = dashGen; cache.text = text; cache.color = color;
    screenMain.fillRect(x - BAR_SPACING / 2 + 1, VALUE_ROW_Y, BAR_WIDTH + BAR_SPACING - 2, 10, ST77XX_BLACK);
    screenMain.setTextColor(color, ST77XX_BLACK);
    printCentered(x, BAR_WIDTH, VALUE_ROW_Y, text, 1);
}

static void drawFanRpmBars(int x0, int y0, int zoneWidth, int zoneHeight) {
    static BarCache bars[2];
    static LabelCache labels[2];
    int barsStartX = x0 + (zoneWidth - BAR_SPAN_W) / 2;
    long gaugeMin = config.fanRpmGaugeMin;

    for (int i = 0; i < 2; i++) {
        int cx = barsStartX + i * (BAR_WIDTH + BAR_SPACING);
        drawGaugeBar(bars[i], cx, y0, BAR_WIDTH, zoneHeight, ST77XX_CYAN, true,
                     (float)currentRPMs[i], (float)gaugeMin, (float)config.fanMaxRpm[i]);
        // Value label above each bar - just the number, no "RPM" suffix, to
        // fit within the narrow bar width.
        drawBarLabel(labels[i], cx, String(currentRPMs[i]), ST77XX_CYAN);
    }
}

static void drawTempProbeBars(int x0, int y0, int zoneWidth, int zoneHeight) {
    int barsStartX = x0 + (zoneWidth - BAR_SPAN_W) / 2;

    // Gauge scale is stored in F; convert to the active display unit.
    float minDispF = config.isFahrenheit ? config.tempGaugeMinF : (config.tempGaugeMinF - 32.0) * 5.0 / 9.0;
    float maxDispF = config.isFahrenheit ? config.tempGaugeMaxF : (config.tempGaugeMaxF - 32.0) * 5.0 / 9.0;

    static BarCache barNet, barLocal;
    static LabelCache labelNet, labelLocal;

    // Network (HA) bar on the left, local probe on the right (user, 2026-10-04)
    int xNet = barsStartX;
    int xLocal = barsStartX + BAR_WIDTH + BAR_SPACING;
    float dispNetF = config.isFahrenheit ? ((networkTempC * 9.0 / 5.0) + 32.0) : networkTempC;
    drawGaugeBar(barNet, xNet, y0, BAR_WIDTH, zoneHeight,
                 networkSensorHealthy ? ST77XX_MAGENTA : ST77XX_RED,
                 networkSensorHealthy, dispNetF, minDispF, maxDispF);

    float dispLocalF = config.isFahrenheit ? ((localTempC * 9.0 / 5.0) + 32.0) : localTempC;
    drawGaugeBar(barLocal, xLocal, y0, BAR_WIDTH, zoneHeight,
                 localSensorHealthy ? ST77XX_ORANGE : ST77XX_RED,
                 localSensorHealthy, dispLocalF, minDispF, maxDispF);

    // Value labels above each bar - bare rounded integer, no unit letter.
    // Repeating the unit on every value was redundant once the big average
    // number (which does show it) is the dashboard's one clear reference,
    // and dropping it gives back real width in this narrow 28px column.
    drawBarLabel(labelLocal, xLocal, localSensorHealthy ? String((int)round(dispLocalF)) : "--", ST77XX_ORANGE);
    drawBarLabel(labelNet, xNet, networkSensorHealthy ? String((int)round(dispNetF)) : "--", ST77XX_MAGENTA);
}

// ============================================================
// Manual Control override overlay - full-screen touch UI
// ============================================================
// A full-screen takeover rather than a true overlay-on-top-of-dashboard:
// with no framebuffer yet (see the bookmarked screen-flicker item), a
// partial overlay would fight the 2s dashboard refresh and 200ms bar
// refresh timers over the same pixels. Full takeover sidesteps that
// entirely - both those redraw functions no-op while overlayOpen is true.

static const int OVERLAY_BOX_X = 30;
static const int OVERLAY_BOX_Y = 40;
static const int OVERLAY_BOX_W = 260;
static const int OVERLAY_BOX_H = 160;

// - and + either side of the speed (user, 2026-10-05; replaced the slider):
// a tap is 1 %, held they repeat (1 % steps, then 5 % after 2 s)
static const int OVERLAY_STEP_W = 64;
static const int OVERLAY_STEP_H = 56;
static const int OVERLAY_STEP_Y = OVERLAY_BOX_Y + 30;
static const int OVERLAY_MINUS_X = OVERLAY_BOX_X + 10;
static const int OVERLAY_PLUS_X = OVERLAY_BOX_X + OVERLAY_BOX_W - 10 - OVERLAY_STEP_W;
static const int OVERLAY_VALUE_X = OVERLAY_MINUS_X + OVERLAY_STEP_W;
static const int OVERLAY_VALUE_W = OVERLAY_PLUS_X - OVERLAY_VALUE_X;

static const int OVERLAY_BTN_W = (OVERLAY_BOX_W - 30) / 2;
static const int OVERLAY_BTN_H = 26;
static const int OVERLAY_BTN_Y = OVERLAY_BOX_Y + OVERLAY_BOX_H - 36;
// Cancel / Keep On answer presses down to the bottom of the screen: the panel reads presses
// low, and presses aimed at Cancel landed at y 192-228 (2026-10-15; drawn y 164-190)
static const int OVERLAY_BTN_TOUCH_H = LCD_HEIGHT - OVERLAY_BTN_Y;
static const int OVERLAY_CANCEL_X = OVERLAY_BOX_X + 10;
static const int OVERLAY_KEEPON_X = OVERLAY_CANCEL_X + OVERLAY_BTN_W + 10;

static int overridePct() { return (int)lroundf(manualOverrideDutyCycle * 100.0f / 255); }

// Redraws just the speed between the - and + buttons (each step)
static void drawOverlayValue() {
    screenMain.fillRect(OVERLAY_VALUE_X + 2, OVERLAY_STEP_Y, OVERLAY_VALUE_W - 4, OVERLAY_STEP_H, ST77XX_BLACK);
    screenMain.setTextColor(ST77XX_WHITE, ST77XX_BLACK);
    printCentered(OVERLAY_VALUE_X, OVERLAY_VALUE_W, OVERLAY_STEP_Y + 4, "Fan speed", 1);
    printCentered(OVERLAY_VALUE_X, OVERLAY_VALUE_W, OVERLAY_STEP_Y + 22, String(overridePct()) + "%", 3);
}

static void drawStepButton(int x, const char* sign, bool held) {
    screenMain.fillRoundRect(x, OVERLAY_STEP_Y, OVERLAY_STEP_W, OVERLAY_STEP_H, 6, held ? ST77XX_CYAN : ST77XX_BLACK);
    screenMain.drawRoundRect(x, OVERLAY_STEP_Y, OVERLAY_STEP_W, OVERLAY_STEP_H, 6, ST77XX_CYAN);
    screenMain.setTextColor(held ? ST77XX_BLACK : ST77XX_CYAN);
    printCentered(x, OVERLAY_STEP_W, OVERLAY_STEP_Y + 17, sign, 3);
}

static void stepOverride(int deltaPct) {
    int pct = constrain(overridePct() + deltaPct, 0, 100);
    manualOverrideDutyCycle = (int)lroundf(pct * 255.0f / 100);
    drawOverlayValue();
}

// Full overlay draw - called once when it opens.
static void drawOverrideOverlay() {
    clearScreen();
    screenMain.drawRoundRect(OVERLAY_BOX_X, OVERLAY_BOX_Y, OVERLAY_BOX_W, OVERLAY_BOX_H, 8, ST77XX_CYAN);

    screenMain.setTextColor(ST77XX_CYAN, ST77XX_BLACK);
    printCentered(OVERLAY_BOX_X, OVERLAY_BOX_W, OVERLAY_BOX_Y + 10, "MANUAL OVERRIDE", 1);

    drawStepButton(OVERLAY_MINUS_X, "-", false);
    drawStepButton(OVERLAY_PLUS_X, "+", false);
    drawOverlayValue();

    screenMain.drawRoundRect(OVERLAY_CANCEL_X, OVERLAY_BTN_Y, OVERLAY_BTN_W, OVERLAY_BTN_H, 4, ST77XX_RED);
    screenMain.setTextColor(ST77XX_RED, ST77XX_BLACK);
    printCentered(OVERLAY_CANCEL_X, OVERLAY_BTN_W, OVERLAY_BTN_Y + 8, "CANCEL", 1);

    screenMain.drawRoundRect(OVERLAY_KEEPON_X, OVERLAY_BTN_Y, OVERLAY_BTN_W, OVERLAY_BTN_H, 4, ST77XX_GREEN);
    screenMain.setTextColor(ST77XX_GREEN, ST77XX_BLACK);
    printCentered(OVERLAY_KEEPON_X, OVERLAY_BTN_W, OVERLAY_BTN_Y + 8, "KEEP ON", 1);
}

static bool pointInRect(int px, int py, int rx, int ry, int rw, int rh) {
    return px >= rx && px <= rx + rw && py >= ry && py <= ry + rh;
}

// ============================================================================
// INFO PAGE: QR codes to open the web page (and join the hotspot)
// ============================================================================
// Opened by tapping the gear icon; any tap, or 60 s, closes it. The page QR
// uses the IP address, not name.local (many Android phones can't open .local
// names). While the hotspot is on, a second QR joins it. UNTESTED on the
// board (written 2026-09-28 without a Touch-LCD-2).

static unsigned long infoOpenedMs = 0;

// Restart button on the info page (user, 2026-10-05). Held 2 s, not tapped:
// the panel reports phantom taps now and then (see handleTouchInput()).
static int restartBtnX, restartBtnY;
static const int RESTART_BTN_W = 96, RESTART_BTN_H = 30;
static const unsigned long RESTART_HOLD_MS = 2000;

static void drawRestartButton(float filled) {
    screenMain.fillRoundRect(restartBtnX, restartBtnY, RESTART_BTN_W, RESTART_BTN_H, 4, ST77XX_BLACK);
    if (filled > 0) screenMain.fillRoundRect(restartBtnX, restartBtnY, (int)(RESTART_BTN_W * min(filled, 1.0f)), RESTART_BTN_H, 4, ST77XX_ORANGE);
    screenMain.drawRoundRect(restartBtnX, restartBtnY, RESTART_BTN_W, RESTART_BTN_H, 4, ST77XX_ORANGE);
    screenMain.setTextColor(filled > 0 ? ST77XX_BLACK : ST77XX_ORANGE);
    printCentered(restartBtnX, RESTART_BTN_W, restartBtnY + 11, filled > 0 ? "Keep holding" : "Restart", 1);
}

// Smallest QR version holding `len` bytes at ECC_MEDIUM (byte mode), 0 if too long
static uint8_t qrVersionFor(size_t len) {
    static const uint8_t cap[] = {0, 14, 26, 42, 62, 84, 106, 122, 152};
    for (uint8_t v = 1; v < sizeof(cap); v++) if (len <= cap[v]) return v;
    return 0;
}

// Draws `text` as a QR code in a white square of about `box` pixels at (x, y)
static void drawQr(const String &text, int x, int y, int box) {
    uint8_t version = qrVersionFor(text.length());
    if (!version) return;
    QRCode qr;
    uint8_t data[qrcode_getBufferSize(8)];
    qrcode_initText(&qr, data, version, ECC_MEDIUM, text.c_str());
    const int quiet = 2;                                   // white border, in modules
    int px = box / (qr.size + 2 * quiet);                  // pixels per module
    if (px < 1) px = 1;
    int side = px * (qr.size + 2 * quiet);
    screenMain.fillRect(x, y, side, side, ST77XX_WHITE);
    for (uint8_t my = 0; my < qr.size; my++) {
        for (uint8_t mx = 0; mx < qr.size; mx++) {
            if (qrcode_getModule(&qr, mx, my)) {
                screenMain.fillRect(x + (quiet + mx) * px, y + (quiet + my) * px, px, px, ST77XX_BLACK);
            }
        }
    }
}

// WIFI:... escapes \ ; , : " with a backslash
static String wifiEscape(const String &v) {
    String out;
    for (size_t i = 0; i < v.length(); i++) {
        if (strchr("\\;,:\"", v[i])) out += '\\';
        out += v[i];
    }
    return out;
}

static void drawInfoPage() {
    clearScreen();
    screenMain.setFont(NULL);
    String url = "http://" + localIP().toString() + "/";
    bool hotspot = isHotspotActive();
    screenMain.setTextColor(ST77XX_CYAN, ST77XX_BLACK);
    printCentered(0, LCD_WIDTH, 6, hotspot ? "Scan 1 to join, then 2 to open the page" : "Scan to open the web page", 1);
    screenMain.setTextColor(ST77XX_WHITE, ST77XX_BLACK);
    if (hotspot) {
        String wifi = "WIFI:T:WPA;S:" + wifiEscape(activeNetworkName()) + ";P:" + wifiEscape(config.apPass) + ";;";
        drawQr(wifi, 12, 26, 140);
        drawQr(url, LCD_WIDTH - 152, 26, 140);
        printCentered(12, 140, 172, "1  Join " + activeNetworkName(), 1);
        printCentered(LCD_WIDTH - 152, 140, 172, "2  " + url, 1);
    } else {
        drawQr(url, 16, 30, 180);
        int tx = 210, tw = LCD_WIDTH - tx - 8;
        printCentered(tx, tw, 60, localIP().toString(), 1);
        printCentered(tx, tw, 80, deviceHostname() + ".local", 1);
        printCentered(tx, tw, 100, String("(") + activeNetwork() + ")", 1);
    }
    // Restart: bottom right without the hotspot, bottom centre with it (two QRs)
    restartBtnX = hotspot ? (LCD_WIDTH - RESTART_BTN_W) / 2 : 210 + (LCD_WIDTH - 218 - RESTART_BTN_W) / 2;
    restartBtnY = hotspot ? 186 : 160;
    drawRestartButton(0);
    if (!hotspot) {
        screenMain.setTextColor(ST77XX_WHITE, ST77XX_BLACK);
        printCentered(210, LCD_WIDTH - 218, restartBtnY + RESTART_BTN_H + 6, "hold 2 s", 1);
    }
    screenMain.setTextColor(ST77XX_YELLOW, ST77XX_BLACK);
    printCentered(0, LCD_WIDTH, LCD_HEIGHT - 16, hotspot ? "Tap to close - hold Restart 2 s" : "Tap anywhere else to close", 1);
    infoOpenedMs = millis();
}

// Full-screen pages leave pieces behind in the gaps the dashboard's own
// redraws don't cover, so closing one wipes the screen and redraws it all.
static void redrawWholeDashboard() {
    clearScreen();
    updateMainDashboardUI();
    refreshBarsOnly();
}

static void closeInfoPage() {
    infoOpen = false;
    redrawWholeDashboard();
}

// ============================================================================
// SETUP SCREEN: while no web login is set (a new or erased board)
// ============================================================================
// Replaces the dashboard and says how to reach the web page's Setup tab: wait
// for a network (hotspot countdown), join the hotspot, or open the address.
// Redrawn when the network situation changes; a tap shows the dashboard, and
// the screen comes back after 2 minutes without a touch. Added 2026-09-29.

static const unsigned long SETUP_AWAY_MS = 120000;
static unsigned long setupAwaySince = 0;   // last touch while the dashboard is shown instead
static String setupDrawnFor;               // network situation the screen was drawn for

static bool setupNeeded() { return config.webPass[0] == '\0'; }

static void drawSetupScreen(const String &net) {
    clearScreen();
    screenMain.setFont(NULL);
    screenMain.fillRect(0, 0, LCD_WIDTH, TITLE_H, ST77XX_BLUE);
    screenMain.setTextColor(ST77XX_WHITE);
    printCentered(0, LCD_WIDTH, 5, "New controller: setup", 2);
    screenMain.setTextColor(ST77XX_WHITE, ST77XX_BLACK);
    String ip = localIP().toString();
    if (net == "Hotspot") {
        String wifi = "WIFI:T:WPA;S:" + wifiEscape(activeNetworkName()) + ";P:" + wifiEscape(config.apPass) + ";;";
        drawQr(wifi, 12, TITLE_H + 6, 136);
        drawQr("http://" + ip + "/", LCD_WIDTH - 148, TITLE_H + 6, 136);
        printCentered(0, LCD_WIDTH / 2, 172, "1 Join " + activeNetworkName(), 1);
        printCentered(0, LCD_WIDTH / 2, 184, String("password ") + config.apPass, 1);
        printCentered(LCD_WIDTH / 2, LCD_WIDTH / 2, 172, "2 Open " + ip, 1);
        printCentered(LCD_WIDTH / 2, LCD_WIDTH / 2, 184, "(scan, or type it)", 1);
        screenMain.setTextColor(ST77XX_CYAN, ST77XX_BLACK);
        printCentered(0, LCD_WIDTH, 202, "3 Fill in the Setup page", 1);
    } else if (net == "None") {
        printCentered(0, LCD_WIDTH, 60, "No network yet.", 2);
        printCentered(0, LCD_WIDTH, 96, "Plug in Ethernet, or wait for", 1);
        printCentered(0, LCD_WIDTH, 108, "the setup hotspot:", 1);
        printCentered(0, LCD_WIDTH, 150, "FanController-" + macSuffix(), 1);
        printCentered(0, LCD_WIDTH, 162, String("password ") + config.apPass, 1);
    } else {
        drawQr("http://" + ip + "/", 12, TITLE_H + 10, 176);
        int tx = 196, tw = LCD_WIDTH - tx - 4;
        printCentered(tx, tw, 54, "Open", 1);
        printCentered(tx, tw, 70, ip, 1);
        printCentered(tx, tw, 86, "or", 1);
        printCentered(tx, tw, 102, deviceHostname() + ".local", 1);
        printCentered(tx, tw, 118, "(" + net + ")", 1);
        screenMain.setTextColor(ST77XX_CYAN, ST77XX_BLACK);
        printCentered(tx, tw, 146, "then fill in the", 1);
        printCentered(tx, tw, 158, "Setup page", 1);
    }
    screenMain.setTextColor(ST77XX_YELLOW, ST77XX_BLACK);
    printCentered(0, LCD_WIDTH, LCD_HEIGHT - 16, "Tap for the dashboard (fans run as usual)", 1);
}

// Called every 2 s from updateMainDashboardUI(): opens, redraws or keeps the screen
static void updateSetupScreen() {
    if (!setupNeeded()) { if (setupOpen) { setupOpen = false; clearScreen(); } return; }
    if (!setupOpen) {
        if (setupAwaySince && millis() - setupAwaySince < SETUP_AWAY_MS) return;
        setupOpen = true;
        setupDrawnFor = "";
    }
    String net = activeNetwork();
    String key = net + " " + localIP().toString();
    if (key != setupDrawnFor) {
        drawSetupScreen(net);
        setupDrawnFor = key;
    }
    long wait = hotspotStartsInMs();
    if (net == "None") { // countdown line, redrawn in place
        screenMain.fillRect(0, 124, LCD_WIDTH, 16, ST77XX_BLACK);
        screenMain.setTextColor(ST77XX_CYAN, ST77XX_BLACK);
        printCentered(0, LCD_WIDTH, 128, wait > 0 ? "starts in " + String((wait + 999) / 1000) + " s" : "starting...", 1);
    }
}

bool isOverlayOpen() { return overlayOpen || infoOpen || setupOpen; }

// ============================================================================
// STANDBY: backlight off, everything else keeps running
// ============================================================================

static bool displayOn = true;

bool isDisplayOn() { return displayOn; }

static unsigned long displayOffMs = 0; // when the backlight last went off (for the wake line)
// Woken by a press on the dark screen: goes dark again after 5 min without a touch
// (user, 2026-10-12). The panel still reports whole 1 s phantom presses now and then
// (10-10 22:35, 10-12 03:29), so a wake nobody made costs 5 min of light, not a night.
static bool wokenByTouch = false;
static unsigned long lastTouchMs = 0;
static const unsigned long TOUCH_WAKE_IDLE_MS = 5UL * 60 * 1000;

void setDisplayOn(bool on, const char* source) {
    if (on == displayOn) return;
    displayOn = on;
    if (!on) displayOffMs = millis();
    wokenByTouch = on && strcmp(source, "LCD") == 0; // HA / web turning it on: stays on
    lastTouchMs = millis();
    digitalWrite(PIN_LCD_BL, on ? HIGH : LOW);
    Serial.print("LCD display "); Serial.print(on ? "ON" : "OFF"); Serial.print(" via "); Serial.println(source);
    sdLogEvent("DISPLAY", String("source=") + source + " action=" + (on ? "ON" : "OFF"));
}

// What the touch chip reported during the current press (touchLastChip): one bit per
// event and per gesture code seen, for the wake and override log lines (2026-10-15)
static uint16_t pressEvents = 0, pressGestures = 0;
static String chipText() {
    static const char* EV[] = {"down", "up", "contact", "none"};
    String t = "chip events";
    for (int i = 0; i < 4; i++) if (pressEvents & (1 << i)) t += String(" ") + EV[i];
    t += ", gestures";
    for (int g = 0; g < 16; g++) if (pressGestures & (1 << g)) t += " 0x" + String(g, HEX);
    return t;
}

void handleTouchInput() {
    static bool wasPressed = false;

    // A finger counts as lifted only after 2 readings in a row without it (60 ms):
    // one empty or failed reading mid-tap made a second press, so a tap that
    // stopped the override started it again (2026-10-13)
    static int emptyReadings = 0, lastX = 0, lastY = 0;
    int tx, ty;
    bool pressed = getTouchPoint(tx, ty);
    // Phantom band (user, 2026-10-15): nearly every phantom press lands at y 109-130 (a
    // horizontal line across the middle, sliding along it; likely a faulty sense line in
    // the panel), where nothing on the dashboard is touch-active. Readings there count as
    // no finger; how many is logged at most once an hour.
    static const int PHANTOM_BAND_TOP = 105, PHANTOM_BAND_BOTTOM = 133;
    static unsigned long bandIgnored = 0, bandReportMs = 0;
    if (pressed && ty >= PHANTOM_BAND_TOP && ty <= PHANTOM_BAND_BOTTOM) {
        pressed = false;
        bandIgnored++;
    }
    if (bandIgnored && millis() - bandReportMs >= 3600000UL) {
        bandReportMs = millis();
        sdLogEvent("TOUCH", "ignored " + String(bandIgnored) + " readings in the phantom band (y " +
                            String(PHANTOM_BAND_TOP) + "-" + String(PHANTOM_BAND_BOTTOM) + ") since the last report");
        bandIgnored = 0;
    }
    if (pressed) {
        emptyReadings = 0; lastX = tx; lastY = ty;
        if (!wasPressed) pressEvents = pressGestures = 0; // a new press
        uint8_t g, e;
        touchLastChip(g, e);
        pressEvents |= 1 << (e & 3);
        pressGestures |= 1 << (g & 15);
    }
    else if (wasPressed && ++emptyReadings < 2) { pressed = true; tx = lastX; ty = lastY; }

    // Dark screen: a press held 1 s wakes it (never reaches a button underneath).
    // Not a tap: 16-25 s after the backlight goes off the panel reports bursts
    // of phantom taps (0.2-0.4 s each, same row), which woke it (2026-10-05).
    // Still woke by itself 4 times in 5 days (twice exactly 56 s after HA turned
    // it off, 2026-10-07/09), so (2026-10-10): the hold restarts if two finger-down
    // readings are over 150 ms apart (the loop was busy: two phantom taps either
    // side of a pause looked like one hold), and each wake goes to the event log
    // with what the press looked like.
    static bool wakePressHeld = false; // the rest of the waking press reaches nothing
    static unsigned long lastPollMs = 0;
    unsigned long nowMs = millis();
    unsigned long gap = nowMs - lastPollMs;
    lastPollMs = nowMs;
    if (displayOn && pressed) lastTouchMs = nowMs;
    if (displayOn && wokenByTouch && nowMs - lastTouchMs >= TOUCH_WAKE_IDLE_MS) {
        setDisplayOn(false, "LCD-idle"); // event: source=LCD-idle action=OFF
        wasPressed = pressed;
        return;
    }
    if (!displayOn) {
        static unsigned long pressStartMs = 0, maxGap = 0;
        static int readings = 0, minX, maxX, minY, maxY;
        if (pressed && (!wasPressed || gap > 150)) { // a new press
            pressStartMs = nowMs; maxGap = 0; readings = 0;
            if (wasPressed) { // restarted after a gap: count the chip's reports afresh
                uint8_t g, e;
                touchLastChip(g, e);
                pressEvents = 1 << (e & 3);
                pressGestures = 1 << (g & 15);
            }
            minX = maxX = tx; minY = maxY = ty;
        }
        if (pressed) {
            readings++;
            if (wasPressed && gap > maxGap) maxGap = gap;
            minX = min(minX, tx); maxX = max(maxX, tx); minY = min(minY, ty); maxY = max(maxY, ty);
        }
        if (pressed && wasPressed && nowMs - pressStartMs >= 1000) {
            sdLogEvent("DISPLAY", "wake press: " + String((nowMs - pressStartMs) / 1000.0, 2) + " s, " +
                       String(readings) + " readings, x " + String(minX) + "-" + String(maxX) + " y " +
                       String(minY) + "-" + String(maxY) + ", longest gap " + String(maxGap) + " ms, " +
                       String((nowMs - displayOffMs) / 1000) + " s after off, " + chipText());
            setDisplayOn(true, "LCD");
            wakePressHeld = true;
        }
        wasPressed = pressed;
        return;
    }
    if (wakePressHeld) {
        if (!pressed) wakePressHeld = false;
        wasPressed = pressed;
        return;
    }

    if (setupOpen) {
        if (pressed && !wasPressed) {
            setupOpen = false;
            setupAwaySince = millis();
            clearScreen();
            updateMainDashboardUI();
            refreshBarsOnly();
        }
        wasPressed = pressed;
        return;
    }
    if (pressed && setupNeeded()) setupAwaySince = millis(); // still using the dashboard

    if (infoOpen) {
        // A press on Restart held 2 s restarts; a tap anywhere else closes the
        // page, and so does 60 s without one
        static bool holdingRestart = false;
        static unsigned long holdStartMs = 0;
        // Generous: 10 px around the button, the panel's readings wander
        bool onRestart = pressed && pointInRect(tx, ty, restartBtnX - 10, restartBtnY - 10, RESTART_BTN_W + 20, RESTART_BTN_H + 20);
        if (pressed && !wasPressed) {
            if (onRestart) { holdingRestart = true; holdStartMs = millis(); drawRestartButton(0.01); }
            else closeInfoPage();
        } else if (holdingRestart) {
            if (!pressed) {                                   // let go early: nothing happens
                holdingRestart = false;
                drawRestartButton(0);
                infoOpenedMs = millis();
            } else if (millis() - holdStartMs >= RESTART_HOLD_MS) {
                clearScreen();
                screenMain.setTextColor(ST77XX_ORANGE, ST77XX_BLACK);
                printCentered(0, LCD_WIDTH, LCD_HEIGHT / 2 - 8, "Restarting...", 2);
                Serial.println("Restart from the LCD.");
                sdLogEvent("RESTART", "source=LCD");
                delay(500);
                LittleFS.end();
                delay(200);
                ESP.restart();
            } else {
                drawRestartButton((float)(millis() - holdStartMs) / RESTART_HOLD_MS);
            }
        } else if (millis() - infoOpenedMs > 60000) {
            closeInfoPage();
        }
        wasPressed = pressed;
        return;
    }

    if (overlayOpen) {
        if (lcdOverrideUnconfirmed && millis() - lcdOverrideStartMs >= LCD_OVERRIDE_CONFIRM_MS) {
            lcdOverrideUnconfirmed = false;
            bool wasOn = manualOverrideActive; // the web page or HA may have ended it already
            manualOverrideActive = false; // back to the fan curve
            overlayOpen = false;
            redrawWholeDashboard();
            lockManualButton();
            if (wasOn) {
                Serial.println("Override DEACTIVATED: not confirmed on the LCD within 60 s");
                sdLogEvent("OVERRIDE", "source=LCD action=OFF (not confirmed in 60 s)");
            }
            wasPressed = pressed;
            return;
        }
        // - / +: a tap steps 1 %; held, they repeat every 90 ms after 0.5 s,
        // in 5 % steps after 2 s
        static int stepDir = 0;
        static unsigned long stepPressMs = 0, lastStepMs = 0;
        if (stepDir != 0 && !pressed) {                 // let go
            drawStepButton(stepDir < 0 ? OVERLAY_MINUS_X : OVERLAY_PLUS_X, stepDir < 0 ? "-" : "+", false);
            stepDir = 0;
        } else if (stepDir != 0) {                      // still held
            unsigned long held = millis() - stepPressMs;
            if (held >= 500 && millis() - lastStepMs >= 90) {
                stepOverride(stepDir * (held >= 2000 ? 5 : 1));
                lastStepMs = millis();
            }
        }
        if (pressed && !wasPressed) {
            // Buttons only fire on the initial press edge, not every
            // poll while held, so a lingering finger doesn't double-fire.
            // The step buttons get 6 px extra all round (the panel's readings wander).
            bool onMinus = pointInRect(tx, ty, OVERLAY_MINUS_X - 6, OVERLAY_STEP_Y - 6, OVERLAY_STEP_W + 12, OVERLAY_STEP_H + 12);
            bool onPlus = pointInRect(tx, ty, OVERLAY_PLUS_X - 6, OVERLAY_STEP_Y - 6, OVERLAY_STEP_W + 12, OVERLAY_STEP_H + 12);
            if (onMinus || onPlus) {
                // - / + adjust but don't confirm: the + button sits on the row where
                // phantom presses land, and one confirmed a phantom override (2026-10-15)
                stepDir = onMinus ? -1 : 1;
                stepPressMs = lastStepMs = millis();
                drawStepButton(onMinus ? OVERLAY_MINUS_X : OVERLAY_PLUS_X, onMinus ? "-" : "+", true);
                stepOverride(stepDir);
                sdLogEvent("OVERRIDE", String("source=LCD action=STEP ") + (onMinus ? "-" : "+") + " speed=" + String(overridePct()) +
                                       "% at x=" + String(tx) + " y=" + String(ty) + ", " + chipText());
            } else {
                if (pointInRect(tx, ty, OVERLAY_CANCEL_X, OVERLAY_BTN_Y, OVERLAY_BTN_W, OVERLAY_BTN_TOUCH_H)) {
                    manualOverrideActive = false; // revert to auto
                    lcdOverrideUnconfirmed = false;
                    overlayOpen = false;
                    redrawWholeDashboard(); // override box left artifacts (user, 2026-10-04)
                    lockManualButton();
                    Serial.println("Override DEACTIVATED via LCD (Cancel)");
                    sdLogEvent("OVERRIDE", "source=LCD action=OFF (cancel) at x=" + String(tx) + " y=" + String(ty) + ", " + chipText());
                } else if (pointInRect(tx, ty, OVERLAY_KEEPON_X, OVERLAY_BTN_Y, OVERLAY_BTN_W, OVERLAY_BTN_TOUCH_H)) {
                    overlayOpen = false; // stays active; button keeps flashing (see refreshBarsOnly())
                    lcdOverrideUnconfirmed = false;
                    redrawWholeDashboard();
                    lockManualButton();
                    int pct = (manualOverrideDutyCycle * 100) / 255;
                    Serial.print("Override kept ON via LCD - speed="); Serial.print(pct); Serial.println("%");
                    sdLogEvent("OVERRIDE", "source=LCD action=SPEED (keep-on) speed=" + String(pct) + "% at x=" + String(tx) + " y=" + String(ty) + ", " + chipText());
                } else { // on the panel but no button: logged too, a phantom shows here
                    sdLogEvent("OVERRIDE", "source=LCD press outside the buttons at x=" + String(tx) + " y=" + String(ty) + ", " + chipText());
                }
            }
        }
    } else {
        // Dashboard idle: only the Manual Control button is touch-active,
        // and only on the initial press edge.
        if (pressed && !wasPressed) {
            // Gear icon (top right). Near the top edge the panel reads a tap
            // low: taps aimed at the icon (y ~13) arrived at y 40-76 (logged
            // 2026-10-04), and as far left as x 233, so the area is the whole
            // top-right corner (x 225+, y 0-90): the end of the title text
            // and the top of the temperature bars, neither touch-active.
            if (pointInRect(tx, ty, 225, 0, LCD_WIDTH - 225, 90)) {
                infoOpen = true;
                drawInfoPage();
                Serial.println("LCD: info page (QR codes) opened");
                // Logged: a phantom opened it once (2026-10-15)
                sdLogEvent("DISPLAY", "QR page opened at x=" + String(tx) + " y=" + String(ty) + ", " + chipText());
            } else if (pointInRect(tx, ty, CENTER_X, MANUAL_BTN_Y, CENTER_W, MANUAL_BTN_H) &&
                       (long)(millis() - manualLockUntil) >= 0) {
                lockManualButton();
                if (!manualOverrideActive) {
                    manualOverrideActive = true;
                    manualOverrideDutyCycle = 255; // default full speed per spec
                    overlayOpen = true;
                    lcdOverrideUnconfirmed = true;
                    lcdOverrideStartMs = millis();
                    drawOverrideOverlay();
                    Serial.println("Override ACTIVATED via LCD - speed=100%");
                    // Where the press landed: tells a phantom from a finger (2026-10-13)
                    sdLogEvent("OVERRIDE", "source=LCD action=ON speed=100% at x=" + String(tx) + " y=" + String(ty) +
                                           ", unconfirmed: stops in 60 s without Keep On, " + chipText());
                } else {
                    manualOverrideActive = false; // tap while flashing turns override off directly
                    Serial.println("Override DEACTIVATED via LCD (tap while flashing)");
                    sdLogEvent("OVERRIDE", "source=LCD action=OFF (tap-while-flashing) at x=" + String(tx) + " y=" + String(ty) + ", " + chipText());
                }
            }
        }
    }

    wasPressed = pressed;
}
