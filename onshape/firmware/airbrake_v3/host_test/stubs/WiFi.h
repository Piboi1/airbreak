#pragma once
#include "Arduino.h"
#define WIFI_STA 1
struct FakeWiFi { void mode(int) {} void disconnect() {} String macAddress() { return String("fake"); } };
static FakeWiFi WiFi;
