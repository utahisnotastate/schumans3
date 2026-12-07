// ---------------------------------------------------------------------------
// SCHUMANS3 WATCH — a wearable instrument built on the M5Stack CoreS3.
//
// Designed for the bare core with the DIN / M5GO base REMOVED, which is what
// you actually wear. That constraint drives the whole design:
//
//   * Port A (G1/G2) is on the core itself and survives. It is an I2C *bus*,
//     so one Grove hub restores ENV III and anything else I2C at once — you
//     never needed three sockets, you needed one bus.
//   * Port B / C are gone, so there is no haptic motor to feel. The wave
//     engine still runs and can render its breathing envelope through the
//     built-in speaker instead (SYSTEM > Speaker haptic).
//   * Battery drops to the internal ~500 mAh. Endurance is therefore a
//     first-class feature, not an afterthought: wrist-raise wake, ambient
//     backlight, palm-cover sleep, and radios that only exist while used.
//
// Nine faces, swipe left/right. Tap and hold do face-specific things, and the
// footer always tells you what they are.
//
// Cores: the 1 ms wave synthesis owns core 1; UI, sensors, mesh and serial
// run on core 0.
// ---------------------------------------------------------------------------

#include <Arduino.h>
#include <M5Unified.h>
#include <WiFi.h>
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
#include "ui_faces.h"
#include "ui_theme.h"
#include "watch_state.h"

// ===== global state definitions ============================================
portMUX_TYPE g_mux = portMUX_INITIALIZER_UNLOCKED;
volatile bool g_running = true;
volatile PulseMode g_mode = MODE_WAVE;
volatile uint16_t g_powerLevel = PWM_MAX_DUTY;
volatile bool g_restartWave = true;
volatile float g_ohmHz = OHM_HZ_BASE;
volatile bool g_ambientTune = true;
volatile bool g_softRipple = true;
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
volatile uint32_t g_sessionLimitMs = 0;
uint32_t g_sessionDeadlineMs = 0;

PowerState g_pwr;
TimeState g_time;
EnvState g_env;
MotionState g_motion;
OmniState g_omni;
MeshState g_mesh;
LedgerState g_ledger;
UiState g_ui;

// ===== helpers ==============================================================
void watchToast(const char *msg) {
    snprintf(g_ui.toast, sizeof(g_ui.toast), "%s", msg);
    g_ui.toastUntilMs = millis() + 1800;
}

uint32_t currentRunMs(uint32_t nowMs) {
    if (!g_running) return g_ui.runAccumMs;
    return g_ui.runAccumMs + (nowMs - g_ui.runSessionStartMs);
}

// ===== screen policy ========================================================
static void screenWake() {
    g_ui.lastActivityMs = millis();
    if (!g_ui.screenOn) {
        g_ui.screenOn = true;
        M5.Display.setBrightness(g_ui.brightness);
    }
}

static void screenSleep() {
    if (!g_ui.screenOn) return;
    g_ui.screenOn = false;
    M5.Display.setBrightness(0);
}

void actionSleepNow() {
    screenSleep();
}

// ===== actions ==============================================================
void actionSyncTime() {
    char ssid[40] = {0};
    char pass[68] = {0};
    if (!settingsGetWifi(ssid, sizeof(ssid), pass, sizeof(pass))) {
        watchToast("no wifi saved");
        Serial.println("{\"warn\":\"no wifi credentials; send: WIFI <ssid> <pass>\"}");
        return;
    }
    bool meshWasUp = g_mesh.ready;
    if (meshWasUp) meshEnd();

    watchToast("connecting...");
    facesDraw(millis());

    WiFi.mode(WIFI_STA);
    WiFi.begin(ssid, pass);
    g_ui.wifiOn = true;
    uint32_t start = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - start < 12000) {
        delay(200);
    }
    if (WiFi.status() != WL_CONNECTED) {
        WiFi.mode(WIFI_OFF);
        g_ui.wifiOn = false;
        watchToast("wifi failed");
        if (meshWasUp) meshBegin();
        return;
    }

    watchToast("syncing NTP...");
    facesDraw(millis());
    bool ok = timeSyncNtpBlocking(8000);

    WiFi.disconnect(true, true);
    WiFi.mode(WIFI_OFF);
    g_ui.wifiOn = false;
    if (meshWasUp) meshBegin();

    watchToast(ok ? "clock synced" : "NTP timeout");
    if (ok) ledgerAppend("NTPSYNC", "clock set from pool.ntp.org");
}

