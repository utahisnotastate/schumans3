#pragma once
#include <Arduino.h>

void powerBegin();
void powerPoll(uint32_t nowMs);
// Model-based runtime estimate in minutes; falls back to the coulomb-ish
// estimate from the AXP2101 current reading when it is trustworthy.
float powerEstimateMinutes();
float powerModelledDrawMa();
const char *powerSourceName();
