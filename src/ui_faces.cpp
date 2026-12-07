#include "ui_faces.h"
#include <M5Unified.h>
#include <WiFi.h>
#include <math.h>
#include <string.h>
#include "svc_env.h"
#include "svc_ledger.h"
#include "svc_mesh.h"
#include "svc_motion.h"
#include "svc_omni.h"
#include "svc_power.h"
#include "svc_settings.h"
#include "svc_time.h"
#include "svc_wave.h"
#include "ui_theme.h"
#include "watch_state.h"

const char *const kFaceNames[FACE_COUNT] = {
    "CHRONO", "VITALS", "WAVE",   "ENV",   "OMNI",
    "MOTION", "MESH",   "LEDGER", "SYSTEM"};

// Actions that live in main.cpp.
void actionSyncTime();
void actionSleepNow();

// --- history buffers --------------------------------------------------------
static const int HIST_N = 60;
static float g_battHist[HIST_N];
static float g_drawHist[HIST_N];
static int g_histCount = 0;
static uint32_t g_lastHistMs = 0;

// SYSTEM face row hit-testing
static int g_sysRowHit = -1;

void facesBegin() {
    for (int i = 0; i < HIST_N; i++) {
        g_battHist[i] = 0;
        g_drawHist[i] = 0;
    }
}

void facesSample(uint32_t nowMs) {
    if (nowMs - g_lastHistMs < 30000 && g_histCount > 0) return;
    g_lastHistMs = nowMs;
    for (int i = HIST_N - 1; i > 0; i--) {
        g_battHist[i] = g_battHist[i - 1];
        g_drawHist[i] = g_drawHist[i - 1];
    }
    g_battHist[0] = (float)g_pwr.batPct;
    g_drawHist[0] = g_pwr.avgDrawMa;
    if (g_histCount < HIST_N) g_histCount++;
}

void facesGoto(WatchFace f, int8_t dir) {
    if (f == g_ui.face) return;
    g_ui.face = f;
    g_ui.transition = dir;
    g_ui.transitionMs = millis();
    // Radios and the microphone only run on the face that needs them.
    if (f != FACE_OMNI && omniActive()) omniEnd();
    settingsSaveSoon();
}

// ===========================================================================
// Header / footer
// ===========================================================================
static void drawHeader(uint32_t nowMs) {
    gfx.fillRect(0, 0, SCREEN_W, HDR_H, COL_PANEL);
    gfx.drawFastHLine(0, HDR_H - 1, SCREEN_W, COL_DIM);

    gfx.setTextSize(1);
    gfx.setTextColor(COL_ACCENT);
    gfx.setCursor(8, 9);
    gfx.print(kFaceNames[g_ui.face]);

    if (g_ui.face != FACE_CHRONO) {
        WallClock wc = timeNow();
        char t[10];
        bool pm = false;
        timeFormatClock(wc, t, sizeof(t), &pm);
        uiCenterText(SCREEN_W / 2, 9, t, COL_TEXT, 1);
    }

    int x = SCREEN_W - 8;
    char b[16];
    snprintf(b, sizeof(b), "%d%%", g_pwr.batPct);
    uint16_t bc = uiBatteryColor(g_pwr.batPct, g_pwr.charging);
    uiRightText(x, 9, b, bc, 1);
    x -= (int)strlen(b) * 6 + 6;

    gfx.drawRoundRect(x - 20, 7, 18, 11, 2, COL_MUTED);
    gfx.fillRect(x - 2, 10, 2, 5, COL_MUTED);
    int fw = (int)(14.0f * (g_pwr.batPct / 100.0f));
    if (fw > 0) gfx.fillRect(x - 18, 9, fw, 7, bc);
    x -= 28;

    if (g_pwr.charging) {
        uiRightText(x, 9, "CHG", COL_OK_TXT, 1);
        x -= 24;
    }
    if (g_mesh.ready) {
        char m[10];
        snprintf(m, sizeof(m), "M%d", meshLivePeerCount(nowMs));
        uiRightText(x, 9, m, COL_VIOLET, 1);
        x -= 20;
    }
    if (g_running) {
        gfx.fillCircle(x - 4, 13, 3, g_motorOn ? COL_OK_TXT : COL_WARN);
    }
}

static void drawFooter() {
    int y = SCREEN_H - FTR_H;
    gfx.fillRect(0, y, SCREEN_W, FTR_H, COL_PANEL);
    gfx.drawFastHLine(0, y, SCREEN_W, COL_DIM);

    int total = FACE_COUNT;
    int dotSpan = 10;
    int startX = (SCREEN_W - (total - 1) * dotSpan) / 2;
    for (int i = 0; i < total; i++) {
        int cx = startX + i * dotSpan;
        if (i == (int)g_ui.face) {
            gfx.fillCircle(cx, y + 6, 3, COL_ACCENT);
        } else {
            gfx.fillCircle(cx, y + 6, 2, COL_DIM);
        }
    }

    gfx.setTextSize(1);
    gfx.setTextColor(COL_MUTED);
    gfx.setCursor(6, y + 13);
    gfx.print("TAP ");
    gfx.setTextColor(COL_TEXT);
    gfx.print(facesTapHint());

    char hold[40];
    snprintf(hold, sizeof(hold), "HOLD %s", facesHoldHint());
    uiRightText(SCREEN_W - 6, y + 13, hold, COL_MUTED, 1);
}