// ===== gesture handling =====================================================
static bool g_touchDown = false;
static int g_touchStartX = 0, g_touchStartY = 0;
static int g_touchLastX = 0, g_touchLastY = 0;
static uint32_t g_touchStartMs = 0;
static bool g_touchMoved = false;
static bool g_holdFired = false;
static const int SWIPE_MIN_PX = 55;
static const int MOVE_SLOP_PX = 14;
static const uint32_t HOLD_MS = 700;

static void nextFace(int8_t dir) {
    int n = (int)g_ui.face + dir;
    if (n < 0) n = FACE_COUNT - 1;
    if (n >= FACE_COUNT) n = 0;
    facesGoto((WatchFace)n, dir);
}

static void handleTouch(uint32_t nowMs) {
    if (M5.Touch.getCount() == 0) {
        if (g_touchDown) {
            // Released without the library reporting it (finger left panel).
            g_touchDown = false;
        }
        return;
    }
    auto t = M5.Touch.getDetail(0);

    if (t.wasPressed()) {
        g_touchDown = true;
        g_touchStartX = t.x;
        g_touchStartY = t.y;
        g_touchLastX = t.x;
        g_touchLastY = t.y;
        g_touchStartMs = nowMs;
        g_touchMoved = false;
        g_holdFired = false;
        // A touch on a sleeping screen only wakes it.
        if (!g_ui.screenOn) {
            screenWake();
            g_holdFired = true;   // suppress the action for this gesture
        }
        return;
    }

    if (t.isPressed()) {
        g_touchLastX = t.x;
        g_touchLastY = t.y;
        int dx = t.x - g_touchStartX;
        int dy = t.y - g_touchStartY;
        if (abs(dx) > MOVE_SLOP_PX || abs(dy) > MOVE_SLOP_PX) g_touchMoved = true;
        if (!g_touchMoved && !g_holdFired &&
            (nowMs - g_touchStartMs) > HOLD_MS) {
            g_holdFired = true;
            screenWake();
            facesHold(g_touchStartX, g_touchStartY);
        }
        return;
    }

    if (t.wasReleased()) {
        g_touchDown = false;
        int dx = g_touchLastX - g_touchStartX;
        int dy = g_touchLastY - g_touchStartY;
        screenWake();

        if (abs(dx) >= SWIPE_MIN_PX && abs(dx) > abs(dy)) {
            nextFace(dx < 0 ? +1 : -1);        // swipe left -> next face
            return;
        }
        if (dy <= -SWIPE_MIN_PX && abs(dy) > abs(dx)) {
            screenSleep();                      // swipe up -> sleep now
            return;
        }
        if (!g_holdFired && !g_touchMoved) {
            facesTap(g_touchStartX, g_touchStartY);
        }
    }
}

