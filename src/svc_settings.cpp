#include "svc_settings.h"
#include <Preferences.h>
#include "watch_state.h"

static Preferences prefs;
static bool g_dirty = false;
static uint32_t g_dirtyAtMs = 0;
static const uint32_t SAVE_DEBOUNCE_MS = 4000;

void settingsBegin() {
    prefs.begin("watch", false);
    g_ui.brightness = prefs.getUChar("bright", BRIGHT_ACTIVE_DEFAULT);
    g_ui.autoBright = prefs.getBool("autobright", true);
    g_ui.wristWake = prefs.getBool("wristwake", true);
    g_ui.screenTimeoutMs = prefs.getUInt("scrto", SCREEN_TIMEOUT_MS_DEFAULT);
    g_ui.face = (WatchFace)prefs.getUChar("face", FACE_CHRONO);
    if (g_ui.face >= FACE_COUNT) g_ui.face = FACE_CHRONO;
    g_ui.speakerHaptic = prefs.getBool("spkhaptic", false);

    g_time.tzOffsetMin = prefs.getInt("tzmin", -420);
    g_time.use24h = prefs.getBool("h24", false);

    g_powerLevel = prefs.getUShort("power", PWM_MAX_DUTY);
    g_mode = (PulseMode)prefs.getUChar("mode", MODE_WAVE);
    if (g_mode >= MODE_COUNT) g_mode = MODE_WAVE;
    g_softRipple = prefs.getBool("softrip", true);
    g_antiFatigue = prefs.getBool("antifat", true);
    g_softStartEn = prefs.getBool("softstart", true);
    g_ambientTune = prefs.getBool("ambient", true);
    g_running = prefs.getBool("running", true);

    g_mesh.enabled = prefs.getBool("mesh", false);
    g_motion.steps = prefs.getUInt("steps", 0);
    g_ledger.seq = prefs.getUInt("ledseq", 0);
    size_t got = prefs.getBytes("ledhead", g_ledger.head, 32);
    if (got != 32) memset(g_ledger.head, 0, 32);
}

void settingsSave() {
    prefs.putUChar("bright", g_ui.brightness);
    prefs.putBool("autobright", g_ui.autoBright);
    prefs.putBool("wristwake", g_ui.wristWake);
    prefs.putUInt("scrto", g_ui.screenTimeoutMs);
    prefs.putUChar("face", (uint8_t)g_ui.face);
    prefs.putBool("spkhaptic", g_ui.speakerHaptic);

    prefs.putInt("tzmin", g_time.tzOffsetMin);
    prefs.putBool("h24", g_time.use24h);

    prefs.putUShort("power", g_powerLevel);
    prefs.putUChar("mode", (uint8_t)g_mode);
    prefs.putBool("softrip", g_softRipple);
    prefs.putBool("antifat", g_antiFatigue);
    prefs.putBool("softstart", g_softStartEn);
    prefs.putBool("ambient", g_ambientTune);
    prefs.putBool("running", g_running);

    prefs.putBool("mesh", g_mesh.enabled);
    prefs.putUInt("steps", g_motion.steps);
    prefs.putUInt("ledseq", g_ledger.seq);
    prefs.putBytes("ledhead", g_ledger.head, 32);
    g_dirty = false;
}

void settingsSaveSoon() {
    g_dirty = true;
    g_dirtyAtMs = millis();
}

void settingsTick(uint32_t nowMs) {
    if (!g_dirty) return;
    if (nowMs - g_dirtyAtMs < SAVE_DEBOUNCE_MS) return;
    settingsSave();
}

void settingsSaveWifi(const char *ssid, const char *pass) {
    prefs.putString("ssid", ssid);
    prefs.putString("pass", pass);
}

bool settingsGetWifi(char *ssid, size_t ssidLen, char *pass, size_t passLen) {
    String s = prefs.getString("ssid", "");
    String p = prefs.getString("pass", "");
    if (s.length() == 0) return false;
    snprintf(ssid, ssidLen, "%s", s.c_str());
    snprintf(pass, passLen, "%s", p.c_str());
    return true;
}
