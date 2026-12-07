#pragma once
#include <Arduino.h>

void timeBegin();
void timeTick(uint32_t nowMs);
// Local wall-clock derived from the RTC/system clock plus the tz offset.
struct WallClock {
    int hour24 = 0, minute = 0, second = 0;
    int year = 2026, month = 1, day = 1, weekday = 0;
    bool valid = false;
};
WallClock timeNow();
void timeFormatClock(const WallClock &wc, char *buf, size_t n, bool *isPmOut);
void timeFormatDate(const WallClock &wc, char *buf, size_t n);
bool timeSyncNtpBlocking(uint32_t timeoutMs);
void timeSetTzMinutes(int32_t minutes);
uint32_t timeEpochNow();