// ===== serial console =======================================================
static void printStatus(uint32_t nowMs) {
    char bootUp[16], runUp[16];
    uint32_t bootS = (nowMs - g_ui.bootMs) / 1000UL;
    uint32_t runS = currentRunMs(nowMs) / 1000UL;
    snprintf(bootUp, sizeof(bootUp), "%02lu:%02lu:%02lu",
             (unsigned long)(bootS / 3600), (unsigned long)((bootS % 3600) / 60),
             (unsigned long)(bootS % 60));
    snprintf(runUp, sizeof(runUp), "%02lu:%02lu:%02lu",
             (unsigned long)(runS / 3600), (unsigned long)((runS % 3600) / 60),
             (unsigned long)(runS % 60));
    WallClock wc = timeNow();

    Serial.printf(
        "{\"status\":\"%s\",\"face\":\"%s\",\"mode\":\"%s\",\"ohm_hz\":%.2f,"
        "\"power_pct\":%d,\"duty_pct\":%d,\"ramp_pct\":%.0f,"
        "\"envelope_pct\":%.0f,\"breath_cycles\":%lu,\"pulses\":%lu,"
        "\"wave_core\":%lu,\"ripple\":\"%s\",\"soft_start\":%s,"
        "\"anti_fatigue\":%s,\"speaker_haptic\":%s,"
        "\"battery_pct\":%d,\"battery_mv\":%ld,\"battery_ma\":%ld,"
        "\"charging\":%s,\"draw_ma\":%.0f,\"est_min_left\":%.0f,"
        "\"clock\":\"%02d:%02d:%02d\",\"clock_valid\":%s,\"ntp\":%s,"
        "\"tz_min\":%ld,\"steps\":%lu,\"heading\":%.0f,\"activity\":%.2f,"
        "\"env_iii\":%s,\"ambient\":%s,\"temp_c\":%.2f,\"humidity_pct\":%.1f,"
        "\"pressure_hPa\":%.2f,\"altitude_m\":%.1f,"
        "\"lux\":%u,\"prox\":%u,"
        "\"omni\":%s,\"peak_hz\":%.0f,\"rms_db\":%.1f,"
        "\"mesh\":%s,\"peers\":%d,\"mesh_tx\":%lu,\"mesh_rx\":%lu,"
        "\"ledger_seq\":%lu,\"sd\":%s,"
        "\"screen_on\":%s,\"bright\":%d,\"heap\":%u,"
        "\"boot_uptime\":\"%s\",\"run_uptime\":\"%s\",\"standalone\":true}\n",
        g_running ? "PULSING" : "STOPPED", kFaceNames[g_ui.face],
        pulseModeName(g_mode), snapF(&g_ohmHz),
        (int)(snapU16(&g_powerLevel) * 100UL / PWM_MAX_DUTY),
        (int)(snapU16(&g_liveDuty) * 100UL / PWM_MAX_DUTY),
        g_liveRamp * 100.0f, g_liveEnvelope * 100.0f,
        (unsigned long)g_breathCycles, (unsigned long)g_pulseCount,
        (unsigned long)g_waveCore, g_softRipple ? "soft_square" : "sine",
        g_softStartEn ? "true" : "false", g_antiFatigue ? "true" : "false",
        g_ui.speakerHaptic ? "true" : "false",
        g_pwr.batPct, (long)g_pwr.batMv, (long)g_pwr.batMa,
        g_pwr.charging ? "true" : "false", g_pwr.avgDrawMa,
        g_pwr.estMinutesLeft,
        wc.hour24, wc.minute, wc.second, wc.valid ? "true" : "false",
        g_time.ntpSynced ? "true" : "false", (long)g_time.tzOffsetMin,
        (unsigned long)g_motion.steps, g_motion.headingDeg, g_motion.activity,
        g_env.present ? "true" : "false", g_ambientTune ? "true" : "false",
        g_env.tempC, g_env.humidity, g_env.pressureHpa, g_env.altitudeM,
        g_env.alsLux, g_env.proximity,
        omniActive() ? "true" : "false", g_omni.peakHz, g_omni.rmsDb,
        g_mesh.ready ? "true" : "false", meshLivePeerCount(nowMs),
        (unsigned long)g_mesh.sent, (unsigned long)g_mesh.recv,
        (unsigned long)g_ledger.seq, g_ledger.sdOk ? "true" : "false",
        g_ui.screenOn ? "true" : "false", g_ui.brightness,
        (unsigned)ESP.getFreeHeap(), bootUp, runUp);
}

