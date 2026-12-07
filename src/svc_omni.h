#pragma once
#include <Arduino.h>

// "Omni-probe": the CoreS3 microphone used as a general software-defined
// transducer. One sensor, many meanings — spectrum, mains-hum detection,
// loudness — decided in software rather than by buying a part.
bool omniBegin();
void omniEnd();
bool omniActive();
void omniPoll(uint32_t nowMs);   // captures + transforms one frame
