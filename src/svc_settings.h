#pragma once
#include <Arduino.h>

void settingsBegin();
void settingsSave();
void settingsSaveSoon();      // debounced; call from UI handlers
void settingsTick(uint32_t nowMs);
void settingsSaveWifi(const char *ssid, const char *pass);
bool settingsGetWifi(char *ssid, size_t ssidLen, char *pass, size_t passLen);
