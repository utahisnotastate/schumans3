// ===========================================================================
// PRESERVED: the pre-watch single-file firmware (uncommitted working-tree
// version of src/main.cpp as it stood before the watch refactor).
//
// Kept verbatim so the "utahhealer-local" experiment can be rolled back to or
// A/B'd. Every behaviour here also lives in src/svc_wave.cpp, which the watch
// firmware uses; this file is reference only and is NOT compiled (it sits
// outside src/, so PlatformIO ignores it).
// ===========================================================================

#include <Arduino.h>
#include <M5Unified.h>
#include <M5UnitENV.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

// ---------------------------------------------------------------------------
// CoreS3 + Port B DC motor haptic pulse device.
//
// Architecture:
//  - Core 1: FreeRTOS wave task with vTaskDelayUntil (1 ms synthesis).
//            LEDC hardware owns the 20 kHz silent PWM carrier.
//  - Core 0: touch, serial, dashboard, optional ENV III (Port A) polling.
//
// Optional ENV III (Port A / red Grove): SHT30 + QMP6988. When present,
// ambient mode micro-adjusts the Ohm carrier from barometric pressure
// (and lightly from temperature) within 134–138 Hz. This is novelty
// "desk ambient" tuning — not atmospheric impedance matching, not a
// room-scale EM/acoustic therapy bubble, and not required to run.
//
// Modes: SQUARE (7.83 Hz) / WAVE (Ohm + ripple + 0.1 Hz envelope).
// Standalone: auto-starts WAVE with or without a PC / ENV III attached.
//
// LOCAL EXPERIMENT (utahhealer-inspired, not pushed upstream yet):
//  - Soft-square ripple (tanh(k*sin)) for a punchier 7.83 Hz thud
//  - Soft-start smoothstep ramp (~5 s) on START/boot
//  - Light anti-fatigue AM (~0.08 Hz) so all-day WAVE is less metronomic
// Rollback over serial: RIPPLE SINE / ANTIFATIGUE OFF / SOFTSTART OFF
// ---------------------------------------------------------------------------

static const int MOTOR_PIN = 8;             // Port B G8
static const int MOTOR_PIN2 = 9;            // Port B G9 held low
static const int PORTA_SDA = 2;             // CoreS3 Port A
static const int PORTA_SCL = 1;

static const float PULSE_HZ = 7.83f;
static const float OHM_HZ_BASE = 136.1f;
static const float OHM_HZ_MIN = 134.0f;
static const float OHM_HZ_MAX = 138.0f;
static const float WAVE_ENVELOPE_HZ = 0.1f;
static const float WAVE_MAX_FRACTION = 0.85f;
static const float SEA_LEVEL_PA = 101325.0f;
static const float RIPPLE_SOFTNESS = 0.12f;     // utahhealer soft_square default
static const float ANTI_FATIGUE_HZ = 0.08f;
static const float ANTI_FATIGUE_DEPTH = 0.08f;  // 8% depth
static const uint32_t SOFT_START_MS = 5000;

static const int PWM_RES_BITS = 10;
static const int PWM_MAX_DUTY = (1 << PWM_RES_BITS) - 1;
static const int PWM_CARRIER_HZ = 20000;
static const int PWM_CHANNEL = 0;

static const TickType_t WAVE_PERIOD_TICKS = pdMS_TO_TICKS(1);
static const uint32_t SQUARE_HALF_PERIOD_US =
    (uint32_t)((1000000.0f / PULSE_HZ) / 2.0f);
static const uint32_t ENV_POLL_MS = 2000;

enum PulseMode : uint8_t { MODE_SQUARE = 0, MODE_WAVE = 1 };

// --- Shared control / live meters ---
portMUX_TYPE g_mux = portMUX_INITIALIZER_UNLOCKED;
volatile bool g_running = true;
volatile PulseMode g_mode = MODE_WAVE;
volatile uint16_t g_powerLevel = PWM_MAX_DUTY;
volatile bool g_restartWave = true;
volatile float g_ohmHz = OHM_HZ_BASE;
volatile bool g_ambientTune = true;  // used only when ENV III is present
volatile bool g_softRipple = true;   // experimental default ON
volatile bool g_antiFatigue = true;
volatile bool g_softStartEn = true;
volatile uint32_t g_rampStartMs = 0;
volatile float g_liveRamp = 1.0f;

volatile bool g_motorOn = false;
volatile uint16_t g_liveDuty = 0;
volatile float g_liveEnvelope = 0.0f;
volatile float g_liveOhm = 0.0f;
volatile float g_liveRipple = 0.0f;
volatile uint32_t g_breathCycles = 0;
volatile uint32_t g_pulseCount = 0;
volatile uint32_t g_waveCore = 0;