// ===========================================================================
// CHRONO
// ===========================================================================
static void faceChrono(uint32_t nowMs) {
    (void)nowMs;
    WallClock wc = timeNow();
    char t[10];
    bool pm = false;
    timeFormatClock(wc, t, sizeof(t), &pm);

    gfx.setFont(&fonts::Font7);
    gfx.setTextSize(1);
    gfx.setTextColor(wc.valid ? COL_TEXT : COL_MUTED);
    int tw = gfx.textWidth(t);
    gfx.setCursor(14, BODY_Y + 16);
    gfx.print(t);
    gfx.setFont(&fonts::Font0);

    if (!g_time.use24h && wc.valid) {
        uiLabel(18 + tw, BODY_Y + 24, pm ? "PM" : "AM", COL_ACCENT, 1);
    }
    if (wc.valid) {
        char sec[6];
        snprintf(sec, sizeof(sec), ":%02d", wc.second);
        uiLabel(18 + tw, BODY_Y + 40, sec, COL_MUTED, 1);
    }

    char d[24];
    timeFormatDate(wc, d, sizeof(d));
    uiLabel(16, BODY_Y + 90, d, COL_ACCENT, 2);

    char s[24];
    snprintf(s, sizeof(s), "%lu steps", (unsigned long)g_motion.steps);
    uiLabel(16, BODY_Y + 116, s, COL_MUTED, 1);

    const char *waveTxt = !g_running ? "wave stopped"
                                     : (g_mode == MODE_WAVE ? "wave running"
                                                            : "square running");
    uiLabel(16, BODY_Y + 132, waveTxt, g_running ? COL_OK_TXT : COL_MUTED, 1);

    if (g_env.present) {
        char e[28];
        snprintf(e, sizeof(e), "%.1fC  %.0f%%RH", g_env.tempC, g_env.humidity);
        uiLabel(16, BODY_Y + 148, e, COL_MUTED, 1);
    } else if (!g_time.ntpSynced) {
        uiLabel(16, BODY_Y + 148, "hold to sync clock", COL_WARN, 1);
    }

    int cx = 264, cy = BODY_Y + 66, r = 38;
    uiRing(cx, cy, r, 8, g_pwr.batPct / 100.0f,
           uiBatteryColor(g_pwr.batPct, g_pwr.charging));
    char bp[8];
    snprintf(bp, sizeof(bp), "%d", g_pwr.batPct);
    uiCenterText(cx, cy - 10, bp, COL_TEXT, 2);
    uiCenterText(cx, cy + 8, g_pwr.charging ? "CHG" : "%", COL_MUTED, 1);

    if (g_pwr.estMinutesLeft > 0) {
        char rt[20];
        int mins = (int)g_pwr.estMinutesLeft;
        snprintf(rt, sizeof(rt), "%dh%02dm left", mins / 60, mins % 60);
        uiCenterText(cx, BODY_Y + 116, rt, COL_MUTED, 1);
    } else if (g_pwr.charging) {
        uiCenterText(cx, BODY_Y + 116, "charging", COL_OK_TXT, 1);
    }

    uiBar(224, BODY_Y + 138, 80, 6, g_motion.activity, COL_BAR_ENV);
    uiCenterText(cx, BODY_Y + 148, "activity", COL_MUTED, 1);
}

// ===========================================================================
// VITALS
// ===========================================================================
static void faceVitals(uint32_t nowMs) {
    uiPanel(6, BODY_Y + 4, 152, 84, COL_PANEL, "BATTERY");
    char v[24];
    snprintf(v, sizeof(v), "%d%%", g_pwr.batPct);
    uiValue(14, BODY_Y + 22, v, uiBatteryColor(g_pwr.batPct, g_pwr.charging), 3);
    snprintf(v, sizeof(v), "%ld mV", (long)g_pwr.batMv);
    uiLabel(14, BODY_Y + 52, v, COL_MUTED, 1);
    snprintf(v, sizeof(v), "%ld mA", (long)g_pwr.batMa);
    uiLabel(14, BODY_Y + 66, v, COL_MUTED, 1);
    uiRightText(152, BODY_Y + 66, powerSourceName(), COL_ACCENT, 1);

    uiPanel(164, BODY_Y + 4, 150, 84, COL_PANEL, "ENDURANCE");
    if (g_pwr.estMinutesLeft > 0) {
        int mins = (int)g_pwr.estMinutesLeft;
        snprintf(v, sizeof(v), "%dh%02dm", mins / 60, mins % 60);
        uiValue(172, BODY_Y + 22, v, COL_TEXT, 3);
    } else {
        uiValue(172, BODY_Y + 22, g_pwr.charging ? "CHG" : "--", COL_OK_TXT, 3);
    }
    snprintf(v, sizeof(v), "draw %.0f mA", g_pwr.avgDrawMa);
    uiLabel(172, BODY_Y + 52, v, COL_MUTED, 1);
    snprintf(v, sizeof(v), "model %.0f mA", powerModelledDrawMa());
    uiLabel(172, BODY_Y + 66, v, COL_MUTED, 1);

    uiPanel(6, BODY_Y + 92, 308, 46, COL_PANEL2, "BATTERY %  /  DRAW mA");
    if (g_histCount > 2) {
        uiSparkline(12, BODY_Y + 108, 140, 24, g_battHist, g_histCount,
                    COL_ACCENT, 0.0f, 100.0f);
        uiSparkline(168, BODY_Y + 108, 140, 24, g_drawHist, g_histCount,
                    COL_BAR_DUTY, 0.0f, 260.0f);
    } else {
        uiLabel(12, BODY_Y + 114, "collecting samples...", COL_MUTED, 1);
    }

    char up[16], run[16], line[72];
    uint32_t bootS = (nowMs - g_ui.bootMs) / 1000UL;
    uint32_t runS = currentRunMs(nowMs) / 1000UL;
    snprintf(up, sizeof(up), "%02lu:%02lu:%02lu", (unsigned long)(bootS / 3600),
             (unsigned long)((bootS % 3600) / 60), (unsigned long)(bootS % 60));
    snprintf(run, sizeof(run), "%02lu:%02lu:%02lu", (unsigned long)(runS / 3600),
             (unsigned long)((runS % 3600) / 60), (unsigned long)(runS % 60));
    snprintf(line, sizeof(line), "up %s  run %s  heap %uk  psram %uk", up, run,
             (unsigned)(ESP.getFreeHeap() / 1024),
             (unsigned)(ESP.getFreePsram() / 1024));
    uiLabel(10, BODY_Y + 144, line, COL_MUTED, 1);

    snprintf(line, sizeof(line), "bright %d%%  timeout %lus  %s  wifi %s",
             g_ui.brightness, (unsigned long)(g_ui.screenTimeoutMs / 1000),
             g_ui.autoBright ? "auto" : "manual", g_ui.wifiOn ? "on" : "off");
    uiLabel(10, BODY_Y + 158, line, COL_MUTED, 1);
}

