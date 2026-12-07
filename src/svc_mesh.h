#pragma once
#include <Arduino.h>

// Sovereign mesh: ESP-NOW peer discovery with no router, no broker, no cloud
// account. The radio only exists while the mesh is switched on.
bool meshBegin();
void meshEnd();
void meshTick(uint32_t nowMs);
bool meshBroadcastIntent(const char *intent);
int meshLivePeerCount(uint32_t nowMs);
void meshSetName(const char *name);