// ENV III snapshot (Core 0 only writes)
bool g_envPresent = false;
bool g_envPressureOk = false;
bool g_envTempOk = false;
float g_pressureHpa = 0.0f;
float g_tempC = 0.0f;
float g_humidity = 0.0f;
float g_altitudeM = 0.0f;

SHT3X g_sht30;
QMP6988 g_qmp6988;
TaskHandle_t g_waveTask = nullptr;

uint32_t lastTelemetry = 0;
uint32_t lastUiMs = 0;
uint32_t lastEnvMs = 0;
uint32_t lastActivityMs = 0;
uint32_t bootMs = 0;
uint32_t runSessionStartMs = 0;
uint32_t runAccumMs = 0;

static const uint8_t BRIGHT_FULL = 80;
static const uint8_t BRIGHT_DIM = 10;
static const uint32_t IDLE_DIM_MS = 45000;
uint8_t g_brightness = BRIGHT_FULL;
bool g_screenDim = false;

static const int SCREEN_W = 320;
static const int SCREEN_H = 240;
static const uint16_t COL_BG = 0x0841;        // near-black navy
static const uint16_t COL_PANEL = 0x10A2;     // slate panel
static const uint16_t COL_PANEL2 = 0x18E3;    // slightly lighter slate
static const uint16_t COL_ACCENT = 0x07FD;    // cyan
static const uint16_t COL_OK = 0x2E4A;        // soft green fill
static const uint16_t COL_OK_TXT = 0xAFE5;    // light green text
static const uint16_t COL_STOP = 0xD1C7;      // soft red/coral
static const uint16_t COL_WARN = 0xFE60;      // amber
static const uint16_t COL_MUTED = 0x7BEF;     // cool grey
static const uint16_t COL_TEXT = 0xEF7D;      // off-white
static const uint16_t COL_DIM = 0x4208;       // dim rule
static const uint16_t COL_BAR_BG = 0x0861;
static const uint16_t COL_BAR_DUTY = 0xFDC0;  // warm amber duty
static const uint16_t COL_BAR_ENV = 0x07FF;
static const uint16_t COL_BAR_RAMP = 0xAFE5;
static const uint16_t COL_CHIP_ON = 0x02F2;
static const uint16_t COL_CHIP_OFF = 0x3186;

static inline uint16_t snapU16(volatile uint16_t *p) {
    portENTER_CRITICAL(&g_mux);
    uint16_t v = *p;
    portEXIT_CRITICAL(&g_mux);
    return v;
}

static inline float snapF(volatile float *p) {
    portENTER_CRITICAL(&g_mux);
    float v = *p;
    portEXIT_CRITICAL(&g_mux);
    return v;
}

static inline void setMotorDuty(uint16_t duty) {
    if (duty > PWM_MAX_DUTY) duty = PWM_MAX_DUTY;
    ledcWrite(PWM_CHANNEL, duty);
    g_liveDuty = duty;
    g_motorOn = duty > 0;
}

void formatUptime(char *buf, size_t n, uint32_t sec) {
    uint32_t h = sec / 3600UL;
    uint32_t m = (sec % 3600UL) / 60UL;
    uint32_t s = sec % 60UL;
    snprintf(buf, n, "%02lu:%02lu:%02lu", (unsigned long)h, (unsigned long)m,
             (unsigned long)s);
}

uint32_t currentRunMs(uint32_t nowMs) {
    if (!g_running) return runAccumMs;
    return runAccumMs + (nowMs - runSessionStartMs);
}

float clampOhm(float hz) {
    if (hz < OHM_HZ_MIN) return OHM_HZ_MIN;
    if (hz > OHM_HZ_MAX) return OHM_HZ_MAX;
    return hz;
}

// utahhealer soft_square: tanh(drive * sin) — punchier than pure sine ripple
float softSquare(float freqHz, float t, float softness) {
    float drive = 1.0f / fmaxf(softness, 0.001f);
    return tanhf(drive * sinf(2.0f * PI * freqHz * t));
}

float softStartScale(uint32_t nowMs) {
    if (!g_softStartEn) return 1.0f;
    uint32_t elapsed = nowMs - g_rampStartMs;
    if (elapsed >= SOFT_START_MS) return 1.0f;
    float x = elapsed / (float)SOFT_START_MS;
    return x * x * (3.0f - 2.0f * x);  // smoothstep
}

void beginSoftStart() {
    g_rampStartMs = millis();
    g_liveRamp = g_softStartEn ? 0.0f : 1.0f;
}

void wakeScreen() {
    lastActivityMs = millis();
    if (g_screenDim) {
        g_screenDim = false;
        M5.Display.setBrightness(g_brightness);
    }
}

void maybeDimScreen(uint32_t nowMs) {
    if (g_screenDim) return;
    if (nowMs - lastActivityMs < IDLE_DIM_MS) return;
    g_screenDim = true;
    M5.Display.setBrightness(BRIGHT_DIM);
}

