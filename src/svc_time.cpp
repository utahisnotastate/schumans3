#include "svc_time.h"
#include <M5Unified.h>
#include <time.h>
#include <sys/time.h>
#include "watch_state.h"

static const char *kWeekdays[7] = {"SUN", "MON", "TUE", "WED",
                                   "THU", "FRI", "SAT"};
static const char *kMonths[12] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                                  "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};

void timeBegin() {
    g_time.rtcOk = M5.Rtc.isEnabled();
    if (g_time.rtcOk) {
        // Pull the RTC into the system clock so time() works everywhere.
        M5.Rtc.setSystemTimeFromRtc();
    }
}

uint32_t timeEpochNow() { return (uint32_t)time(nullptr); }

WallClock timeNow() {
    WallClock wc;
    time_t utc = time(nullptr);
    if (utc < 1600000000L) {
        // Clock never set — fall back to the raw RTC registers if present.
        if (g_time.rtcOk) {
            auto dt = M5.Rtc.getDateTime();
            wc.hour24 = dt.time.hours;
            wc.minute = dt.time.minutes;
            wc.second = dt.time.seconds;
            wc.year = dt.date.year;
            wc.month = dt.date.month;
            wc.day = dt.date.date;
            wc.weekday = dt.date.weekDay;
            wc.valid = (wc.year > 2020);
        }
        return wc;
    }
    time_t local = utc + (time_t)g_time.tzOffsetMin * 60;
    struct tm tmv;
    gmtime_r(&local, &tmv);
    wc.hour24 = tmv.tm_hour;
    wc.minute = tmv.tm_min;
    wc.second = tmv.tm_sec;
    wc.year = tmv.tm_year + 1900;
    wc.month = tmv.tm_mon + 1;
    wc.day = tmv.tm_mday;
    wc.weekday = tmv.tm_wday;
    wc.valid = true;
    return wc;
}

void timeFormatClock(const WallClock &wc, char *buf, size_t n, bool *isPmOut) {
    if (!wc.valid) {
        snprintf(buf, n, "--:--");
        if (isPmOut) *isPmOut = false;
        return;
    }
    if (g_time.use24h) {
        snprintf(buf, n, "%02d:%02d", wc.hour24, wc.minute);
        if (isPmOut) *isPmOut = false;
        return;
    }
    int h = wc.hour24 % 12;
    if (h == 0) h = 12;
    snprintf(buf, n, "%d:%02d", h, wc.minute);
    if (isPmOut) *isPmOut = wc.hour24 >= 12;
}

void timeFormatDate(const WallClock &wc, char *buf, size_t n) {
    if (!wc.valid) {
        snprintf(buf, n, "SET CLOCK");
        return;
    }
    int wd = wc.weekday % 7;
    int mo = (wc.month - 1) % 12;
    if (mo < 0) mo = 0;
    snprintf(buf, n, "%s %d %s", kWeekdays[wd], wc.day, kMonths[mo]);
}

void timeSetTzMinutes(int32_t minutes) {
    g_time.tzOffsetMin = minutes;
}

// Caller is responsible for having Wi-Fi already connected.
bool timeSyncNtpBlocking(uint32_t timeoutMs) {
    configTime(0, 0, "pool.ntp.org", "time.nist.gov");
    uint32_t start = millis();
    while (millis() - start < timeoutMs) {
        time_t now = time(nullptr);
        if (now > 1600000000L) {
            if (g_time.rtcOk) {
                struct tm tmv;
                gmtime_r(&now, &tmv);
                m5::rtc_datetime_t dt;
                dt.date.year = tmv.tm_year + 1900;
                dt.date.month = tmv.tm_mon + 1;
                dt.date.date = tmv.tm_mday;
                dt.date.weekDay = tmv.tm_wday;
                dt.time.hours = tmv.tm_hour;
                dt.time.minutes = tmv.tm_min;
                dt.time.seconds = tmv.tm_sec;
                M5.Rtc.setDateTime(dt);   // RTC keeps UTC
            }
            g_time.ntpSynced = true;
            g_time.lastSyncEpoch = (uint32_t)now;
            return true;
        }
        delay(120);
    }
    return false;
}

void timeTick(uint32_t nowMs) { (void)nowMs; }
