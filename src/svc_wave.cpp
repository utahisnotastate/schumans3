#include "svc_wave.h"
#include <M5Unified.h>
#include <math.h>
#include "svc_omni.h"
#include "watch_state.h"

static TaskHandle_t g_waveTask = nullptr;
static uint32_t g_noiseState = 0xA5A523u;

static inline void setMotorDuty(uint16_t duty) {
    if (duty > PWM_MAX_DUTY) duty = PWM_MAX_DUTY;
#if ESP_ARDUINO_VERSION_MAJOR >= 3
    ledcWrite(MOTOR_PIN, duty);
#else
    ledcWrite(PWM_CHANNEL, duty);
#endif
    g_liveDuty = duty;
    g_motorOn = duty > 0;
}

static float softSquare(float freqHz, float t, float softness) {
    float drive = 1.0f / fmaxf(softness, 0.001f);
    return tanhf(drive * sinf(2.0f * (float)PI * freqHz * t));
}

static float schumannCascade(float t) {
    return 0.50f * softSquare(SCHUMANN_MODES_HZ[0], t, RIPPLE_SOFTNESS) +
           0.30f * softSquare(SCHUMANN_MODES_HZ[1], t, RIPPLE_SOFTNESS) +
           0.20f * softSquare(SCHUMANN_MODES_HZ[2], t, RIPPLE_SOFTNESS);
}

static float softStartScale(uint32_t nowMs) {
    if (!g_softStartEn) return 1.0f;
    uint32_t elapsed = nowMs - g_rampStartMs;
    if (elapsed >= SOFT_START_MS) return 1.0f;
    float x = elapsed / (float)SOFT_START_MS;
    return x * x * (3.0f - 2.0f * x);
}

static float nextNoise() {
    uint32_t x = g_noiseState;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_noiseState = x;
    return (x & 0xFFFFu) / 65535.0f;
}

void waveBeginSoftStart() {
    g_rampStartMs = millis();
    g_liveRamp = g_softStartEn ? 0.0f : 1.0f;
}

void waveSetSessionMinutes(uint32_t minutes) {
    g_sessionLimitMs = minutes ? (minutes * 60UL * 1000UL) : 0;
    if (g_running && g_sessionLimitMs) {
        g_sessionDeadlineMs = millis() + g_sessionLimitMs;
    } else if (!g_sessionLimitMs) {
        g_sessionDeadlineMs = 0;
    }
}

void waveApplyProtocol(PulseMode mode) {
    if (mode >= MODE_COUNT) mode = MODE_WAVE;
    g_mode = mode;
    g_restartWave = true;
    switch (mode) {
        case MODE_FOCUS:
            g_sessionLimitMs = SESSION_FOCUS_MS;
            g_softRipple = true;
            break;
        case MODE_BREATH:
            g_sessionLimitMs = SESSION_BREATH_MS;
            g_softRipple = true;
            break;
        case MODE_WINDDOWN:
            g_sessionLimitMs = SESSION_WINDDOWN_MS;
            g_softRipple = true;
            break;
        default:
            g_sessionLimitMs = 0;
            break;
    }
    if (g_running && g_sessionLimitMs) {
        g_sessionDeadlineMs = millis() + g_sessionLimitMs;
    } else {
        g_sessionDeadlineMs = 0;
    }
}

void waveMarkRunning(bool on) {
    uint32_t now = millis();
    if (on && !g_running) {
        g_ui.runSessionStartMs = now;
        g_running = true;
        g_restartWave = true;
        waveBeginSoftStart();
        if (g_sessionLimitMs) {
            g_sessionDeadlineMs = now + g_sessionLimitMs;
        }
    } else if (!on && g_running) {
        g_ui.runAccumMs += now - g_ui.runSessionStartMs;
        g_running = false;
        setMotorDuty(0);
        g_liveOhm = 0.0f;
        g_liveRipple = 0.0f;
        g_liveEnvelope = 0.0f;
        g_liveRamp = 0.0f;
        g_sessionDeadlineMs = 0;
    }
}

