#pragma once

#include <stdint.h>

namespace Leds {
void begin();
void setStatus(bool ready, bool warning, bool specialMode, bool wifiConnected,
               bool accessPoint, bool bellActive);
void update(uint32_t now);
}  // namespace Leds
