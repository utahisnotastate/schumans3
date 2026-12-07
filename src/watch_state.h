#pragma once
// ---------------------------------------------------------------------------
// Shared state. Written by service modules on core 0 (except the wave block,
// which is shared with the 1 ms synthesis task on core 1 and guarded by g_mux).
// ---------------------------------------------------------------------------

#include <Arduino.h>
#include "watch_config.h"

// ===== Wave engine (cross-core) ============================================
extern portMUX_TYPE g_mux;
extern volatile bool g_running;
extern volatile PulseMode g_mode;
extern volatile uint16_t g_powerLevel;
extern volatile bool g_restartWave;
extern volatile float g_ohmHz;
extern volatile bool g_ambientTune;
extern volatile bool g_softRipple;
extern volatile bool g_antiFatigue;
extern volatile bool g_softStartEn;
extern volatile uint32_t g_rampStartMs;
extern volatile float g_liveRamp;
extern volatile bool g_motorOn;
extern volatile uint16_t g_liveDuty;
extern volatile float g_liveEnvelope;
extern volatile float g_liveOhm;
extern volatile float g_liveRipple;
extern volatile uint32_t g_breathCycles;
extern volatile uint32_t g_pulseCount;
extern volatile uint32_t g_waveCore;
extern volatile uint32_t g_sessionLimitMs;   // 0 = no auto-stop
extern uint32_t g_sessionDeadlineMs;        // core-0 deadline; 0 = inactive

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

// ===== Power ================================================================
struct PowerState {
    int batPct = 0;
    int32_t batMv = 0;
    int32_t batMa = 0;      // signed: negative = discharging (AXP2101)
    bool charging = false;
    bool usbPresent = false;
    float estMinutesLeft = -1.0f;
    float avgDrawMa = 0.0f;
};
extern PowerState g_pwr;

// ===== Time =================================================================
struct TimeState {
    bool rtcOk = false;
    bool ntpSynced = false;
    int32_t tzOffsetMin = -420;  // default: US Mountain (UTC-7)
    uint32_t lastSyncEpoch = 0;
    bool use24h = false;
};
extern TimeState g_time;

// ===== Environment (Port A ENV III) + internal light sensor =================
struct EnvState {
    bool present = false;
    bool pressureOk = false;
    bool tempOk = false;
    float pressureHpa = 0.0f;
    float tempC = 0.0f;
    float humidity = 0.0f;
    float altitudeM = 0.0f;
    // LTR-553 on the CoreS3 internal bus
    bool alsPresent = false;
    uint16_t alsLux = 0;
    uint16_t proximity = 0;
    bool covered = false;
};
extern EnvState g_env;

// ===== Motion (BMI270 + BMM150) ============================================
struct MotionState {
    bool imuOk = false;
    bool magOk = false;
    float ax = 0, ay = 0, az = 0;
    float gx = 0, gy = 0, gz = 0;
    float mx = 0, my = 0, mz = 0;
    float pitchDeg = 0, rollDeg = 0;
    float headingDeg = -1.0f;
    uint32_t steps = 0;
    uint32_t stepsAtMidnight = 0;
    float activity = 0.0f;      // 0..1 smoothed motion energy
    bool wristRaised = false;
    uint32_t lastRaiseMs = 0;
};
extern MotionState g_motion;

// ===== Omni-probe ===========================================================
struct OmniState {
    bool micOk = false;
    bool active = false;
    float bands[OMNI_BANDS] = {0};
    float peakHz = 0.0f;
    float peakMag = 0.0f;
    float rmsDb = -90.0f;
    float hum60 = 0.0f;         // energy near 50/60 Hz mains
    uint32_t frames = 0;
};
extern OmniState g_omni;

// ===== Mesh (ESP-NOW) =======================================================
struct MeshPeer {
    uint8_t mac[6] = {0};
    char name[10] = {0};
    int8_t rssi = 0;
    int8_t batPct = -1;
    uint32_t lastSeenMs = 0;
    bool used = false;
};
struct MeshState {
    bool enabled = false;
    bool ready = false;
    uint8_t channel = 1;
    char selfName[10] = {0};
    uint8_t selfMac[6] = {0};
    MeshPeer peers[MESH_MAX_PEERS];
    uint32_t sent = 0;
    uint32_t recv = 0;
    char lastIntent[24] = {0};
};
extern MeshState g_mesh;

// ===== Ledger ===============================================================
struct LedgerState {
    bool sdOk = false;
    uint32_t seq = 0;
    uint8_t head[32] = {0};
    char lastEvent[28] = {0};
    uint32_t lastEventEpoch = 0;
    uint32_t written = 0;
};
extern LedgerState g_ledger;

// ===== UI / system ==========================================================
struct UiState {
    WatchFace face = FACE_CHRONO;
    bool screenOn = true;
    uint8_t brightness = BRIGHT_ACTIVE_DEFAULT;
    bool autoBright = true;
    bool wristWake = true;
    uint32_t screenTimeoutMs = SCREEN_TIMEOUT_MS_DEFAULT;
    uint32_t lastActivityMs = 0;
    uint32_t bootMs = 0;
    uint32_t runSessionStartMs = 0;
    uint32_t runAccumMs = 0;
    bool wifiOn = false;
    bool speakerHaptic = false;
    int8_t transition = 0;       // -1 / +1 slide direction, 0 = none
    uint32_t transitionMs = 0;
    char toast[32] = {0};
    uint32_t toastUntilMs = 0;
};
extern UiState g_ui;

void watchToast(const char *msg);
uint32_t currentRunMs(uint32_t nowMs);