// Novelty ambient detune from pressure (+ light temp). Not physics therapy.
float computeAmbientOhm(float pressurePa, float tempC, bool haveTemp) {
    float pressureVariance = (SEA_LEVEL_PA - pressurePa) / 1000.0f;
    float tempVariance = haveTemp ? ((25.0f - tempC) / 10.0f) : 0.0f;
    return clampOhm(OHM_HZ_BASE + pressureVariance * 0.05f +
                    tempVariance * 0.02f);
}

void drawBar(int x, int y, int w, int h, float frac, uint16_t fill,
             float marker = -1.0f) {
    if (frac < 0.0f) frac = 0.0f;
    if (frac > 1.0f) frac = 1.0f;
    M5.Lcd.fillRoundRect(x, y, w, h, h > 2 ? h / 2 : 1, COL_BAR_BG);
    int fw = (int)(frac * w + 0.5f);
    if (fw >= h) {
        M5.Lcd.fillRoundRect(x, y, fw, h, h > 2 ? h / 2 : 1, fill);
    } else if (fw > 0) {
        M5.Lcd.fillRect(x, y, fw, h, fill);
    }
    if (marker >= 0.0f) {
        if (marker > 1.0f) marker = 1.0f;
        int mx = x + (int)(marker * (w - 1));
        M5.Lcd.drawFastVLine(mx, y - 1, h + 2, COL_WARN);
    }
}

void drawChip(int x, int y, const char *label, bool on) {
    int w = 6 + (int)strlen(label) * 6;
    uint16_t bg = on ? COL_CHIP_ON : COL_CHIP_OFF;
    uint16_t fg = on ? COL_BG : COL_MUTED;
    M5.Lcd.fillRoundRect(x, y, w, 14, 3, bg);
    M5.Lcd.setTextSize(1);
    M5.Lcd.setTextColor(fg, bg);
    M5.Lcd.setCursor(x + 3, y + 3);
    M5.Lcd.print(label);
}

void drawMetricRow(int x, int y, int w, const char *label, float frac,
                   uint16_t fill, const char *value) {
    M5.Lcd.setTextSize(1);
    M5.Lcd.setTextColor(COL_MUTED, COL_PANEL);
    M5.Lcd.setCursor(x, y);
    M5.Lcd.print(label);
    M5.Lcd.setTextColor(COL_TEXT, COL_PANEL);
    M5.Lcd.setCursor(x + w - 34, y);
    M5.Lcd.print(value);
    drawBar(x, y + 12, w, 8, frac, fill);
}

