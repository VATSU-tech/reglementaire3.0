#pragma once

#include <stdint.h>

#include "../schedule/schedule.h"

namespace BellEngine {
struct Status {
  bool active;
  bool simulation;
  bool emergency;
  uint8_t sectionMask;
  uint32_t remainingMs;
};

void begin();
void update(uint32_t now);
bool getStatus(Status& output);
bool requestManual(
    uint8_t sectionMask,
    Schedule::BellPattern pattern = Schedule::BellPattern::Short,
    const char* source = "bouton", bool simulate = false);
bool requestStop(const char* source = "web");
void requestEmergency(const char* source = "bouton");
}  // namespace BellEngine