// ===========================================================================
// WAVE
// ===========================================================================
static void faceWave(uint32_t nowMs) {
    const bool running = g_running;
    const PulseMode mode = g_mode;
    const uint16_t powerLevel = snapU16(&g_powerLevel);
    const uint16_t liveDuty = snapU16(&g_liveDuty);
    const float ohmHz = snapF(&g_ohmHz);
    const bool ambient = g_env.present && g_ambientTune;
    const int powerPct = (int)(powerLevel * 100UL / PWM_MAX_DUTY);
    const int dutyPct = (int)(liveDuty * 100UL / PWM_MAX_DUTY);

    float heroHz = PULSE_HZ;
    const char *heroTag = "pulse";
    if (mode == MODE_WAVE) {
        heroHz = ohmHz;
        heroTag = "Ohm";
    } else if (mode == MODE_FOCUS) {
        heroHz = FOCUS_HZ;
        heroTag = "focus";
    } else if (mode == MODE_BREATH || mode == MODE_WINDDOWN) {
        heroHz = PULSE_HZ;
        heroTag = "soft";
    }

    uiPanel(6, BODY_Y + 4, 308, 44, COL_PANEL);
    char sub[56];
    snprintf(sub, sizeof(sub), "%s  -  core %lu%s", pulseModeName(mode),
             (unsigned long)g_waveCore, ambient ? "  -  ENV" : "");
    uiLabel(14, BODY_Y + 9, sub, COL_MUTED, 1);
    char hero[20];
    snprintf(hero, sizeof(hero), "%.2f Hz", heroHz);
    uiValue(14, BODY_Y + 22, hero, COL_TEXT, 2);
    uiLabel(14 + (int)strlen(hero) * 12 + 8, BODY_Y + 30, heroTag, COL_ACCENT,
            1);

    const char *statusTxt = !running ? "STOPPED" : pulseModeName(mode);
    uint16_t statusBg = !running ? COL_STOP : (g_motorOn ? COL_OK : COL_WARN);
    gfx.fillRoundRect(210, BODY_Y + 12, 96, 20, 10, statusBg);
    gfx.setTextSize(1);
    gfx.setTextColor(COL_BG, statusBg);
    gfx.setCursor(210 + (96 - (int)strlen(statusTxt) * 6) / 2, BODY_Y + 18);
    gfx.print(statusTxt);

    uiPanel(6, BODY_Y + 52, 186, 76, COL_PANEL, "DRIVE");
    char s[10];
    snprintf(s, sizeof(s), "%d%%", dutyPct);
    uiMetricRow(14, BODY_Y + 70, 170, "DUTY", liveDuty / (float)PWM_MAX_DUTY,
                COL_BAR_DUTY, s);
    snprintf(s, sizeof(s), "%.0f%%", g_liveEnvelope * 100.0f);
    uiMetricRow(14, BODY_Y + 96, 170,
                mode == MODE_FOCUS ? "NOISE" : "BREATH", g_liveEnvelope,
                COL_BAR_ENV, s);

    uiPanel(198, BODY_Y + 52, 116, 76, COL_PANEL, "SESSION");
    snprintf(s, sizeof(s), "%d%%", powerPct);
    uiMetricRow(206, BODY_Y + 70, 100, "POWER", powerPct / 100.0f, COL_ACCENT,
                s);
    if (g_sessionDeadlineMs && running && nowMs < g_sessionDeadlineMs) {
        uint32_t leftS = (g_sessionDeadlineMs - nowMs) / 1000UL;
        snprintf(s, sizeof(s), "%lu:%02lu", (unsigned long)(leftS / 60),
                 (unsigned long)(leftS % 60));
        uiMetricRow(206, BODY_Y + 96, 100, "LEFT",
                    (float)(g_sessionDeadlineMs - nowMs) /
                        (float)(g_sessionLimitMs ? g_sessionLimitMs : 1),
                    COL_BAR_RAMP, s);
    } else {
        snprintf(s, sizeof(s), "%.0f%%", g_liveRamp * 100.0f);
        uiMetricRow(206, BODY_Y + 96, 100, "RAMP", g_liveRamp, COL_BAR_RAMP, s);
    }

    int chipX = 8;
    uiChip(chipX, BODY_Y + 134, "SOFT", g_softRipple);
    chipX += 44;
    uiChip(chipX, BODY_Y + 134, "AF", g_antiFatigue && mode == MODE_WAVE);
    chipX += 32;
    uiChip(chipX, BODY_Y + 134, "TIM", g_sessionLimitMs != 0);
    chipX += 36;
    uiChip(chipX, BODY_Y + 134, "AMB", ambient);
    chipX += 40;
    uiChip(chipX, BODY_Y + 134, "SPK", g_ui.speakerHaptic);

    char c[24];
    if (mode == MODE_SQUARE) {
        snprintf(c, sizeof(c), "P %lu", (unsigned long)g_pulseCount);
    } else {
        snprintf(c, sizeof(c), "B %lu", (unsigned long)g_breathCycles);
    }
    uiRightText(SCREEN_W - 10, BODY_Y + 138, c, COL_MUTED, 1);

    const char *hint = "hold: cycle FOCUS/BREATH/WINDDOWN/WAVE";
    if (mode == MODE_FOCUS) {
        hint = "FOCUS block ~25m  -  steady 14.3Hz + noise";
    } else if (mode == MODE_BREATH) {
        hint = "BREATH urge cue ~12m  -  0.1Hz swell";
    } else if (mode == MODE_WINDDOWN) {
        hint = "WINDDOWN ~20m  -  soft 7.83";
    }
    uiLabel(8, BODY_Y + 156, hint, COL_DIM, 1);
}