static void handleSerial() {
    if (Serial.available() <= 0) return;
    String raw = Serial.readStringUntil('\n');
    raw.trim();
    String cmd = raw;
    cmd.toUpperCase();
    if (cmd.length() == 0) return;

    // --- wave engine (unchanged from the original firmware) ---------------
    if (cmd == "STOP") {
        waveMarkRunning(false);
    } else if (cmd == "START") {
        waveMarkRunning(true);
    } else if (cmd == "MODE SQUARE" || cmd == "PROTOCOL SQUARE") {
        waveApplyProtocol(MODE_SQUARE);
    } else if (cmd == "MODE WAVE" || cmd == "PROTOCOL WAVE") {
        waveApplyProtocol(MODE_WAVE);
    } else if (cmd == "MODE FOCUS" || cmd == "PROTOCOL FOCUS") {
        waveApplyProtocol(MODE_FOCUS);
        waveMarkRunning(true);
        Serial.println("{\"protocol\":\"FOCUS\",\"session_min\":25,"
                       "\"note\":\"14.3Hz+noise AM focus block\"}");
    } else if (cmd == "MODE BREATH" || cmd == "PROTOCOL BREATH") {
        waveApplyProtocol(MODE_BREATH);
        waveMarkRunning(true);
        Serial.println("{\"protocol\":\"BREATH\",\"session_min\":12,"
                       "\"note\":\"0.1Hz urge-reset breathing cue\"}");
    } else if (cmd == "MODE WINDDOWN" || cmd == "PROTOCOL WINDDOWN") {
        waveApplyProtocol(MODE_WINDDOWN);
        waveMarkRunning(true);
        Serial.println("{\"protocol\":\"WINDDOWN\",\"session_min\":20,"
                       "\"note\":\"soft 7.83 wind-down\"}");
    } else if (cmd.startsWith("SESSION ")) {
        String arg = cmd.substring(8);
        arg.trim();
        if (arg == "OFF" || arg == "0") {
            waveSetSessionMinutes(0);
            Serial.println("{\"session\":\"off\"}");
        } else {
            int mins = constrain(arg.toInt(), 1, 180);
            waveSetSessionMinutes((uint32_t)mins);
            Serial.printf("{\"session_min\":%d}\n", mins);
        }
    } else if (cmd == "AMBIENT ON") {
        g_ambientTune = true;
        if (!g_env.present) {
            Serial.println("{\"warn\":\"ENV III not connected\",\"ambient\":false}");
        }
    } else if (cmd == "AMBIENT OFF") {
        g_ambientTune = false;
        g_ohmHz = OHM_HZ_BASE;
    } else if (cmd == "RIPPLE SOFT") {
        g_softRipple = true;
    } else if (cmd == "RIPPLE SINE") {
        g_softRipple = false;
    } else if (cmd == "ANTIFATIGUE ON") {
        g_antiFatigue = true;
    } else if (cmd == "ANTIFATIGUE OFF") {
        g_antiFatigue = false;
    } else if (cmd == "SOFTSTART ON") {
        g_softStartEn = true;
        waveBeginSoftStart();
    } else if (cmd == "SOFTSTART OFF") {
        g_softStartEn = false;
        g_liveRamp = 1.0f;
    } else if (cmd == "TEST") {
        g_mode = MODE_SQUARE;
        g_powerLevel = PWM_MAX_DUTY;
        if (!g_running) waveMarkRunning(true); else g_restartWave = true;
        g_rampStartMs = millis() - SOFT_START_MS;
        g_liveRamp = 1.0f;
        screenWake();
        Serial.println("{\"status\":\"TEST\",\"hint\":\"MODE WAVE to return\"}");
    } else if (cmd.startsWith("POWER ")) {
        int pct = constrain(cmd.substring(6).toInt(), 0, 100);
        g_powerLevel = (uint16_t)(pct * PWM_MAX_DUTY / 100);
        screenWake();
    } else if (cmd.startsWith("BRIGHT ")) {
        int pct = constrain(cmd.substring(7).toInt(), BRIGHT_FLOOR, BRIGHT_CEIL);
        g_ui.brightness = (uint8_t)pct;
        g_ui.autoBright = false;
        screenWake();

    // --- watch commands ---------------------------------------------------
    } else if (cmd.startsWith("FACE ")) {
        int f = cmd.substring(5).toInt();
        if (f >= 0 && f < FACE_COUNT) {
            facesGoto((WatchFace)f, 1);
            screenWake();
        }
    } else if (cmd.startsWith("WIFI ")) {
        int sp = raw.indexOf(' ', 5);
        if (sp > 0) {
            String ssid = raw.substring(5, sp);
            String pass = raw.substring(sp + 1);
            settingsSaveWifi(ssid.c_str(), pass.c_str());
            Serial.printf("{\"wifi_saved\":\"%s\"}\n", ssid.c_str());
        } else {
            Serial.println("{\"err\":\"usage: WIFI <ssid> <password>\"}");
        }
    } else if (cmd == "SYNC") {
        actionSyncTime();
    } else if (cmd.startsWith("TZ ")) {
        // Accepts whole hours, e.g. TZ -7
        g_time.tzOffsetMin = constrain(cmd.substring(3).toInt(), -12, 14) * 60;
        settingsSaveSoon();
    } else if (cmd == "MESH ON") {
        Serial.printf("{\"mesh\":%s}\n", meshBegin() ? "true" : "false");
    } else if (cmd == "MESH OFF") {
        meshEnd();
    } else if (cmd.startsWith("INTENT ")) {
        String p = raw.substring(7);
        Serial.printf("{\"intent_sent\":%s}\n",
                      meshBroadcastIntent(p.c_str()) ? "true" : "false");
    } else if (cmd == "PROBE ON") {
        if (g_ui.speakerHaptic) waveSetSpeakerHaptic(false);
        Serial.printf("{\"omni\":%s}\n", omniBegin() ? "true" : "false");
    } else if (cmd == "PROBE OFF") {
        omniEnd();
    } else if (cmd == "SPK ON") {
        if (omniActive()) omniEnd();
        waveSetSpeakerHaptic(true);
    } else if (cmd == "SPK OFF") {
        waveSetSpeakerHaptic(false);
    } else if (cmd.startsWith("MARK ")) {
        ledgerAppend("MARK", raw.substring(5).c_str());
    } else if (cmd == "SLEEP") {
        screenSleep();
    } else if (cmd == "WAKE") {
        screenWake();
    } else if (cmd == "STEPS RESET") {
        motionResetSteps();
    } else if (cmd == "SAVE") {
        settingsSave();
        Serial.println("{\"saved\":true}");
    } else if (cmd == "STATUS") {
        printStatus(millis());
        return;
    } else if (cmd == "HELP") {
        Serial.println(
            "{\"commands\":[\"START\",\"STOP\","
            "\"MODE|PROTOCOL WAVE|SQUARE|FOCUS|BREATH|WINDDOWN\","
            "\"SESSION n|OFF\",\"POWER n\",\"BRIGHT n\","
            "\"AMBIENT ON|OFF\",\"RIPPLE SOFT|SINE\","
            "\"ANTIFATIGUE ON|OFF\",\"SOFTSTART ON|OFF\",\"TEST\","
            "\"FACE 0-8\",\"WIFI <ssid> <pass>\",\"SYNC\",\"TZ -7\","
            "\"MESH ON|OFF\",\"INTENT <text>\",\"PROBE ON|OFF\","
            "\"SPK ON|OFF\",\"MARK <text>\",\"SLEEP\",\"WAKE\","
            "\"STEPS RESET\",\"SAVE\",\"STATUS\"]}");
        return;
    } else {
        return;
    }
    settingsSaveSoon();
    screenWake();
}