void drawDashboard(bool fullRedraw) {
    const uint32_t nowMs = millis();
    const bool running = g_running;
    const bool motorOn = g_motorOn;
    const PulseMode mode = g_mode;
    const uint16_t powerLevel = snapU16(&g_powerLevel);
    const uint16_t liveDuty = snapU16(&g_liveDuty);
    const float liveEnvelope = g_liveEnvelope;
    const float liveOhm = g_liveOhm;
    const float liveRipple = g_liveRipple;
    const float liveRamp = g_liveRamp;
    const float ohmHz = snapF(&g_ohmHz);
    const uint32_t breathCycles = g_breathCycles;
    const uint32_t pulseCount = g_pulseCount;
    const uint32_t waveCore = g_waveCore;
    const bool ambient = g_envPresent && g_ambientTune;

    const int powerPct = (int)(powerLevel * 100UL / PWM_MAX_DUTY);
    const int dutyPct = (int)(liveDuty * 100UL / PWM_MAX_DUTY);
    char bootUp[16];
    char runUp[16];
    char dutyStr[8];
    char rampStr[8];
    char breathStr[8];
    char ohmHero[24];
    char pwrStr[8];
    formatUptime(bootUp, sizeof(bootUp), (nowMs - bootMs) / 1000UL);
    formatUptime(runUp, sizeof(runUp), currentRunMs(nowMs) / 1000UL);
    snprintf(dutyStr, sizeof(dutyStr), "%d%%", dutyPct);
    snprintf(rampStr, sizeof(rampStr), "%.0f%%", liveRamp * 100.0f);
    snprintf(breathStr, sizeof(breathStr), "%.0f%%", liveEnvelope * 100.0f);
    snprintf(pwrStr, sizeof(pwrStr), "%d%%", powerPct);
    if (mode == MODE_WAVE) {
        snprintf(ohmHero, sizeof(ohmHero), "%.2f Hz", ohmHz);
    } else {
        snprintf(ohmHero, sizeof(ohmHero), "%.2f Hz", PULSE_HZ);
    }

    if (fullRedraw) {
        M5.Lcd.fillScreen(COL_BG);
        M5.Lcd.fillRect(0, 0, SCREEN_W, 36, COL_PANEL);
        M5.Lcd.fillRect(0, 36, SCREEN_W, 2, COL_ACCENT);
        M5.Lcd.setTextSize(2);
        M5.Lcd.setTextColor(COL_ACCENT, COL_PANEL);
        M5.Lcd.setCursor(10, 10);
        M5.Lcd.print("SCHUMAN");
        M5.Lcd.setTextSize(1);
        M5.Lcd.setTextColor(COL_MUTED, COL_PANEL);
        M5.Lcd.setCursor(118, 16);
        M5.Lcd.print("S3");
        M5.Lcd.fillRect(0, 222, SCREEN_W, 18, COL_PANEL);
        M5.Lcd.setTextColor(COL_MUTED, COL_PANEL);
        M5.Lcd.setCursor(10, 227);
        M5.Lcd.print("Tap  ·  START/STOP  ·  MODE  ·  POWER  ·  BRIGHT");
    }

    // Battery / USB power readout (works with M5GO Bottom3; USB-only shows USB)
    int batPct = M5.Power.getBatteryLevel();
    bool charging = M5.Power.isCharging();
    M5.Lcd.fillRect(140, 10, 66, 16, COL_PANEL);
    M5.Lcd.setTextSize(1);
    if (charging || batPct > 0) {
        M5.Lcd.setTextColor(charging ? COL_OK_TXT : COL_TEXT, COL_PANEL);
        M5.Lcd.setCursor(140, 14);
        if (charging) {
            M5.Lcd.printf("CHG %d%%", batPct);
        } else {
            M5.Lcd.printf("BAT %d%%", batPct);
        }
    } else {
        M5.Lcd.setTextColor(COL_MUTED, COL_PANEL);
        M5.Lcd.setCursor(148, 14);
        M5.Lcd.print("USB");
    }

    uint16_t statusBg = !running ? COL_STOP : (motorOn ? COL_OK : COL_WARN);
    const char *statusTxt =
        !running ? "STOPPED"
                 : (mode == MODE_WAVE ? (ambient ? "AMBIENT" : "WAVE")
                                      : (motorOn ? "PULSE" : "GAP"));
    M5.Lcd.fillRoundRect(210, 8, 100, 20, 10, statusBg);
    M5.Lcd.setTextSize(1);
    M5.Lcd.setTextColor(COL_BG, statusBg);
    int statusX = 210 + (100 - (int)strlen(statusTxt) * 6) / 2;
    M5.Lcd.setCursor(statusX, 14);
    M5.Lcd.print(statusTxt);

    M5.Lcd.fillRoundRect(8, 44, 304, 48, 6, COL_PANEL);
    M5.Lcd.setTextColor(COL_MUTED, COL_PANEL);
    M5.Lcd.setCursor(16, 50);
    if (mode == MODE_SQUARE) {
        M5.Lcd.printf("SQUARE  ·  Core %lu  ·  Port B",
                      (unsigned long)waveCore);
    } else {
        M5.Lcd.printf("WAVE  ·  Core %lu  ·  Port B%s",
                      (unsigned long)waveCore, ambient ? "  ·  ENV" : "");
    }
    M5.Lcd.setTextSize(2);
    M5.Lcd.setTextColor(COL_TEXT, COL_PANEL);
    M5.Lcd.setCursor(16, 64);
    M5.Lcd.print(ohmHero);
    M5.Lcd.setTextSize(1);
    M5.Lcd.setTextColor(COL_ACCENT, COL_PANEL);
    M5.Lcd.setCursor(16 + (int)strlen(ohmHero) * 12 + 8, 72);
    M5.Lcd.print(mode == MODE_WAVE ? "Ohm" : "pulse");

    int chipX = 200;
    drawChip(chipX, 68, "SOFT", g_softRipple && mode == MODE_WAVE);
    chipX += 36;
    drawChip(chipX, 68, "AF", g_antiFatigue && mode == MODE_WAVE);
    chipX += 26;
    drawChip(chipX, 68, "RAMP", g_softStartEn);

    M5.Lcd.fillRoundRect(8, 100, 186, 78, 6, COL_PANEL);
    M5.Lcd.setTextColor(COL_MUTED, COL_PANEL);
    M5.Lcd.setCursor(16, 106);
    M5.Lcd.print("DRIVE");
    drawMetricRow(16, 120, 170, "DUTY", liveDuty / (float)PWM_MAX_DUTY,
                  COL_BAR_DUTY, dutyStr);
    drawMetricRow(16, 146, 170, "BREATH", liveEnvelope, COL_BAR_ENV, breathStr);
    M5.Lcd.setTextColor(COL_MUTED, COL_PANEL);
    M5.Lcd.setCursor(16, 166);
    M5.Lcd.print("Ohm");
    drawBar(40, 166, 60, 6, (liveOhm * 0.5f) + 0.5f, COL_ACCENT);
    M5.Lcd.setCursor(108, 166);
    M5.Lcd.print("Rip");
    drawBar(130, 166, 56, 6, (liveRipple * 0.5f) + 0.5f, COL_OK_TXT);

    M5.Lcd.fillRoundRect(202, 100, 110, 78, 6, COL_PANEL);
    M5.Lcd.setTextColor(COL_MUTED, COL_PANEL);
    M5.Lcd.setCursor(210, 106);
    M5.Lcd.print("SESSION");
    drawMetricRow(210, 120, 94, "POWER", powerPct / 100.0f, COL_ACCENT, pwrStr);
    drawMetricRow(210, 146, 94, "RAMP", liveRamp, COL_BAR_RAMP, rampStr);
    M5.Lcd.setTextColor(COL_TEXT, COL_PANEL);
    M5.Lcd.setCursor(210, 166);
    if (mode == MODE_SQUARE) {
        M5.Lcd.printf("P %lu", (unsigned long)pulseCount);
    } else {
        M5.Lcd.printf("B %lu", (unsigned long)breathCycles);
    }

    M5.Lcd.fillRoundRect(8, 186, 304, 32, 6, COL_PANEL2);
    M5.Lcd.setTextColor(COL_MUTED, COL_PANEL2);
    M5.Lcd.setCursor(16, 192);
    M5.Lcd.printf("Boot %s", bootUp);
    M5.Lcd.setCursor(120, 192);
    M5.Lcd.printf("Run %s", runUp);
    M5.Lcd.setTextColor(COL_TEXT, COL_PANEL2);
    M5.Lcd.setCursor(230, 192);
    M5.Lcd.printf("%d%%", powerPct);

    M5.Lcd.setTextColor(COL_MUTED, COL_PANEL2);
    M5.Lcd.setCursor(16, 206);
    if (g_envPresent) {
        M5.Lcd.printf("%.0f hPa  %.1fC  %.0f%%RH", g_pressureHpa, g_tempC,
                      g_humidity);
        M5.Lcd.setTextColor(ambient ? COL_OK_TXT : COL_MUTED, COL_PANEL2);
        M5.Lcd.setCursor(200, 206);
        M5.Lcd.print(ambient ? "ambient on" : "ambient off");
    } else {
        M5.Lcd.print("ENV III optional on Port A");
        M5.Lcd.setCursor(200, 206);
        M5.Lcd.setTextColor(COL_MUTED, COL_PANEL2);
        M5.Lcd.print(g_softRipple ? "soft-sq" : "sine");
    }
}

