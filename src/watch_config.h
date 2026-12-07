#pragma once
// ---------------------------------------------------------------------------
// SCHUMANS3 WATCH — build-wide configuration.
//
// Target: M5Stack CoreS3 worn on the wrist with the DIN / M5GO base REMOVED.
//
// What removing the base costs you:
//   - Port B (G8/G9) and Port C (G17/G18) Grove sockets are gone.
//   - The extra 500 mAh of base battery is gone (internal 500 mAh remains).
// What survives on the bare core:
//   - Port A (G1=SCL, G2=SDA) Grove socket — it is on the core itself.
//   - Port A is an I2C *bus*, so ENV III + any other I2C unit can share it
//     through a Grove hub. You do not need three ports, you need one bus.
// ---------------------------------------------------------------------------

#include <Arduino.h>

// --- Grove Port A (on the bare CoreS3) -------------------------------------
static const int PORTA_SDA = 2;
static const int PORTA_SCL = 1;
static const uint32_t PORTA_I2C_HZ = 400000U;

// --- Port B haptic motor ----------------------------------------------------
// These pins exist on the M-BUS whether or not a base is attached; with the
// base removed nothing is wired to them, so the wave engine runs "dry" and
// the speaker proxy carries the pattern instead.
static const int MOTOR_PIN = 8;
static const int MOTOR_PIN2 = 9;

// --- Wave engine ------------------------------------------------------------
// Observed Earth-ionosphere cavity modes scale as sqrt(n(n+1)), NOT 7.83*n.
// Used as haptic texture rates only — this device does not receive/transmit
// planetary Schumann fields.
static const float SCHUMANN_MODES_HZ[5] = {7.83f, 14.3f, 20.8f, 27.3f, 33.8f};
static const float PULSE_HZ = 7.83f;          // mode n=1
static const float FOCUS_HZ = 14.3f;          // mode n=2 — steadier focus feel
static const float OHM_HZ_BASE = 136.1f;
static const float OHM_HZ_MIN = 134.0f;
static const float OHM_HZ_MAX = 138.0f;
static const float WAVE_ENVELOPE_HZ = 0.1f;   // 6 breaths/min paced cue
static const float WINDDOWN_ENVELOPE_HZ = 0.05f;
static const float WAVE_MAX_FRACTION = 0.85f;
static const float WINDDOWN_MAX_FRACTION = 0.55f;
static const float FOCUS_NOISE_DEPTH = 0.12f; // light broadband AM (SR-inspired)
static const float SEA_LEVEL_PA = 101325.0f;
static const float RIPPLE_SOFTNESS = 0.12f;
static const float ANTI_FATIGUE_HZ = 0.08f;
static const float ANTI_FATIGUE_DEPTH = 0.08f;
static const uint32_t SOFT_START_MS = 5000;
// Default timed sessions (protocol pacing — not medical dosing)
static const uint32_t SESSION_FOCUS_MS = 25UL * 60UL * 1000UL;     // deep-work block
static const uint32_t SESSION_BREATH_MS = 12UL * 60UL * 1000UL;    // urge wave window
static const uint32_t SESSION_WINDDOWN_MS = 20UL * 60UL * 1000UL;

static const int PWM_RES_BITS = 10;
static const int PWM_MAX_DUTY = (1 << PWM_RES_BITS) - 1;
static const int PWM_CARRIER_HZ = 20000;
static const int PWM_CHANNEL = 0;

static const TickType_t WAVE_PERIOD_TICKS = pdMS_TO_TICKS(1);
static const uint32_t SQUARE_HALF_PERIOD_US =
    (uint32_t)((1000000.0f / PULSE_HZ) / 2.0f);

// --- Screen -----------------------------------------------------------------
static const int SCREEN_W = 320;
static const int SCREEN_H = 240;
static const int HDR_H = 26;   // status strip
static const int FTR_H = 22;   // hint / page-dot strip
static const int BODY_Y = HDR_H;
static const int BODY_H = SCREEN_H - HDR_H - FTR_H;

// --- Power policy defaults (tuned for all-day wear on 500 mAh) --------------
static const uint8_t BRIGHT_ACTIVE_DEFAULT = 70;
static const uint8_t BRIGHT_FLOOR = 8;
static const uint8_t BRIGHT_CEIL = 100;
static const uint32_t SCREEN_TIMEOUT_MS_DEFAULT = 8000;
static const uint32_t UI_PERIOD_ACTIVE_MS = 100;   // 10 fps while looked at
static const uint32_t UI_PERIOD_IDLE_MS = 1000;    // 1 fps when static
static const uint32_t ENV_POLL_MS = 2000;
static const uint32_t POWER_POLL_MS = 1000;
static const uint32_t IMU_POLL_MS = 20;            // 50 Hz for step detection

// Nominal current draw (mA) used for the runtime estimator. Measured-ish
// figures for CoreS3; refine with SYSTEM > CALIBRATE if yours differs.
static const float MA_SCREEN_OFF = 42.0f;
static const float MA_SCREEN_ON_MIN = 95.0f;
static const float MA_SCREEN_ON_MAX = 205.0f;
static const float MA_WIFI_ON = 85.0f;
static const float MA_MOTOR_FULL = 90.0f;
static const float BATTERY_MAH_BARE = 500.0f;

// --- Faces ------------------------------------------------------------------
enum WatchFace : uint8_t {
    FACE_CHRONO = 0,
    FACE_VITALS,
    FACE_WAVE,
    FACE_ENV,
    FACE_OMNI,
    FACE_MOTION,
    FACE_MESH,
    FACE_LEDGER,
    FACE_SYSTEM,
    FACE_COUNT
};

extern const char *const kFaceNames[FACE_COUNT];

// Protocols for focus / urge-pacing / wind-down. Honest haptic timing tools —
// not vagus stim, not V2K shields, not medical treatment.
enum PulseMode : uint8_t {
    MODE_SQUARE = 0,    // steady 7.83 Hz on/off
    MODE_WAVE = 1,      // Ohm + multi-mode ripple + 0.1 Hz breath envelope
    MODE_FOCUS = 2,     // 14.3 Hz soft-square + light noise AM (ADHD focus block)
    MODE_BREATH = 3,    // strong 0.1 Hz envelope + soft 7.83 (urge-reset cue)
    MODE_WINDDOWN = 4,  // soft 7.83 + slow swell, lower power
    MODE_COUNT = 5
};

inline const char *pulseModeName(PulseMode m) {
    switch (m) {
        case MODE_SQUARE: return "SQUARE";
        case MODE_WAVE: return "WAVE";
        case MODE_FOCUS: return "FOCUS";
        case MODE_BREATH: return "BREATH";
        case MODE_WINDDOWN: return "WINDDOWN";
        default: return "?";
    }
}

// --- Omni-probe (mic FFT) ---------------------------------------------------
static const int OMNI_FFT_N = 512;          // 512-point radix-2
static const uint32_t OMNI_RATE_HZ = 16000; // 31.25 Hz per bin, 0..8 kHz
static const int OMNI_BANDS = 32;           // log-spaced display bands

// --- Mesh -------------------------------------------------------------------
static const uint8_t MESH_MAX_PEERS = 8;
static const uint32_t MESH_BEACON_MS = 3000;
static const uint32_t MESH_PEER_TIMEOUT_MS = 20000;
static const uint8_t MESH_PROTO_VER = 1;
