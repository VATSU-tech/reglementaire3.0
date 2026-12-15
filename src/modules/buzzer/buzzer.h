#pragma once

#include <stdint.h>

namespace Buzzer {
enum class Pattern : uint8_t {
  Confirm,
  Error,
  BellShort,
  BellLong,
  BellDouble,
  Emergency,
  Warning
};

void begin();
void play(Pattern pattern);
bool playWarning();
void stop();
void update(uint32_t now);
}  // namespace Buzzer
