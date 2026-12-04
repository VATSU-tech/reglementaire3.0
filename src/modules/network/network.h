#pragma once

#include <stddef.h>
#include <stdint.h>

namespace Network {
bool begin();
void update();
void copyIpAddress(char* output, size_t capacity);
bool isConnected();
bool isWifiConnected();
bool isAccessPointMode();
bool getConfiguredSsid(char* output, size_t capacity);
bool saveCredentials(const char* ssid, const char* password);
void startAccessPoint();
}  // namespace Network