// ===========================================================================
// ENV
// ===========================================================================
static void faceEnv(uint32_t nowMs) {
    (void)nowMs;
    if (!g_env.present) {
        uiPanel(6, BODY_Y + 4, 308, 88, COL_PANEL, "ENV III NOT DETECTED");
        uiLabel(14, BODY_Y + 24, "Port A (G1/G2) sits on the CoreS3 itself,", COL_TEXT, 1);
        uiLabel(14, BODY_Y + 38, "so it survives removing the base.", COL_TEXT, 1);
        uiLabel(14, BODY_Y + 58, "Port A is an I2C bus, not one socket:", COL_ACCENT, 1);
        uiLabel(14, BODY_Y + 72, "a Grove hub gives you ENV III and more.", COL_ACCENT, 1);
        uiPanel(6, BODY_Y + 96, 308, 46, COL_PANEL2, "INTERNAL LIGHT SENSOR");
        if (g_env.alsPresent) {
            char l[48];
            snprintf(l, sizeof(l), "%u lux   prox %u%s", g_env.alsLux,
                     g_env.proximity, g_env.covered ? "   COVERED" : "");
            uiLabel(14, BODY_Y + 118, l, COL_TEXT, 1);
        } else {
            uiLabel(14, BODY_Y + 118, "LTR-553 not responding", COL_MUTED, 1);
        }
        uiLabel(10, BODY_Y + 152, "HOLD to rescan Port A", COL_DIM, 1);
        return;
    }

    char v[24];
    uiPanel(6, BODY_Y + 4, 152, 64, COL_PANEL, "TEMPERATURE");
    snprintf(v, sizeof(v), "%.1f", g_env.tempC);
    uiValue(14, BODY_Y + 22, v, COL_TEXT, 3);
    uiLabel(14 + (int)strlen(v) * 18 + 4, BODY_Y + 30, "C", COL_ACCENT, 2);
    snprintf(v, sizeof(v), "%.1f F", g_env.tempC * 9.0f / 5.0f + 32.0f);
    uiLabel(14, BODY_Y + 50, v, COL_MUTED, 1);

    uiPanel(164, BODY_Y + 4, 150, 64, COL_PANEL, "HUMIDITY");
    snprintf(v, sizeof(v), "%.0f", g_env.humidity);
    uiValue(172, BODY_Y + 22, v, COL_TEXT, 3);
    uiLabel(172 + (int)strlen(v) * 18 + 4, BODY_Y + 30, "%RH", COL_ACCENT, 1);
    uiBar(172, BODY_Y + 52, 134, 6, g_env.humidity / 100.0f, COL_BAR_ENV);

    uiPanel(6, BODY_Y + 72, 152, 64, COL_PANEL, "PRESSURE");
    snprintf(v, sizeof(v), "%.0f", g_env.pressureHpa);
    uiValue(14, BODY_Y + 90, v, COL_TEXT, 3);
    uiLabel(14 + (int)strlen(v) * 18 + 4, BODY_Y + 98, "hPa", COL_ACCENT, 1);
    snprintf(v, sizeof(v), "alt %.0f m", g_env.altitudeM);
    uiLabel(14, BODY_Y + 118, v, COL_MUTED, 1);

    uiPanel(164, BODY_Y + 72, 150, 64, COL_PANEL, "AMBIENT TUNE");
    snprintf(v, sizeof(v), "%.2f Hz", snapF(&g_ohmHz));
    uiValue(172, BODY_Y + 90, v, g_ambientTune ? COL_OK_TXT : COL_MUTED, 2);
    uiBar(172, BODY_Y + 112, 134, 6,
          (snapF(&g_ohmHz) - OHM_HZ_MIN) / (OHM_HZ_MAX - OHM_HZ_MIN),
          COL_ACCENT, (OHM_HZ_BASE - OHM_HZ_MIN) / (OHM_HZ_MAX - OHM_HZ_MIN));
    uiLabel(172, BODY_Y + 122, g_ambientTune ? "tracking pressure" : "fixed 136.1",
            COL_MUTED, 1);

    char l[52];
    if (g_env.alsPresent) {
        snprintf(l, sizeof(l), "light %u lux   prox %u%s", g_env.alsLux,
                 g_env.proximity, g_env.covered ? "   COVERED" : "");
    } else {
        snprintf(l, sizeof(l), "internal light sensor unavailable");
    }
    uiLabel(10, BODY_Y + 142, l, COL_MUTED, 1);
    uiLabel(10, BODY_Y + 156, "novelty desk tuning - not a therapy claim", COL_DIM, 1);
}

