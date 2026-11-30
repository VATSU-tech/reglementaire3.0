#pragma once

#include <stdint.h>

#include "../schedule/schedule.h"

namespace BellEngine {
void begin();
void update(uint32_t now);
bool requestManual(uint8_t sectionMask);
void requestEmergency();
void setSimulation(bool enabled);
}  // namespace BellEngine
