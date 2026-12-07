#include "svc_motion.h"
#include <M5Unified.h>
#include <math.h>
#include "watch_state.h"

// --- step detector -----------------------------------------------------------
static float g_magEma = 1.0f;
static float g_magPrev = 0.0f;
static bool g_armed = true;
static uint32_t g_lastStepMs = 0;
static const float STEP_THRESH_G = 0.11f;
static const uint32_t STEP_REFRACTORY_MS = 260;

// --- wrist raise -------------------------------------------------------------
static bool g_raisePending = false;
static float g_screenUpPrev = 0.0f;
static uint32_t g_lastGyroActiveMs = 0;
static uint32_t g_lastRaiseEmitMs = 0;

// --- compass hard-iron calibration ------------------------------------------
static bool g_calibrating = false;
static float g_mMin[3] = {9999, 9999, 9999};
static float g_mMax[3] = {-9999, -9999, -9999};
static float g_mOff[3] = {0, 0, 0};

void motionBegin() {
    g_motion.imuOk = (M5.Imu.isEnabled() != 0);
    if (!g_motion.imuOk) return;
    float ax, ay, az;
    if (M5.Imu.getAccel(&ax, &ay, &az)) {
        g_magEma = sqrtf(ax * ax + ay * ay + az * az);
        g_screenUpPrev = az;
    }
    float mx, my, mz;
    g_motion.magOk = M5.Imu.getMag(&mx, &my, &mz);
}

static void updateSteps(float mag, uint32_t nowMs) {
    // High-pass: subtract a slow EMA so gravity drops out.
    g_magEma += (mag - g_magEma) * 0.08f;
    float ac = mag - g_magEma;

    if (g_armed && ac > STEP_THRESH_G && ac < g_magPrev &&
        (nowMs - g_lastStepMs) > STEP_REFRACTORY_MS) {
        g_motion.steps++;
        g_lastStepMs = nowMs;
        g_armed = false;
    }
    if (ac < STEP_THRESH_G * 0.35f) g_armed = true;
    g_magPrev = ac;

    float energy = fabsf(ac);
    g_motion.activity += (fminf(energy * 4.0f, 1.0f) - g_motion.activity) * 0.05f;
}

static void updateHeading() {
    if (!g_motion.magOk) {
        g_motion.headingDeg = -1.0f;
        return;
    }
    float mx = g_motion.mx - g_mOff[0];
    float my = g_motion.my - g_mOff[1];
    float mz = g_motion.mz - g_mOff[2];

    float pr = g_motion.pitchDeg * (float)M_PI / 180.0f;
    float rr = g_motion.rollDeg * (float)M_PI / 180.0f;
    float xh = mx * cosf(pr) + mz * sinf(pr);
    float yh = mx * sinf(rr) * sinf(pr) + my * cosf(rr) -
               mz * sinf(rr) * cosf(pr);
    float h = atan2f(-yh, xh) * 180.0f / (float)M_PI;
    if (h < 0) h += 360.0f;
    g_motion.headingDeg = h;
}

void motionPoll(uint32_t nowMs) {
    if (!g_motion.imuOk) return;
    M5.Imu.update();

    float ax, ay, az;
    if (!M5.Imu.getAccel(&ax, &ay, &az)) return;
    g_motion.ax = ax;
    g_motion.ay = ay;
    g_motion.az = az;

    float gx, gy, gz;
    if (M5.Imu.getGyro(&gx, &gy, &gz)) {
        g_motion.gx = gx;
        g_motion.gy = gy;
        g_motion.gz = gz;
        float rot = fabsf(gx) + fabsf(gy) + fabsf(gz);
        if (rot > 45.0f) g_lastGyroActiveMs = nowMs;
    }

    float mx, my, mz;
    if (M5.Imu.getMag(&mx, &my, &mz)) {
        g_motion.magOk = true;
        g_motion.mx = mx;
        g_motion.my = my;
        g_motion.mz = mz;
        if (g_calibrating) {
            float v[3] = {mx, my, mz};
            for (int i = 0; i < 3; i++) {
                if (v[i] < g_mMin[i]) g_mMin[i] = v[i];
                if (v[i] > g_mMax[i]) g_mMax[i] = v[i];
                g_mOff[i] = (g_mMin[i] + g_mMax[i]) * 0.5f;
            }
        }
    }

    float mag = sqrtf(ax * ax + ay * ay + az * az);
    g_motion.pitchDeg = atan2f(-ax, sqrtf(ay * ay + az * az)) * 180.0f / (float)M_PI;
    g_motion.rollDeg = atan2f(ay, az) * 180.0f / (float)M_PI;
    updateSteps(mag, nowMs);
    updateHeading();

    // Wrist raise: the screen normal swings up toward the face, and the
    // gyro saw real rotation in the last 1.2 s (so a slow desk nudge or a
    // static pose does not trip it).
    float screenUp = az;
    bool crossedUp = (g_screenUpPrev < 0.15f) && (screenUp > 0.42f);
    bool recentRotation = (nowMs - g_lastGyroActiveMs) < 1200;
    if (crossedUp && recentRotation && (nowMs - g_lastRaiseEmitMs) > 1500) {
        g_raisePending = true;
        g_lastRaiseEmitMs = nowMs;
        g_motion.lastRaiseMs = nowMs;
    }
    g_motion.wristRaised = screenUp > 0.42f;
    g_screenUpPrev = screenUp;
}

bool motionConsumeWristRaise() {
    if (!g_raisePending) return false;
    g_raisePending = false;
    return true;
}

void motionResetSteps() { g_motion.steps = 0; }

void motionCalibrateCompass(bool start) {
    g_calibrating = start;
    if (start) {
        for (int i = 0; i < 3; i++) {
            g_mMin[i] = 9999;
            g_mMax[i] = -9999;
        }
    }
}

bool motionCompassCalibrating() { return g_calibrating; }