// ===========================================================================
// OMNI  (microphone as software-defined transducer)
// ===========================================================================
static void faceOmni(uint32_t nowMs) {
    (void)nowMs;
    if (!omniActive()) {
        uiPanel(6, BODY_Y + 4, 308, 84, COL_PANEL, "OMNI-PROBE IDLE");
        uiLabel(14, BODY_Y + 24, "The microphone is a general transducer:", COL_TEXT, 1);
        uiLabel(14, BODY_Y + 40, "one part, many measurements, decided", COL_TEXT, 1);
        uiLabel(14, BODY_Y + 56, "in software instead of bought as parts.", COL_TEXT, 1);
        uiLabel(14, BODY_Y + 100, "TAP to start capture (about 12 mA)", COL_ACCENT, 1);
        uiLabel(14, BODY_Y + 118, "mic and speaker share one I2S bus, so", COL_MUTED, 1);
        uiLabel(14, BODY_Y + 132, "SPK haptic switches off while probing", COL_MUTED, 1);
        return;
    }

    int gx = 8, gy = BODY_Y + 6, gw = 304, gh = 104;
    gfx.fillRoundRect(gx, gy, gw, gh, 4, COL_PANEL);
    int bw = gw / OMNI_BANDS;
    for (int b = 0; b < OMNI_BANDS; b++) {
        float f = g_omni.bands[b];
        int h = (int)(f * (gh - 8));
        if (h < 1) h = 1;
        uint16_t col = f > 0.75f ? COL_STOP : (f > 0.45f ? COL_AMBER : COL_ACCENT);
        gfx.fillRect(gx + 2 + b * bw, gy + gh - 4 - h, bw - 2, h, col);
    }

    char v[32];
    uiPanel(6, BODY_Y + 114, 100, 46, COL_PANEL2, "PEAK");
    snprintf(v, sizeof(v), "%.0f", g_omni.peakHz);
    uiValue(14, BODY_Y + 130, v, COL_TEXT, 2);
    uiLabel(14 + (int)strlen(v) * 12 + 4, BODY_Y + 136, "Hz", COL_ACCENT, 1);

    uiPanel(110, BODY_Y + 114, 100, 46, COL_PANEL2, "LEVEL");
    snprintf(v, sizeof(v), "%.0f", g_omni.rmsDb);
    uiValue(118, BODY_Y + 130, v, COL_TEXT, 2);
    uiLabel(118 + (int)strlen(v) * 12 + 4, BODY_Y + 136, "dB", COL_ACCENT, 1);

    uiPanel(214, BODY_Y + 114, 100, 46, COL_PANEL2, "MAINS HUM");
    bool humDetected = g_omni.hum60 > 0.02f;
    uiValue(222, BODY_Y + 130, humDetected ? "YES" : "no",
            humDetected ? COL_AMBER : COL_MUTED, 2);
    uiBar(222, BODY_Y + 150, 84, 4, fminf(g_omni.hum60 * 20.0f, 1.0f), COL_AMBER);
}

// ===========================================================================
// MOTION
// ===========================================================================
static void faceMotion(uint32_t nowMs) {
    (void)nowMs;
    if (!g_motion.imuOk) {
        uiPanel(6, BODY_Y + 4, 308, 60, COL_PANEL, "IMU");
        uiLabel(14, BODY_Y + 28, "BMI270 not detected", COL_STOP, 1);
        return;
    }

    char v[40];
    uiPanel(6, BODY_Y + 4, 152, 76, COL_PANEL, "STEPS");
    snprintf(v, sizeof(v), "%lu", (unsigned long)g_motion.steps);
    uiValue(14, BODY_Y + 22, v, COL_TEXT, 3);
    uiBar(14, BODY_Y + 56, 136, 8, fminf(g_motion.steps / 10000.0f, 1.0f),
          COL_OK_TXT);
    uiLabel(14, BODY_Y + 66, "goal 10000", COL_MUTED, 1);

    uiPanel(164, BODY_Y + 4, 150, 76, COL_PANEL, "COMPASS");
    int cx = 200, cy = BODY_Y + 44;
    gfx.drawCircle(cx, cy, 24, COL_DIM);
    if (g_motion.headingDeg >= 0) {
        float rad = (g_motion.headingDeg - 90.0f) * (float)M_PI / 180.0f;
        int nx = cx + (int)(20 * cosf(rad));
        int ny = cy + (int)(20 * sinf(rad));
        gfx.drawLine(cx, cy, nx, ny, COL_STOP);
        gfx.fillCircle(nx, ny, 3, COL_STOP);
        snprintf(v, sizeof(v), "%.0f", g_motion.headingDeg);
        uiValue(238, BODY_Y + 34, v, COL_TEXT, 2);
    } else {
        uiLabel(236, BODY_Y + 40, "no mag", COL_MUTED, 1);
    }
    if (motionCompassCalibrating()) {
        uiLabel(172, BODY_Y + 64, "CAL: rotate figure 8", COL_WARN, 1);
    }

    uiPanel(6, BODY_Y + 84, 308, 58, COL_PANEL, "ORIENTATION");
    snprintf(v, sizeof(v), "pitch %+.0f   roll %+.0f", g_motion.pitchDeg,
             g_motion.rollDeg);
    uiLabel(14, BODY_Y + 102, v, COL_TEXT, 1);
    uiLabel(14, BODY_Y + 118, "activity", COL_MUTED, 1);
    uiBar(14, BODY_Y + 128, 150, 6, g_motion.activity, COL_BAR_ENV);

    int lx = 250, ly = BODY_Y + 114, lr = 20;
    gfx.drawCircle(lx, ly, lr, COL_DIM);
    gfx.drawCircle(lx, ly, 4, COL_DIM);
    float bxf = g_motion.rollDeg / 45.0f * lr;
    float byf = -g_motion.pitchDeg / 45.0f * lr;
    if (bxf > lr) bxf = lr;
    if (bxf < -lr) bxf = -lr;
    if (byf > lr) byf = lr;
    if (byf < -lr) byf = -lr;
    gfx.fillCircle(lx + (int)bxf, ly + (int)byf, 4, COL_ACCENT);

    snprintf(v, sizeof(v), "wrist wake %s   %s", g_ui.wristWake ? "on" : "off",
             g_motion.wristRaised ? "raised" : "down");
    uiLabel(10, BODY_Y + 148, v, COL_MUTED, 1);
    snprintf(v, sizeof(v), "a %+.2f %+.2f %+.2f g", g_motion.ax, g_motion.ay,
             g_motion.az);
    uiLabel(10, BODY_Y + 162, v, COL_DIM, 1);
}