void markRunning(bool on) {
    uint32_t now = millis();
    if (on && !g_running) {
        runSessionStartMs = now;
        g_running = true;
        g_restartWave = true;
        beginSoftStart();
    } else if (!on && g_running) {
        runAccumMs += now - runSessionStartMs;
        g_running = false;
        setMotorDuty(0);
        g_liveOhm = 0.0f;
        g_liveRipple = 0.0f;
        g_liveEnvelope = 0.0f;
        g_liveRamp = 0.0f;
    }
}

void pollEnvIII() {
    if (!g_envPresent) return;

    bool gotP = g_qmp6988.update();
    bool gotT = g_sht30.update();
    g_envPressureOk = gotP;
    g_envTempOk = gotT;

    if (gotP) {
        g_pressureHpa = g_qmp6988.pressure / 100.0f;
        g_altitudeM = g_qmp6988.altitude;
    }
    if (gotT) {
        g_tempC = g_sht30.cTemp;
        g_humidity = g_sht30.humidity;
    }

    if (g_ambientTune && gotP) {
        g_ohmHz = computeAmbientOhm(g_qmp6988.pressure, g_tempC, gotT);
    } else if (!g_ambientTune) {
        g_ohmHz = OHM_HZ_BASE;
    }
}

void WaveformTask(void *pvParameters) {
    (void)pvParameters;
    g_waveCore = xPortGetCoreID();
    TickType_t xLastWakeTime = xTaskGetTickCount();
    uint32_t waveStartUs = micros();
    uint32_t lastSquareToggleUs = micros();
    bool squareOn = false;

    for (;;) {
        if (g_restartWave) {
            g_restartWave = false;
            waveStartUs = micros();
            lastSquareToggleUs = waveStartUs;
            squareOn = false;
        }

        if (!g_running) {
            setMotorDuty(0);
            g_liveOhm = 0.0f;
            g_liveRipple = 0.0f;
            g_liveEnvelope = 0.0f;
            vTaskDelayUntil(&xLastWakeTime, WAVE_PERIOD_TICKS);
            continue;
        }

        const PulseMode mode = g_mode;
        const uint16_t powerLevel = snapU16(&g_powerLevel);
        const float ohmHz = snapF(&g_ohmHz);
        const uint32_t nowUs = micros();

        if (mode == MODE_SQUARE) {
            if (nowUs - lastSquareToggleUs >= SQUARE_HALF_PERIOD_US) {
                lastSquareToggleUs = nowUs;
                squareOn = !squareOn;
                if (squareOn) g_pulseCount++;
            }
            float ramp = softStartScale(millis());
            g_liveRamp = ramp;
            uint16_t duty = squareOn ? (uint16_t)(powerLevel * ramp) : 0;
            setMotorDuty(duty);
            g_liveOhm = 0.0f;
            g_liveRipple = squareOn ? 1.0f : -1.0f;
            g_liveEnvelope = 1.0f;
        } else {
            float t = (nowUs - waveStartUs) / 1000000.0f;
            float ohm = sinf(2.0f * PI * ohmHz * t);
            float ripple = g_softRipple
                               ? softSquare(PULSE_HZ, t, RIPPLE_SOFTNESS)
                               : sinf(2.0f * PI * PULSE_HZ * t);
            float envelope = sinf(2.0f * PI * WAVE_ENVELOPE_HZ * t);
            float composite = (ohm + ripple) * 0.5f;
            float normPower = composite * 0.5f + 0.5f;
            float normEnvelope = envelope * 0.5f + 0.5f;
            float fatigue = 1.0f;
            if (g_antiFatigue) {
                fatigue = 1.0f - ANTI_FATIGUE_DEPTH +
                          ANTI_FATIGUE_DEPTH *
                              sinf(2.0f * PI * ANTI_FATIGUE_HZ * t);
            }
            float ramp = softStartScale(millis());
            g_liveRamp = ramp;
            float dutyF = normPower * normEnvelope * fatigue * ramp *
                          WAVE_MAX_FRACTION *
                          (powerLevel / (float)PWM_MAX_DUTY) * PWM_MAX_DUTY;
            setMotorDuty((uint16_t)dutyF);
            g_liveOhm = ohm;
            g_liveRipple = ripple;
            g_liveEnvelope = normEnvelope;
            uint32_t cyclesNow = (uint32_t)(t * WAVE_ENVELOPE_HZ);
            if (cyclesNow > g_breathCycles) g_breathCycles = cyclesNow;
        }

        vTaskDelayUntil(&xLastWakeTime, WAVE_PERIOD_TICKS);
    }
}

