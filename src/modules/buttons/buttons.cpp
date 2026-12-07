#include "buttons.h"

#include <Arduino.h>

#include "../../../config/pins.h"
#include "../../../config/settings.h"

namespace {
constexpr uint8_t buttonPins[] = {
    Pins::buttonPrevious, Pins::buttonNext, Pins::buttonOk};
constexpr uint32_t debounceMs = Settings::Buttons::debounceMs;
constexpr uint32_t longPressMs = Settings::Buttons::okLongPressMs;
constexpr uint8_t queueSize = Settings::Buttons::eventQueueSize;

struct ButtonState {
  bool stableDown;
  bool readingDown;
  bool longSent;
  uint32_t changedAt;
  uint32_t pressedAt;
};

ButtonState states[3] = {};
Buttons::Event queue[queueSize];
uint8_t queueRead = 0;
uint8_t queueWrite = 0;
uint32_t emergencyStarted = 0;
bool emergencyFired = false;

void enqueue(Buttons::Id id, Buttons::EventType type) {
  const uint8_t next = static_cast<uint8_t>((queueWrite + 1) % queueSize);
  if (next == queueRead) return;
  queue[queueWrite] = {id, type};
  queueWrite = next;
}
}  // namespace

namespace Buttons {
void begin() {
  for (uint8_t index = 0; index < 3; ++index) {
    pinMode(buttonPins[index], INPUT);
    const bool down = digitalRead(buttonPins[index]) == LOW;
    states[index] = {down, down, false, millis(), down ? millis() : 0};
  }
}

void update(uint32_t now) {
  for (uint8_t index = 0; index < 3; ++index) {
    ButtonState& state = states[index];
    const bool down = digitalRead(buttonPins[index]) == LOW;
    if (down != state.readingDown) {
      state.readingDown = down;
      state.changedAt = now;
    }
    if (down == state.stableDown || now - state.changedAt < debounceMs) continue;

    state.stableDown = down;
    const Id id = static_cast<Id>(index);
    if (down) {
      state.pressedAt = now;
      state.longSent = false;
    } else {
      if (!state.longSent) enqueue(id, EventType::ShortPress);
      enqueue(id, EventType::Released);
    }
  }
  ButtonState& ok = states[static_cast<uint8_t>(Id::Ok)];
  if (ok.stableDown && !ok.longSent && now - ok.pressedAt >= longPressMs) {
    ok.longSent = true;
    enqueue(Id::Ok, EventType::LongPress);
  }
  if (states[0].stableDown && states[1].stableDown) {
    if (emergencyStarted == 0) emergencyStarted = now;
  } else {
    emergencyStarted = 0;
    emergencyFired = false;
  }
}

bool popEvent(Event& event) {
  if (queueRead == queueWrite) return false;
  event = queue[queueRead];
  queueRead = static_cast<uint8_t>((queueRead + 1) % queueSize);
  return true;
}

bool isDown(Id id) {
  const uint8_t index = static_cast<uint8_t>(id);
  return index < 3 && states[index].stableDown;
}

bool emergencyHeld(uint32_t now, uint32_t duration) {
  if (emergencyStarted == 0 || emergencyFired ||
      now - emergencyStarted < duration) {
    return false;
  }
  emergencyFired = true;
  return true;
}
}  // namespace Buttons