// ===========================================================================
// MESH
// ===========================================================================
static void faceMesh(uint32_t nowMs) {
    if (!g_mesh.ready) {
        uiPanel(6, BODY_Y + 4, 308, 96, COL_PANEL, "SOVEREIGN MESH OFF");
        uiLabel(14, BODY_Y + 26, "ESP-NOW peer discovery: no router,", COL_TEXT, 1);
        uiLabel(14, BODY_Y + 42, "no broker, no account, no cloud.", COL_TEXT, 1);
        uiLabel(14, BODY_Y + 62, "The radio exists only while it runs.", COL_ACCENT, 1);
        uiLabel(14, BODY_Y + 78, "Off costs 0 mA, on costs about 85 mA.", COL_ACCENT, 1);
        uiLabel(14, BODY_Y + 112, "TAP to bring the mesh up", COL_OK_TXT, 1);
        return;
    }

    char v[48];
    uiPanel(6, BODY_Y + 4, 308, 40, COL_PANEL);
    snprintf(v, sizeof(v), "%s  ch%d", g_mesh.selfName, g_mesh.channel);
    uiLabel(14, BODY_Y + 10, v, COL_ACCENT, 1);
    snprintf(v, sizeof(v), "%02X:%02X:%02X:%02X:%02X:%02X", g_mesh.selfMac[0],
             g_mesh.selfMac[1], g_mesh.selfMac[2], g_mesh.selfMac[3],
             g_mesh.selfMac[4], g_mesh.selfMac[5]);
    uiLabel(14, BODY_Y + 26, v, COL_MUTED, 1);
    snprintf(v, sizeof(v), "tx %lu  rx %lu", (unsigned long)g_mesh.sent,
             (unsigned long)g_mesh.recv);
    uiRightText(SCREEN_W - 12, BODY_Y + 26, v, COL_MUTED, 1);

    int live = meshLivePeerCount(nowMs);
    snprintf(v, sizeof(v), "PEERS  %d", live);
    uiPanel(6, BODY_Y + 48, 308, 90, COL_PANEL2, v);

    int row = 0;
    for (int i = 0; i < MESH_MAX_PEERS && row < 4; i++) {
        MeshPeer &p = g_mesh.peers[i];
        if (!p.used) continue;
        if ((nowMs - p.lastSeenMs) > MESH_PEER_TIMEOUT_MS) continue;
        int y = BODY_Y + 68 + row * 17;
        gfx.fillCircle(16, y + 4, 3, COL_OK_TXT);
        uiLabel(26, y, p.name[0] ? p.name : "?", COL_TEXT, 1);
        snprintf(v, sizeof(v), "%02X%02X", p.mac[4], p.mac[5]);
        uiLabel(104, y, v, COL_MUTED, 1);
        if (p.batPct >= 0) {
            snprintf(v, sizeof(v), "%d%%", p.batPct);
            uiLabel(152, y, v, uiBatteryColor(p.batPct, false), 1);
        }
        snprintf(v, sizeof(v), "%lus ago",
                 (unsigned long)((nowMs - p.lastSeenMs) / 1000));
        uiRightText(SCREEN_W - 14, y, v, COL_MUTED, 1);
        row++;
    }
    if (row == 0) {
        uiLabel(16, BODY_Y + 72, "listening... power on another M5 node", COL_MUTED, 1);
    }

    if (g_mesh.lastIntent[0]) {
        char l[48];
        snprintf(l, sizeof(l), "last intent: %s", g_mesh.lastIntent);
        uiLabel(10, BODY_Y + 144, l, COL_VIOLET, 1);
    }
    uiLabel(10, BODY_Y + 158, "HOLD broadcasts a PING intent", COL_DIM, 1);
}

// ===========================================================================
// LEDGER
// ===========================================================================
static void faceLedger(uint32_t nowMs) {
    (void)nowMs;
    char v[72];
    uiPanel(6, BODY_Y + 4, 308, 58, COL_PANEL, "HASH CHAIN");
    snprintf(v, sizeof(v), "%lu", (unsigned long)g_ledger.seq);
    uiValue(14, BODY_Y + 22, v, COL_TEXT, 3);
    uiLabel(14 + (int)strlen(v) * 18 + 8, BODY_Y + 32, "entries", COL_MUTED, 1);
    uiRightText(SCREEN_W - 14, BODY_Y + 12, g_ledger.sdOk ? "SD OK" : "NVS ONLY",
                g_ledger.sdOk ? COL_OK_TXT : COL_WARN, 1);

    uiPanel(6, BODY_Y + 66, 308, 46, COL_PANEL2, "HEAD  SHA-256");
    char hex[41];
    ledgerHeadHex(hex, sizeof(hex), 20);
    char firstHalf[21];
    memcpy(firstHalf, hex, 20);
    firstHalf[20] = 0;
    uiLabel(14, BODY_Y + 86, firstHalf, COL_ACCENT, 1);
    uiLabel(14, BODY_Y + 100, hex + 20, COL_ACCENT, 1);

    uiPanel(6, BODY_Y + 116, 308, 42, COL_PANEL, "LAST EVENT");
    snprintf(v, sizeof(v), "%s", g_ledger.lastEvent[0] ? g_ledger.lastEvent : "-");
    uiLabel(14, BODY_Y + 134, v, COL_TEXT, 1);
    snprintf(v, sizeof(v), "%lu this boot", (unsigned long)g_ledger.written);
    uiRightText(SCREEN_W - 14, BODY_Y + 134, v, COL_MUTED, 1);

    uiLabel(10, BODY_Y + 164, "each entry hashes the one before it", COL_DIM, 1);
}