bool initEnvIII() {
    // Port A I2C — do not hang if the unit is absent.
    bool pressure = g_qmp6988.begin(&Wire, QMP6988_SLAVE_ADDRESS_L, PORTA_SDA,
                                    PORTA_SCL, 400000U);
    bool temp = g_sht30.begin(&Wire, SHT3X_I2C_ADDR, PORTA_SDA, PORTA_SCL,
                              400000U);
    if (pressure || temp) {
        g_envPresent = true;
        g_envPressureOk = pressure;
        g_envTempOk = temp;
        return true;
    }
    g_envPresent = false;
    g_ohmHz = OHM_HZ_BASE;
    return false;
}

void setup() {
    auto cfg = M5.config();
    cfg.serial_baudrate = 115200;
    M5.begin(cfg);

    pinMode(MOTOR_PIN2, OUTPUT);
    digitalWrite(MOTOR_PIN2, LOW);
    ledcSetup(PWM_CHANNEL, PWM_CARRIER_HZ, PWM_RES_BITS);
    ledcAttachPin(MOTOR_PIN, PWM_CHANNEL);
    ledcWrite(PWM_CHANNEL, 0);

    Serial.begin(115200);
    delay(50);

    M5.Display.setBrightness(g_brightness);
    lastActivityMs = millis();

    bool envOk = initEnvIII();
    if (envOk) {
        pollEnvIII();
        Serial.println(
            "{\"status\":\"BOOT\",\"env_iii\":true,\"port_a\":true,"
            "\"ambient_default\":true}");
    } else {
        Serial.println(
            "{\"status\":\"BOOT\",\"env_iii\":false,\"ohm_hz\":136.1,"
            "\"note\":\"ENV III optional on Port A\"}");
    }

    bootMs = millis();
    runSessionStartMs = bootMs;
    g_running = true;
    g_mode = MODE_WAVE;
    g_restartWave = true;
    beginSoftStart();
    lastEnvMs = millis();

    drawDashboard(true);
    lastTelemetry = millis();
    lastUiMs = millis();

    xTaskCreatePinnedToCore(WaveformTask, "WaveTask", 4096, nullptr, 2,
                            &g_waveTask, 1);

    Serial.printf(
        "{\"status\":\"READY\",\"mode\":\"WAVE\",\"ohm_hz\":%.2f,"
        "\"ripple\":\"%s\",\"soft_start\":%s,\"anti_fatigue\":%s,"
        "\"ripple_hz\":7.83,\"envelope_hz\":0.1,\"pwm_hz\":20000,"
        "\"pwm_bits\":10,\"env_iii\":%s,\"standalone\":true,"
        "\"experiment\":\"utahhealer-local\"}\n",
        snapF(&g_ohmHz), g_softRipple ? "soft_square" : "sine",
        g_softStartEn ? "true" : "false", g_antiFatigue ? "true" : "false",
        g_envPresent ? "true" : "false");
}

