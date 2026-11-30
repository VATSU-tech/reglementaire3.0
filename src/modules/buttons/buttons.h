#pragma once

#include <stdint.h>

namespace Buttons {
enum class Id : uint8_t { Previous, Next, Ok, Count };
enum class EventType : uint8_t { ShortPress, LongPress, Released };
struct Event {
  Id id;
  EventType type;
};

void begin();
void update(uint32_t now);
bool popEvent(Event& event);
bool isDown(Id id);
bool emergencyHeld(uint32_t now, uint32_t duration);
}  // namespace Buttons