// ===========================================================================
// SYSTEM
// ===========================================================================
static const char *svAutoBright() { return g_ui.autoBright ? "AUTO" : "MANUAL"; }
static const char *svWristWake() { return g_ui.wristWake ? "ON" : "OFF"; }
static const char *svClockFmt() { return g_time.use24h ? "24 H" : "12 H"; }
static const char *svMesh() { return g_mesh.ready ? "ON" : "OFF"; }
static const char *svSpk() { return g_ui.speakerHaptic ? "ON" : "OFF"; }

static char s_timeoutBuf[12];
static const char *svTimeout() {
    snprintf(s_timeoutBuf, sizeof(s_timeoutBuf), "%lu s",
             (unsigned long)(g_ui.screenTimeoutMs / 1000));
    return s_timeoutBuf;
}
static char s_brightBuf[12];
static const char *svBright() {
    snprintf(s_brightBuf, sizeof(s_brightBuf), "%d %%", g_ui.brightness);
    return s_brightBuf;
}
static char s_tzBuf[12];
static const char *svTz() {
    snprintf(s_tzBuf, sizeof(s_tzBuf), "UTC%+d", (int)(g_time.tzOffsetMin / 60));
    return s_tzBuf;
}

struct SysRow {
    const char *label;
    const char *(*value)();
};

static const SysRow kSysRows[] = {
    {"Brightness", svBright},
    {"Backlight", svAutoBright},
    {"Wrist wake", svWristWake},
    {"Screen timeout", svTimeout},
    {"Clock format", svClockFmt},
    {"Time zone", svTz},
    {"Sovereign mesh", svMesh},
    {"Speaker haptic", svSpk},
};
static const int kSysRowCount = (int)(sizeof(kSysRows) / sizeof(kSysRows[0]));
static const int SYS_ROW_H = 20;
static const int SYS_TOP = BODY_Y + 4;

static void faceSystem(uint32_t nowMs) {
    (void)nowMs;
    for (int i = 0; i < kSysRowCount; i++) {
        int y = SYS_TOP + i * SYS_ROW_H;
        uint16_t bg = (i & 1) ? COL_PANEL2 : COL_PANEL;
        if (i == g_sysRowHit) bg = COL_CHIP_ON;
        gfx.fillRect(6, y, 308, SYS_ROW_H - 2, bg);
        gfx.setTextSize(1);
        gfx.setTextColor(i == g_sysRowHit ? COL_BG : COL_TEXT);
        gfx.setCursor(14, y + 6);
        gfx.print(kSysRows[i].label);
        uiRightText(SCREEN_W - 14, y + 6, kSysRows[i].value(),
                    i == g_sysRowHit ? COL_BG : COL_ACCENT, 1);
    }
    int y = SYS_TOP + kSysRowCount * SYS_ROW_H + 4;
    char v[72];
    snprintf(v, sizeof(v), "wifi %s   NTP %s",
             WiFi.status() == WL_CONNECTED ? "connected" : "off",
             g_time.ntpSynced ? "synced" : "never");
    uiLabel(10, y, v, COL_MUTED, 1);
    uiLabel(10, y + 13, "HOLD a row to step it backwards", COL_DIM, 1);
}

// ===========================================================================
// Dispatch
// ===========================================================================
void facesDraw(uint32_t nowMs) {
    gfx.fillSprite(COL_BG);
    switch (g_ui.face) {
        case FACE_CHRONO: faceChrono(nowMs); break;
        case FACE_VITALS: faceVitals(nowMs); break;
        case FACE_WAVE:   faceWave(nowMs);   break;
        case FACE_ENV:    faceEnv(nowMs);    break;
        case FACE_OMNI:   faceOmni(nowMs);   break;
        case FACE_MOTION: faceMotion(nowMs); break;
        case FACE_MESH:   faceMesh(nowMs);   break;
        case FACE_LEDGER: faceLedger(nowMs); break;
        case FACE_SYSTEM: faceSystem(nowMs); break;
        default: break;
    }
    drawHeader(nowMs);
    drawFooter();

    if (g_ui.toast[0]) {
        if (nowMs < g_ui.toastUntilMs) {
            int w = (int)strlen(g_ui.toast) * 6 + 24;
            int x = (SCREEN_W - w) / 2;
            gfx.fillRoundRect(x, SCREEN_H - FTR_H - 30, w, 22, 6, COL_CHIP_ON);
            uiCenterText(SCREEN_W / 2, SCREEN_H - FTR_H - 23, g_ui.toast,
                         COL_BG, 1);
        } else {
            g_ui.toast[0] = '\0';
        }
    }
    uiPush();
}

const char *facesTapHint() {
    switch (g_ui.face) {
        case FACE_CHRONO: return "12/24 h";
        case FACE_VITALS: return "reset stats";
        case FACE_WAVE:   return "start/stop";
        case FACE_ENV:    return "ambient tune";
        case FACE_OMNI:   return omniActive() ? "stop probe" : "start probe";
        case FACE_MOTION: return "reset steps";
        case FACE_MESH:   return g_mesh.ready ? "mesh off" : "mesh on";
        case FACE_LEDGER: return "seal event";
        case FACE_SYSTEM: return "change row";
        default: return "-";
    }
}

const char *facesHoldHint() {
    switch (g_ui.face) {
        case FACE_CHRONO: return "sync time";
        case FACE_VITALS: return "sleep now";
        case FACE_WAVE:   return "mode";
        case FACE_ENV:    return "rescan A";
        case FACE_OMNI:   return "-";
        case FACE_MOTION: return "compass cal";
        case FACE_MESH:   return "ping";
        case FACE_LEDGER: return "remount SD";
        case FACE_SYSTEM: return "reverse";
        default: return "-";
    }
}

