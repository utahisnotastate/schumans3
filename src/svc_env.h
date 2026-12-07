#pragma once
#include <Arduino.h>

// ENV III on Grove Port A (survives base removal — Port A is on the core).
bool envBegin();
void envPoll(uint32_t nowMs);
float envAmbientOhm();

// LTR-553 ambient-light + proximity on the CoreS3 internal I2C bus.
bool alsBegin();
void alsPoll(uint32_t nowMs);
uint8_t alsSuggestedBrightness(uint8_t current);
