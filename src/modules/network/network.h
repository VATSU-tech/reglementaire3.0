#pragma once

#include <stdint.h>

namespace Network {
bool begin();
void update();
const char* ipAddress();
bool isConnected();
void startAccessPoint();
}  // namespace Network
