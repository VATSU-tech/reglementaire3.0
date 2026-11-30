#include "rtc_clock.h"

#include <Wire.h>

#include "../../../config/pins.h"

namespace {
RTC_DS3231 clockDevice;
bool available = false;
bool lowBattery = false;
DateTime cachedTime(2000, 1, 1, 0, 0, 0);
uint32_t lastRead = 0;
}  // namespace

namespace RtcClock {
bool begin() {
  Wire.begin(Pins::rtcSda, Pins::rtcScl);
  available = clockDevice.begin();
  if (!available) return false;
  lowBattery = clockDevice.lostPower();
  cachedTime = clockDevice.now();
  if (lowBattery) clockDevice.adjust(DateTime(F(__DATE__), F(__TIME__)));
  return true;
}

bool update() {
  if (!available || millis() - lastRead < 250) return available;
  lastRead = millis();
  cachedTime = clockDevice.now();
  lowBattery = clockDevice.lostPower();
  return true;
}

bool isAvailable() { return available; }
bool hasLowBattery() { return lowBattery; }
DateTime now() { return cachedTime; }

bool setDateTime(const DateTime& value) {
  if (!available) return false;
  clockDevice.adjust(value);
  cachedTime = value;
  lowBattery = false;
  return true;
}
}  // namespace RtcClock
