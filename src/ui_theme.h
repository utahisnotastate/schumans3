#pragma once
#include <M5Unified.h>
#include "watch_config.h"

// Palette — continuous with the original SCHUMAN dashboard so the watch reads
// as the same instrument, just wearable.
static const uint16_t COL_BG       = 0x0841;
static const uint16_t COL_PANEL    = 0x10A2;
static const uint16_t COL_PANEL2   = 0x18E3;
static const uint16_t COL_ACCENT   = 0x07FD;  // cyan
static const uint16_t COL_OK       = 0x2E4A;
static const uint16_t COL_OK_TXT   = 0xAFE5;
static const uint16_t COL_STOP     = 0xD1C7;
static const uint16_t COL_WARN     = 0xFE60;
static const uint16_t COL_MUTED    = 0x7BEF;
static const uint16_t COL_TEXT     = 0xEF7D;
static const uint16_t COL_DIM      = 0x4208;
static const uint16_t COL_BAR_BG   = 0x0861;
static const uint16_t COL_BAR_DUTY = 0xFDC0;
static const uint16_t COL_BAR_ENV  = 0x07FF;
static const uint16_t COL_BAR_RAMP = 0xAFE5;
static const uint16_t COL_CHIP_ON  = 0x02F2;
static const uint16_t COL_CHIP_OFF = 0x3186;
static const uint16_t COL_VIOLET   = 0x8815;
static const uint16_t COL_AMBER    = 0xFD00;

extern M5Canvas gfx;   // full-screen off-screen canvas (PSRAM)

bool uiBegin();
void uiPush();

// Widgets — all draw into `gfx`.
void uiPanel(int x, int y, int w, int h, uint16_t col = COL_PANEL,
             const char *title = nullptr);
void uiBar(int x, int y, int w, int h, float frac, uint16_t fill,
           float marker = -1.0f);
void uiChip(int x, int y, const char *label, bool on);
void uiLabel(int x, int y, const char *text, uint16_t col = COL_MUTED,
             uint8_t size = 1);
void uiValue(int x, int y, const char *text, uint16_t col = COL_TEXT,
             uint8_t size = 2);
void uiRightText(int xRight, int y, const char *text, uint16_t col,
                 uint8_t size = 1);
void uiCenterText(int xCenter, int y, const char *text, uint16_t col,
                  uint8_t size = 1);
void uiRing(int cx, int cy, int r, int thick, float frac, uint16_t fill,
            uint16_t bg = COL_BAR_BG);
void uiMetricRow(int x, int y, int w, const char *label, float frac,
                 uint16_t fill, const char *value);
void uiSparkline(int x, int y, int w, int h, const float *vals, int n,
                 uint16_t col, float vmin, float vmax);
uint16_t uiBatteryColor(int pct, bool charging);