void loop() {
    M5.update();

    if (Serial.available() > 0) {
        String cmd = Serial.readStringUntil('\n');
        cmd.trim();
        cmd.toUpperCase();
        if (cmd == "STOP") {
            markRunning(false);
            drawDashboard(true);
        } else if (cmd == "START") {
            markRunning(true);
            drawDashboard(true);
        } else if (cmd == "MODE SQUARE") {
            g_mode = MODE_SQUARE;
            g_restartWave = true;
            drawDashboard(true);
        } else if (cmd == "MODE WAVE") {
            g_mode = MODE_WAVE;
            g_restartWave = true;
            drawDashboard(true);
        } else if (cmd == "AMBIENT ON") {
            g_ambientTune = true;
            if (!g_envPresent) {
                Serial.println(
                    "{\"warn\":\"ENV III not connected\",\"ambient\":false}");
            }
            drawDashboard(true);
        } else if (cmd == "AMBIENT OFF") {
            g_ambientTune = false;
            g_ohmHz = OHM_HZ_BASE;
            drawDashboard(true);
        } else if (cmd == "RIPPLE SOFT") {
            g_softRipple = true;
            drawDashboard(true);
        } else if (cmd == "RIPPLE SINE") {
            // Rollback to pre-experiment pure-sine ripple
            g_softRipple = false;
            drawDashboard(true);
        } else if (cmd == "ANTIFATIGUE ON") {
            g_antiFatigue = true;
            drawDashboard(true);
        } else if (cmd == "ANTIFATIGUE OFF") {
            g_antiFatigue = false;
            drawDashboard(true);
        } else if (cmd == "SOFTSTART ON") {
            g_softStartEn = true;
            beginSoftStart();
            drawDashboard(true);
        } else if (cmd == "SOFTSTART OFF") {
            g_softStartEn = false;
            g_liveRamp = 1.0f;
            drawDashboard(true);
        } else if (cmd.startsWith("BRIGHT ")) {
            int pct = cmd.substring(7).toInt();
            pct = constrain(pct, 5, 100);
            g_brightness = (uint8_t)pct;
            g_screenDim = false;
            M5.Display.setBrightness(g_brightness);
            lastActivityMs = millis();
            drawDashboard(true);
        } else if (cmd == "TEST") {
            // Full-power square so you can feel the motor clearly
            g_mode = MODE_SQUARE;
            g_powerLevel = PWM_MAX_DUTY;
            if (!g_running) {
                markRunning(true);
            } else {
                g_restartWave = true;
            }
            g_rampStartMs = millis() - SOFT_START_MS;  // skip soft-start
            g_liveRamp = 1.0f;
            wakeScreen();
            drawDashboard(true);
            Serial.println(
                "{\"status\":\"TEST\",\"hint\":\"feel motor; MODE WAVE to return\"}");
        } else if (cmd.startsWith("POWER ")) {
            int pct = cmd.substring(6).toInt();
            pct = constrain(pct, 0, 100);
            g_powerLevel = (uint16_t)(pct * PWM_MAX_DUTY / 100);
            wakeScreen();
            drawDashboard(true);
        }
    }

    if (M5.Touch.getCount()) {
        auto t = M5.Touch.getDetail(0);
        if (t.wasPressed()) {
            bool wasDim = g_screenDim;
            wakeScreen();
            // First tap only wakes a dimmed screen (no accidental stop)
            if (!wasDim) {
                markRunning(!g_running);
                drawDashboard(true);
            } else {
                drawDashboard(true);
            }
        }
    }

    uint32_t nowMs = millis();
    maybeDimScreen(nowMs);
    if (g_envPresent && (nowMs - lastEnvMs >= ENV_POLL_MS)) {
        lastEnvMs = nowMs;
        pollEnvIII();
    }

    if (nowMs - lastUiMs >= 125) {
        lastUiMs = nowMs;
        drawDashboard(false);
    }

    if (nowMs - lastTelemetry >= 1000) {
        lastTelemetry = nowMs;
        if (Serial) {
            char bootUp[16];
            char runUp[16];
            formatUptime(bootUp, sizeof(bootUp), (nowMs - bootMs) / 1000UL);
            formatUptime(runUp, sizeof(runUp), currentRunMs(nowMs) / 1000UL);
            const int powerPct =
                (int)(snapU16(&g_powerLevel) * 100UL / PWM_MAX_DUTY);
            const int dutyPct =
                (int)(snapU16(&g_liveDuty) * 100UL / PWM_MAX_DUTY);
            const float ohmHz = snapF(&g_ohmHz);
            const int batPct = M5.Power.getBatteryLevel();
            const bool charging = M5.Power.isCharging();

            if (g_mode == MODE_SQUARE) {
                Serial.printf(
                    "{\"status\":\"%s\",\"mode\":\"SQUARE\",\"freq_hz\":7.83,"
                    "\"power_pct\":%d,\"duty_pct\":%d,\"ramp_pct\":%.0f,"
                    "\"pulses\":%lu,\"wave_core\":%lu,\"env_iii\":%s,"
                    "\"battery_pct\":%d,\"charging\":%s,"
                    "\"boot_uptime\":\"%s\",\"run_uptime\":\"%s\","
                    "\"uptime_s\":%lu,\"standalone\":true}\n",
                    g_running ? "PULSING" : "STOPPED", powerPct, dutyPct,
                    g_liveRamp * 100.0f, (unsigned long)g_pulseCount,
                    (unsigned long)g_waveCore, g_envPresent ? "true" : "false",
                    batPct, charging ? "true" : "false", bootUp, runUp,
                    (unsigned long)((nowMs - bootMs) / 1000UL));
            } else if (g_envPresent) {
                Serial.printf(
                    "{\"status\":\"%s\",\"mode\":\"WAVE\",\"ohm_hz\":%.2f,"
                    "\"ripple\":\"%s\",\"soft_start\":%s,\"anti_fatigue\":%s,"
                    "\"ramp_pct\":%.0f,\"ripple_hz\":7.83,\"envelope_hz\":0.1,"
                    "\"power_pct\":%d,\"duty_pct\":%d,\"envelope_pct\":%.0f,"
                    "\"breath_cycles\":%lu,\"wave_core\":%lu,"
                    "\"env_iii\":true,\"ambient\":%s,\"pressure_hPa\":%.2f,"
                    "\"temp_c\":%.2f,\"humidity_pct\":%.1f,"
                    "\"altitude_m\":%.1f,\"battery_pct\":%d,\"charging\":%s,"
                    "\"boot_uptime\":\"%s\",\"run_uptime\":\"%s\","
                    "\"uptime_s\":%lu,\"standalone\":true,"
                    "\"experiment\":\"utahhealer-local\"}\n",
                    g_running ? "PULSING" : "STOPPED", ohmHz,
                    g_softRipple ? "soft_square" : "sine",
                    g_softStartEn ? "true" : "false",
                    g_antiFatigue ? "true" : "false", g_liveRamp * 100.0f,
                    powerPct, dutyPct, g_liveEnvelope * 100.0f,
                    (unsigned long)g_breathCycles, (unsigned long)g_waveCore,
                    g_ambientTune ? "true" : "false", g_pressureHpa, g_tempC,
                    g_humidity, g_altitudeM, batPct,
                    charging ? "true" : "false", bootUp, runUp,
                    (unsigned long)((nowMs - bootMs) / 1000UL));
            } else {
                Serial.printf(
                    "{\"status\":\"%s\",\"mode\":\"WAVE\",\"ohm_hz\":%.2f,"
                    "\"ripple\":\"%s\",\"soft_start\":%s,\"anti_fatigue\":%s,"
                    "\"ramp_pct\":%.0f,\"ripple_hz\":7.83,\"envelope_hz\":0.1,"
                    "\"power_pct\":%d,\"duty_pct\":%d,\"envelope_pct\":%.0f,"
                    "\"breath_cycles\":%lu,\"wave_core\":%lu,"
                    "\"env_iii\":false,\"ambient\":false,"
                    "\"battery_pct\":%d,\"charging\":%s,"
                    "\"boot_uptime\":\"%s\",\"run_uptime\":\"%s\","
                    "\"uptime_s\":%lu,\"standalone\":true,"
                    "\"experiment\":\"utahhealer-local\"}\n",
                    g_running ? "PULSING" : "STOPPED", ohmHz,
                    g_softRipple ? "soft_square" : "sine",
                    g_softStartEn ? "true" : "false",
                    g_antiFatigue ? "true" : "false", g_liveRamp * 100.0f,
                    powerPct, dutyPct, g_liveEnvelope * 100.0f,
                    (unsigned long)g_breathCycles, (unsigned long)g_waveCore,
                    batPct, charging ? "true" : "false", bootUp, runUp,
                    (unsigned long)((nowMs - bootMs) / 1000UL));
            }
        }
    }
}
