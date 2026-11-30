#pragma once

#include <stdint.h>

namespace Leds {
void begin();
void setStatus(bool ready, bool error, bool specialMode, bool network);
void update(uint32_t now);
}  // namespace Leds