static void WaveformTask(void *pv) {
    (void)pv;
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
        float ramp = softStartScale(millis());
        g_liveRamp = ramp;

        if (mode == MODE_SQUARE) {
            if (nowUs - lastSquareToggleUs >= SQUARE_HALF_PERIOD_US) {
                lastSquareToggleUs = nowUs;
                squareOn = !squareOn;
                if (squareOn) g_pulseCount++;
            }
            setMotorDuty(squareOn ? (uint16_t)(powerLevel * ramp) : 0);
            g_liveOhm = 0.0f;
            g_liveRipple = squareOn ? 1.0f : -1.0f;
            g_liveEnvelope = 1.0f;
        } else if (mode == MODE_FOCUS) {
            float t = (nowUs - waveStartUs) / 1000000.0f;
            float focus = softSquare(FOCUS_HZ, t, RIPPLE_SOFTNESS);
            float noiseAm = 1.0f - FOCUS_NOISE_DEPTH +
                            FOCUS_NOISE_DEPTH * nextNoise();
            float norm = focus * 0.5f + 0.5f;
            float dutyF = norm * noiseAm * ramp * 0.80f *
                          (powerLevel / (float)PWM_MAX_DUTY) * PWM_MAX_DUTY;
            setMotorDuty((uint16_t)dutyF);
            g_liveOhm = 0.0f;
            g_liveRipple = focus;
            g_liveEnvelope = noiseAm;
        } else if (mode == MODE_BREATH) {
            float t = (nowUs - waveStartUs) / 1000000.0f;
            float ripple = softSquare(PULSE_HZ, t, RIPPLE_SOFTNESS);
            float envelope = sinf(2.0f * (float)PI * WAVE_ENVELOPE_HZ * t);
            float normRipple = ripple * 0.5f + 0.5f;
            float normEnvelope = envelope * 0.5f + 0.5f;
            float dutyF = normRipple * normEnvelope * ramp * 0.75f *
                          (powerLevel / (float)PWM_MAX_DUTY) * PWM_MAX_DUTY;
            setMotorDuty((uint16_t)dutyF);
            g_liveOhm = 0.0f;
            g_liveRipple = ripple;
            g_liveEnvelope = normEnvelope;
            uint32_t cyclesNow = (uint32_t)(t * WAVE_ENVELOPE_HZ);
            if (cyclesNow > g_breathCycles) g_breathCycles = cyclesNow;
        } else if (mode == MODE_WINDDOWN) {
            float t = (nowUs - waveStartUs) / 1000000.0f;
            float ripple = softSquare(PULSE_HZ, t, RIPPLE_SOFTNESS);
            float envelope =
                sinf(2.0f * (float)PI * WINDDOWN_ENVELOPE_HZ * t);
            float normRipple = ripple * 0.5f + 0.5f;
            float normEnvelope = envelope * 0.5f + 0.5f;
            float dutyF = normRipple * normEnvelope * ramp *
                          WINDDOWN_MAX_FRACTION *
                          (powerLevel / (float)PWM_MAX_DUTY) * PWM_MAX_DUTY;
            setMotorDuty((uint16_t)dutyF);
            g_liveOhm = 0.0f;
            g_liveRipple = ripple;
            g_liveEnvelope = normEnvelope;
        } else {
            float t = (nowUs - waveStartUs) / 1000000.0f;
            float ohm = sinf(2.0f * (float)PI * ohmHz * t);
            float ripple = g_softRipple
                               ? schumannCascade(t)
                               : sinf(2.0f * (float)PI * PULSE_HZ * t);
            float envelope = sinf(2.0f * (float)PI * WAVE_ENVELOPE_HZ * t);
            float composite = (ohm + ripple) * 0.5f;
            float normPower = composite * 0.5f + 0.5f;
            float normEnvelope = envelope * 0.5f + 0.5f;
            float fatigue = 1.0f;
            if (g_antiFatigue) {
                fatigue = 1.0f - ANTI_FATIGUE_DEPTH +
                          ANTI_FATIGUE_DEPTH *
                              sinf(2.0f * (float)PI * ANTI_FATIGUE_HZ * t);
            }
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

void waveBegin() {
    pinMode(MOTOR_PIN2, OUTPUT);
    digitalWrite(MOTOR_PIN2, LOW);
#if ESP_ARDUINO_VERSION_MAJOR >= 3
    ledcAttach(MOTOR_PIN, PWM_CARRIER_HZ, PWM_RES_BITS);
    ledcWrite(MOTOR_PIN, 0);
#else
    ledcSetup(PWM_CHANNEL, PWM_CARRIER_HZ, PWM_RES_BITS);
    ledcAttachPin(MOTOR_PIN, PWM_CHANNEL);
    ledcWrite(PWM_CHANNEL, 0);
#endif
    xTaskCreatePinnedToCore(WaveformTask, "WaveTask", 4096, nullptr, 2,
                            &g_waveTask, 1);
}

static uint32_t g_lastChirpMs = 0;
static bool g_lastEnvelopeRising = false;

void waveSetSpeakerHaptic(bool on) {
    g_ui.speakerHaptic = on;
    if (!on) {
        M5.Speaker.stop();
        return;
    }
    if (omniActive()) omniEnd();
    M5.Speaker.begin();
    M5.Speaker.setVolume(60);
}

void waveTick(uint32_t nowMs) {
    if (g_running && g_sessionDeadlineMs != 0 && nowMs >= g_sessionDeadlineMs) {
        waveMarkRunning(false);
        watchToast("session done");
        Serial.printf("{\"status\":\"SESSION_DONE\",\"mode\":\"%s\"}\n",
                      pulseModeName(g_mode));
    }

    if (!g_ui.speakerHaptic || !g_running) return;
    float env = g_liveEnvelope;
    bool rising = env > 0.9f;
    if (rising && !g_lastEnvelopeRising && (nowMs - g_lastChirpMs) > 3000) {
        g_lastChirpMs = nowMs;
        float toneHz = (g_mode == MODE_FOCUS) ? FOCUS_HZ : snapF(&g_ohmHz);
        if (toneHz < 80.0f) toneHz = 136.1f;
        M5.Speaker.tone(toneHz, 90);
    }
    g_lastEnvelopeRising = rising;
}
