#pragma once

#include <RTClib.h>

namespace RtcClock {
bool begin();
bool update();
bool isAvailable();
bool hasLowBattery();
DateTime now();
bool setDateTime(const DateTime& value);
}  // namespace RtcClock