// ===== setup / loop =========================================================
static uint32_t lastTelemetryMs = 0;
static uint32_t lastUiMs = 0;
static uint32_t lastEnvMs = 0;
static uint32_t lastAlsMs = 0;
static uint32_t lastPowerMs = 0;
static uint32_t lastImuMs = 0;

void setup() {
    auto cfg = M5.config();
    cfg.serial_baudrate = 115200;
    cfg.output_power = true;     // Grove Port A 5 V for ENV III
    cfg.internal_imu = true;
    cfg.internal_rtc = true;
    cfg.internal_mic = true;
    cfg.internal_spk = true;
    M5.begin(cfg);

    Serial.begin(115200);
    delay(50);

    settingsBegin();
    M5.Display.setBrightness(g_ui.brightness);

    if (!uiBegin()) {
        M5.Display.fillScreen(TFT_RED);
        M5.Display.setCursor(10, 100);
        M5.Display.print("canvas alloc failed");
    }
    facesBegin();

    timeBegin();
    motionBegin();
    alsBegin();
    bool envOk = envBegin();
    powerBegin();
    waveBegin();
    ledgerBegin();

    if (g_mesh.enabled) {
        g_mesh.enabled = false;    // meshBegin sets it back on success
        meshBegin();
    }

    g_ui.bootMs = millis();
    g_ui.runSessionStartMs = g_ui.bootMs;
    g_ui.lastActivityMs = g_ui.bootMs;
    g_restartWave = true;
    waveBeginSoftStart();
    if (g_ui.speakerHaptic) waveSetSpeakerHaptic(true);

    facesDraw(millis());
    lastTelemetryMs = lastUiMs = lastEnvMs = lastAlsMs = lastPowerMs =
        lastImuMs = millis();

    Serial.printf(
        "{\"status\":\"READY\",\"build\":\"watch\",\"faces\":%d,"
        "\"env_iii\":%s,\"imu\":%s,\"rtc\":%s,\"als\":%s,\"sd\":%s,"
        "\"battery_mah\":%.0f,\"note\":\"send HELP for commands\"}\n",
        (int)FACE_COUNT, envOk ? "true" : "false",
        g_motion.imuOk ? "true" : "false", g_time.rtcOk ? "true" : "false",
        g_env.alsPresent ? "true" : "false", g_ledger.sdOk ? "true" : "false",
        BATTERY_MAH_BARE);
}

