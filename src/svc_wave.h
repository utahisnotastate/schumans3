#pragma once
#include <Arduino.h>
#include "watch_config.h"

void waveBegin();          // sets up LEDC + starts the core-1 synthesis task
void waveMarkRunning(bool on);
void waveBeginSoftStart();
void waveApplyProtocol(PulseMode mode);  // sets mode + default session length
void waveSetSessionMinutes(uint32_t minutes);  // 0 clears auto-stop
void waveTick(uint32_t nowMs);   // speaker-proxy + session timer (core 0)
void waveSetSpeakerHaptic(bool on);
