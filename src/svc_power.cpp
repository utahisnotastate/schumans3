#include "svc_power.h"
#include <M5Unified.h>
#include "watch_state.h"

static float g_emaMa = 0.0f;
static bool g_emaInit = false;

void powerBegin() {
    powerPoll(millis());
    g_emaMa = powerModelledDrawMa();
    g_emaInit = true;
}

// What we believe the board is drawing right now, from what is switched on.
// Used when the PMU current reading is absent or dominated by USB input.
float powerModelledDrawMa() {
    float ma = MA_SCREEN_OFF;
    if (g_ui.screenOn) {
        float b = g_ui.brightness / 100.0f;
        ma = MA_SCREEN_ON_MIN + (MA_SCREEN_ON_MAX - MA_SCREEN_ON_MIN) * b;
    }
    if (g_ui.wifiOn || g_mesh.enabled) ma += MA_WIFI_ON;
    if (g_running) {
        float duty = snapU16(&g_liveDuty) / (float)PWM_MAX_DUTY;
        ma += MA_MOTOR_FULL * duty;
    }
    if (g_omni.active) ma += 12.0f;
    return ma;
}

void powerPoll(uint32_t nowMs) {
    (void)nowMs;
    g_pwr.batPct = M5.Power.getBatteryLevel();
    g_pwr.batMv = M5.Power.getBatteryVoltage();
    g_pwr.batMa = M5.Power.getBatteryCurrent();
    g_pwr.charging = (M5.Power.isCharging() == m5::Power_Class::is_charging);
    g_pwr.usbPresent = g_pwr.charging || (g_pwr.batMa > 5);

    float instant;
    // AXP2101 reports signed battery current; negative means discharging.
    if (!g_pwr.charging && g_pwr.batMa < -1 && g_pwr.batMa > -2000) {
        instant = (float)(-g_pwr.batMa);
    } else {
        instant = powerModelledDrawMa();
    }
    if (!g_emaInit) {
        g_emaMa = instant;
        g_emaInit = true;
    } else {
        g_emaMa += (instant - g_emaMa) * 0.05f;   // ~20 sample time constant
    }
    g_pwr.avgDrawMa = g_emaMa;
    g_pwr.estMinutesLeft = powerEstimateMinutes();
}

float powerEstimateMinutes() {
    if (g_pwr.charging) return -1.0f;
    float draw = g_pwr.avgDrawMa;
    if (draw < 5.0f) return -1.0f;
    float mahLeft = BATTERY_MAH_BARE * (g_pwr.batPct / 100.0f);
    return (mahLeft / draw) * 60.0f;
}

const char *powerSourceName() {
    if (g_pwr.charging) return "USB CHG";
    if (g_pwr.usbPresent) return "USB";
    return "BATT";
}
