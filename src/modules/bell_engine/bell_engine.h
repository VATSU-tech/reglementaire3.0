#pragma once

#include <stdint.h>

#include "../schedule/schedule.h"

namespace BellEngine {
void begin();
void update(uint32_t now);
bool requestManual(
    uint8_t sectionMask,
    Schedule::BellPattern pattern = Schedule::BellPattern::Short,
    const char* source = "bouton", bool simulate = false);
void requestEmergency();
}  // namespace BellEngine