void loop() {
    M5.update();
    uint32_t nowMs = millis();

    handleTouch(nowMs);
    handleSerial();

    if (nowMs - lastImuMs >= IMU_POLL_MS) {
        lastImuMs = nowMs;
        motionPoll(nowMs);
        if (g_ui.wristWake && motionConsumeWristRaise()) screenWake();
    }

    if (nowMs - lastPowerMs >= POWER_POLL_MS) {
        lastPowerMs = nowMs;
        powerPoll(nowMs);
        facesSample(nowMs);
    }

    if (g_env.present && (nowMs - lastEnvMs >= ENV_POLL_MS)) {
        lastEnvMs = nowMs;
        envPoll(nowMs);
    }

    if (g_env.alsPresent && (nowMs - lastAlsMs >= 400)) {
        lastAlsMs = nowMs;
        alsPoll(nowMs);
        // Palm over the sensor is a deliberate "sleep now" gesture.
        if (g_env.covered && g_ui.screenOn) screenSleep();
        if (g_ui.screenOn && g_ui.autoBright) {
            uint8_t b = alsSuggestedBrightness(g_ui.brightness);
            if (b != g_ui.brightness) {
                g_ui.brightness = b;
                M5.Display.setBrightness(b);
            }
        }
    }

    meshTick(nowMs);
    waveTick(nowMs);
    settingsTick(nowMs);
    if (omniActive() && g_ui.screenOn && g_ui.face == FACE_OMNI) {
        omniPoll(nowMs);
    }

    // Screen timeout — the single biggest lever on all-day endurance.
    if (g_ui.screenOn && !g_pwr.charging &&
        (nowMs - g_ui.lastActivityMs) > g_ui.screenTimeoutMs) {
        screenSleep();
    }

    // Only spend SPI bandwidth when someone can actually see the screen.
    if (g_ui.screenOn) {
        uint32_t period = (g_ui.face == FACE_OMNI || g_ui.face == FACE_WAVE)
                              ? UI_PERIOD_ACTIVE_MS
                              : 250;
        if (nowMs - lastUiMs >= period) {
            lastUiMs = nowMs;
            facesDraw(nowMs);
        }
    }

    if (nowMs - lastTelemetryMs >= 1000) {
        lastTelemetryMs = nowMs;
        if (Serial) printStatus(nowMs);
    }

    // Yield: with the screen off there is nothing to redraw, so idle cheaply.
    delay(g_ui.screenOn ? 5 : 30);
}
