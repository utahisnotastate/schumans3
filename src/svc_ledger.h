#pragma once
#include <Arduino.h>

// Tamper-evident local log. Each entry is hashed together with the previous
// entry's hash, so any edit to history invalidates every hash after it.
// The chain head lives in NVS; the readable log goes to microSD when present.
void ledgerBegin();
void ledgerAppend(const char *event, const char *detail);
void ledgerHeadHex(char *buf, size_t n, int bytes);
bool ledgerMountSD();
