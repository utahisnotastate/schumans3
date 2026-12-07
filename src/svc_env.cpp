#include "svc_env.h"
#include <M5Unified.h>
#include <M5UnitENV.h>
#include <math.h>
#include "watch_state.h"

static SHT3X g_sht30;
static QMP6988 g_qmp6988;

static float clampOhm(float hz) {
    if (hz < OHM_HZ_MIN) return OHM_HZ_MIN;
    if (hz > OHM_HZ_MAX) return OHM_HZ_MAX;
    return hz;
}

bool envBegin() {
    bool pressure = g_qmp6988.begin(&Wire, QMP6988_SLAVE_ADDRESS_L, PORTA_SDA,
                                    PORTA_SCL, PORTA_I2C_HZ);
    bool temp = g_sht30.begin(&Wire, SHT3X_I2C_ADDR, PORTA_SDA, PORTA_SCL,
                              PORTA_I2C_HZ);
    if (pressure || temp) {
        g_env.present = true;
        g_env.pressureOk = pressure;
        g_env.tempOk = temp;
        return true;
    }
    g_env.present = false;
    g_ohmHz = OHM_HZ_BASE;
    return false;
}

// Novelty ambient detune from barometric pressure (+ light temp trim).
// Not atmospheric impedance matching — see README.
float envAmbientOhm() {
    float pressurePa = g_env.pressureHpa * 100.0f;
    if (pressurePa < 50000.0f) return OHM_HZ_BASE;
    float pressureVariance = (SEA_LEVEL_PA - pressurePa) / 1000.0f;
    float tempVariance = g_env.tempOk ? ((25.0f - g_env.tempC) / 10.0f) : 0.0f;
    return clampOhm(OHM_HZ_BASE + pressureVariance * 0.05f +
                    tempVariance * 0.02f);
}

void envPoll(uint32_t nowMs) {
    (void)nowMs;
    if (!g_env.present) return;

    bool gotP = g_qmp6988.update();
    bool gotT = g_sht30.update();
    g_env.pressureOk = gotP;
    g_env.tempOk = gotT;

    if (gotP) {
        g_env.pressureHpa = g_qmp6988.pressure / 100.0f;
        g_env.altitudeM = g_qmp6988.altitude;
    }
    if (gotT) {
        g_env.tempC = g_sht30.cTemp;
        g_env.humidity = g_sht30.humidity;
    }

    if (g_ambientTune && gotP) {
        g_ohmHz = envAmbientOhm();
    } else if (!g_ambientTune) {
        g_ohmHz = OHM_HZ_BASE;
    }
}

// ---------------------------------------------------------------------------
// LTR-553ALS-01 — ambient light + proximity, on the CoreS3 internal bus.
// Gives auto-brightness and a palm-cover-to-sleep gesture with no extra parts.
// ---------------------------------------------------------------------------
static const uint8_t LTR553_ADDR = 0x23;
static const uint8_t LTR_ALS_CONTR = 0x80;
static const uint8_t LTR_PS_CONTR = 0x81;
static const uint8_t LTR_PS_LED = 0x82;
static const uint8_t LTR_PS_N_PULSES = 0x83;
static const uint8_t LTR_PS_MEAS_RATE = 0x84;
static const uint8_t LTR_ALS_MEAS_RATE = 0x85;
static const uint8_t LTR_PART_ID = 0x86;
static const uint8_t LTR_ALS_DATA = 0x88;   // CH1_0,CH1_1,CH0_0,CH0_1
static const uint8_t LTR_PS_DATA = 0x8D;    // PS_0, PS_1

static uint32_t g_coveredSinceMs = 0;

bool alsBegin() {
    uint8_t id = 0;
    if (!M5.In_I2C.readRegister(LTR553_ADDR, LTR_PART_ID, &id, 1, 400000)) {
        g_env.alsPresent = false;
        return false;
    }
    if (id != 0x92) {
        g_env.alsPresent = false;
        return false;
    }
    M5.In_I2C.writeRegister8(LTR553_ADDR, LTR_ALS_CONTR, 0x01, 400000);
    delay(10);
    M5.In_I2C.writeRegister8(LTR553_ADDR, LTR_PS_LED, 0x7F, 400000);
    M5.In_I2C.writeRegister8(LTR553_ADDR, LTR_PS_N_PULSES, 0x08, 400000);
    M5.In_I2C.writeRegister8(LTR553_ADDR, LTR_PS_MEAS_RATE, 0x02, 400000);
    M5.In_I2C.writeRegister8(LTR553_ADDR, LTR_ALS_MEAS_RATE, 0x03, 400000);
    M5.In_I2C.writeRegister8(LTR553_ADDR, LTR_PS_CONTR, 0x03, 400000);
    delay(10);
    g_env.alsPresent = true;
    return true;
}

void alsPoll(uint32_t nowMs) {
    if (!g_env.alsPresent) return;

    uint8_t buf[4] = {0};
    if (M5.In_I2C.readRegister(LTR553_ADDR, LTR_ALS_DATA, buf, 4, 400000)) {
        uint16_t ch1 = (uint16_t)buf[0] | ((uint16_t)buf[1] << 8);
        uint16_t ch0 = (uint16_t)buf[2] | ((uint16_t)buf[3] << 8);
        // Coarse lux: visible channel dominates; good enough to drive the
        // backlight, which is all we use it for.
        uint32_t lux = ch0 > ch1 ? (uint32_t)(ch0 - ch1) : 0;
        g_env.alsLux = (uint16_t)(lux > 65535 ? 65535 : lux);
    }

    uint8_t pbuf[2] = {0};
    if (M5.In_I2C.readRegister(LTR553_ADDR, LTR_PS_DATA, pbuf, 2, 400000)) {
        uint16_t ps = (uint16_t)pbuf[0] | ((uint16_t)(pbuf[1] & 0x07) << 8);
        g_env.proximity = ps;
        bool near = ps > 600;
        if (near) {
            if (g_coveredSinceMs == 0) g_coveredSinceMs = nowMs;
            g_env.covered = (nowMs - g_coveredSinceMs) > 700;
        } else {
            g_coveredSinceMs = 0;
            g_env.covered = false;
        }
    }
}

uint8_t alsSuggestedBrightness(uint8_t current) {
    if (!g_env.alsPresent) return current;
    uint16_t lux = g_env.alsLux;
    uint8_t target;
    if (lux < 8) target = 15;
    else if (lux < 40) target = 30;
    else if (lux < 150) target = 50;
    else if (lux < 600) target = 75;
    else target = 100;
    // Ease toward the target so the backlight never steps visibly.
    int next = (int)current + (target > current ? 3 : -3);
    if ((target > current && next > target) ||
        (target < current && next < target)) {
        next = target;
    }
    if (next < BRIGHT_FLOOR) next = BRIGHT_FLOOR;
    if (next > BRIGHT_CEIL) next = BRIGHT_CEIL;
    return (uint8_t)next;
}
