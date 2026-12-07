#include "ui_theme.h"
#include <string.h>

M5Canvas gfx(&M5.Display);

bool uiBegin() {
    gfx.setPsram(true);
    gfx.setColorDepth(16);
    if (!gfx.createSprite(SCREEN_W, SCREEN_H)) {
        // Fall back to 8-bit if 16-bit PSRAM allocation fails.
        gfx.setColorDepth(8);
        if (!gfx.createSprite(SCREEN_W, SCREEN_H)) return false;
    }
    gfx.setTextWrap(false);
    gfx.fillSprite(COL_BG);
    return true;
}

void uiPush() { gfx.pushSprite(0, 0); }

void uiPanel(int x, int y, int w, int h, uint16_t col, const char *title) {
    gfx.fillRoundRect(x, y, w, h, 6, col);
    if (title) {
        gfx.setTextSize(1);
        gfx.setTextColor(COL_MUTED, col);
        gfx.setCursor(x + 8, y + 6);
        gfx.print(title);
    }
}

void uiBar(int x, int y, int w, int h, float frac, uint16_t fill,
           float marker) {
    if (frac < 0.0f) frac = 0.0f;
    if (frac > 1.0f) frac = 1.0f;
    int r = h > 2 ? h / 2 : 1;
    gfx.fillRoundRect(x, y, w, h, r, COL_BAR_BG);
    int fw = (int)(frac * w + 0.5f);
    if (fw >= h) {
        gfx.fillRoundRect(x, y, fw, h, r, fill);
    } else if (fw > 0) {
        gfx.fillRect(x, y, fw, h, fill);
    }
    if (marker >= 0.0f) {
        if (marker > 1.0f) marker = 1.0f;
        int mx = x + (int)(marker * (w - 1));
        gfx.drawFastVLine(mx, y - 1, h + 2, COL_WARN);
    }
}

void uiChip(int x, int y, const char *label, bool on) {
    int w = 8 + (int)strlen(label) * 6;
    uint16_t bg = on ? COL_CHIP_ON : COL_CHIP_OFF;
    uint16_t fg = on ? COL_BG : COL_MUTED;
    gfx.fillRoundRect(x, y, w, 14, 3, bg);
    gfx.setTextSize(1);
    gfx.setTextColor(fg, bg);
    gfx.setCursor(x + 4, y + 4);
    gfx.print(label);
}

void uiLabel(int x, int y, const char *text, uint16_t col, uint8_t size) {
    gfx.setTextSize(size);
    gfx.setTextColor(col);
    gfx.setCursor(x, y);
    gfx.print(text);
}

void uiValue(int x, int y, const char *text, uint16_t col, uint8_t size) {
    gfx.setTextSize(size);
    gfx.setTextColor(col);
    gfx.setCursor(x, y);
    gfx.print(text);
}

void uiRightText(int xRight, int y, const char *text, uint16_t col,
                 uint8_t size) {
    int w = (int)strlen(text) * 6 * size;
    gfx.setTextSize(size);
    gfx.setTextColor(col);
    gfx.setCursor(xRight - w, y);
    gfx.print(text);
}

void uiCenterText(int xCenter, int y, const char *text, uint16_t col,
                  uint8_t size) {
    int w = (int)strlen(text) * 6 * size;
    gfx.setTextSize(size);
    gfx.setTextColor(col);
    gfx.setCursor(xCenter - w / 2, y);
    gfx.print(text);
}

void uiRing(int cx, int cy, int r, int thick, float frac, uint16_t fill,
            uint16_t bg) {
    if (frac < 0.0f) frac = 0.0f;
    if (frac > 1.0f) frac = 1.0f;
    gfx.fillArc(cx, cy, r - thick, r, 0, 360, bg);
    if (frac > 0.001f) {
        // 0 deg is 3 o'clock in M5GFX; start at 12 o'clock.
        float end = -90.0f + 360.0f * frac;
        gfx.fillArc(cx, cy, r - thick, r, -90, (int)end, fill);
    }
}

void uiMetricRow(int x, int y, int w, const char *label, float frac,
                 uint16_t fill, const char *value) {
    gfx.setTextSize(1);
    gfx.setTextColor(COL_MUTED);
    gfx.setCursor(x, y);
    gfx.print(label);
    uiRightText(x + w, y, value, COL_TEXT, 1);
    uiBar(x, y + 12, w, 8, frac, fill);
}

void uiSparkline(int x, int y, int w, int h, const float *vals, int n,
                 uint16_t col, float vmin, float vmax) {
    if (n < 2) return;
    float span = vmax - vmin;
    if (span <= 0.0001f) span = 1.0f;
    int prevX = x, prevY = y + h - 1;
    for (int i = 0; i < n; i++) {
        float f = (vals[i] - vmin) / span;
        if (f < 0) f = 0;
        if (f > 1) f = 1;
        int px = x + (int)((float)i * (w - 1) / (n - 1));
        int py = y + h - 1 - (int)(f * (h - 1));
        if (i > 0) gfx.drawLine(prevX, prevY, px, py, col);
        prevX = px;
        prevY = py;
    }
}

uint16_t uiBatteryColor(int pct, bool charging) {
    if (charging) return COL_OK_TXT;
    if (pct <= 10) return COL_STOP;
    if (pct <= 25) return COL_WARN;
    return COL_ACCENT;
}
