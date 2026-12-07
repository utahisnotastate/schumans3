#pragma once
#include <Arduino.h>

void motionBegin();
void motionPoll(uint32_t nowMs);
bool motionConsumeWristRaise();   // true once per detected raise gesture
void motionResetSteps();
void motionCalibrateCompass(bool start);
bool motionCompassCalibrating();
