#pragma once
#include <Arduino.h>
#include "watch_config.h"

void facesBegin();
void facesSample(uint32_t nowMs);      // feed history buffers (always runs)
void facesDraw(uint32_t nowMs);        // renders header + body + footer
void facesTap(int x, int y);
void facesHold(int x, int y);
const char *facesTapHint();
const char *facesHoldHint();
void facesGoto(WatchFace f, int8_t dir);
