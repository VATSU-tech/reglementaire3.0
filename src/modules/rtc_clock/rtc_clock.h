#pragma once

#include <RTClib.h>
#include <stddef.h>
#include <stdint.h>

namespace RtcClock {
bool begin();
bool update();
bool isAvailable();
bool hasLowBattery();
bool hasDrifted();
DateTime now();
bool setDateTime(const DateTime& value, const char* source = "web");
bool setLocalDateTime(const char* date, const char* time,
                      const char* source = "web-manuel");
bool setFromBrowser(uint32_t utcEpoch, int16_t timezoneOffsetMinutes);
uint32_t timeChangeRevision();
bool hasLastSet();
DateTime lastSetTime();
void lastSetSource(char* output, size_t capacity);
}  // namespace RtcClock