void facesTap(int x, int y) {
    (void)x;
    switch (g_ui.face) {
        case FACE_CHRONO:
            g_time.use24h = !g_time.use24h;
            watchToast(g_time.use24h ? "24 hour" : "12 hour");
            settingsSaveSoon();
            break;
        case FACE_VITALS:
            g_ui.runAccumMs = 0;
            g_ui.runSessionStartMs = millis();
            g_histCount = 0;
            watchToast("stats reset");
            break;
        case FACE_WAVE:
            waveMarkRunning(!g_running);
            watchToast(g_running ? "wave running" : "wave stopped");
            settingsSaveSoon();
            break;
        case FACE_ENV:
            g_ambientTune = !g_ambientTune;
            if (!g_ambientTune) g_ohmHz = OHM_HZ_BASE;
            watchToast(g_ambientTune ? "ambient on" : "ambient off");
            settingsSaveSoon();
            break;
        case FACE_OMNI:
            if (omniActive()) {
                omniEnd();
                watchToast("probe stopped");
            } else {
                if (g_ui.speakerHaptic) waveSetSpeakerHaptic(false);
                watchToast(omniBegin() ? "probe running" : "mic unavailable");
            }
            break;
        case FACE_MOTION:
            motionResetSteps();
            watchToast("steps reset");
            settingsSaveSoon();
            break;
        case FACE_MESH:
            if (g_mesh.ready) {
                meshEnd();
                watchToast("mesh off");
            } else {
                watchToast(meshBegin() ? "mesh up" : "mesh failed");
            }
            settingsSaveSoon();
            break;
        case FACE_LEDGER:
            ledgerAppend("MARK", "manual mark from watch");
            watchToast("event sealed");
            break;
        case FACE_SYSTEM: {
            int idx = (y - SYS_TOP) / SYS_ROW_H;
            if (idx < 0 || idx >= kSysRowCount) break;
            g_sysRowHit = idx;
            switch (idx) {
                case 0:
                    g_ui.brightness = (uint8_t)(g_ui.brightness + 15);
                    if (g_ui.brightness > BRIGHT_CEIL) g_ui.brightness = 15;
                    M5.Display.setBrightness(g_ui.brightness);
                    break;
                case 1: g_ui.autoBright = !g_ui.autoBright; break;
                case 2: g_ui.wristWake = !g_ui.wristWake; break;
                case 3:
                    g_ui.screenTimeoutMs += 4000;
                    if (g_ui.screenTimeoutMs > 30000) g_ui.screenTimeoutMs = 4000;
                    break;
                case 4: g_time.use24h = !g_time.use24h; break;
                case 5:
                    g_time.tzOffsetMin += 60;
                    if (g_time.tzOffsetMin > 840) g_time.tzOffsetMin = -720;
                    break;
                case 6:
                    if (g_mesh.ready) meshEnd(); else meshBegin();
                    break;
                case 7:
                    if (!g_ui.speakerHaptic && omniActive()) omniEnd();
                    waveSetSpeakerHaptic(!g_ui.speakerHaptic);
                    break;
                default: break;
            }
            settingsSaveSoon();
            break;
        }
        default: break;
    }
}

void facesHold(int x, int y) {
    (void)x;
    switch (g_ui.face) {
        case FACE_CHRONO: actionSyncTime(); break;
        case FACE_VITALS: actionSleepNow(); break;
        case FACE_WAVE: {
            // Cycle: WAVE -> FOCUS -> BREATH -> WINDDOWN -> SQUARE -> WAVE
            PulseMode next = (PulseMode)(((uint8_t)g_mode + 1) % MODE_COUNT);
            waveApplyProtocol(next);
            if (next == MODE_FOCUS || next == MODE_BREATH ||
                next == MODE_WINDDOWN) {
                waveMarkRunning(true);
            }
            char toast[28];
            snprintf(toast, sizeof(toast), "mode %s", pulseModeName(next));
            watchToast(toast);
            settingsSaveSoon();
            break;
        }
        case FACE_ENV:
            watchToast(envBegin() ? "ENV III found" : "nothing on Port A");
            break;
        case FACE_MOTION:
            motionCalibrateCompass(!motionCompassCalibrating());
            watchToast(motionCompassCalibrating() ? "rotate figure 8"
                                                  : "compass saved");
            break;
        case FACE_MESH:
            if (g_mesh.ready) {
                watchToast(meshBroadcastIntent("PING") ? "ping sent"
                                                       : "send failed");
            }
            break;
        case FACE_LEDGER:
            watchToast(ledgerMountSD() ? "SD mounted" : "no SD card");
            break;
        case FACE_SYSTEM: {
            int idx = (y - SYS_TOP) / SYS_ROW_H;
            if (idx < 0 || idx >= kSysRowCount) break;
            g_sysRowHit = idx;
            switch (idx) {
                case 0:
                    if (g_ui.brightness < 20) g_ui.brightness = BRIGHT_CEIL;
                    else g_ui.brightness = (uint8_t)(g_ui.brightness - 15);
                    M5.Display.setBrightness(g_ui.brightness);
                    break;
                case 3:
                    if (g_ui.screenTimeoutMs <= 4000) g_ui.screenTimeoutMs = 30000;
                    else g_ui.screenTimeoutMs -= 4000;
                    break;
                case 5:
                    g_time.tzOffsetMin -= 60;
                    if (g_time.tzOffsetMin < -720) g_time.tzOffsetMin = 840;
                    break;
                default: actionSyncTime(); break;
            }
            settingsSaveSoon();
            break;
        }
        default: break;
    }
}
