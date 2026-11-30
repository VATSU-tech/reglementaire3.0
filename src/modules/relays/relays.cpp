#include "relays.h"

#include <Arduino.h>

#include "../../../config/pins.h"

namespace {
constexpr uint8_t relayPins[] = {
    Pins::relayMaternelle, Pins::relayPrimaire, Pins::relaySecondaire};
bool relayStates[] = {false, false, false};

uint8_t indexOf(Relays::Section section) {
  return static_cast<uint8_t>(section);
}
}  // namespace

namespace Relays {
void begin() {
  for (uint8_t index = 0; index < 3; ++index) {
    pinMode(relayPins[index], OUTPUT);
    digitalWrite(relayPins[index], LOW);
  }
}

void set(Section section, bool enabled) {
  const uint8_t index = indexOf(section);
  if (index >= 3) return;
  relayStates[index] = enabled;
  digitalWrite(relayPins[index], enabled ? HIGH : LOW);
}

void setAll(bool enabled) {
  for (uint8_t index = 0; index < 3; ++index) {
    set(static_cast<Section>(index), enabled);
  }
}

bool isEnabled(Section section) {
  const uint8_t index = indexOf(section);
  return index < 3 && relayStates[index];
}
}  // namespace Relays
