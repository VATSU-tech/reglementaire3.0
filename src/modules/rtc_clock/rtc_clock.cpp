#include "rtc_clock.h"

#include <Wire.h>
#include <cstring>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include "../../../config/pins.h"
#include "../../../config/settings.h"

namespace {
RTC_DS3231 clockDevice;
bool available = false;
bool lowBattery = false;
bool clockDrifted = false;
DateTime cachedTime(2000, 1, 1, 0, 0, 0);
DateTime lastSet(2000, 1, 1, 0, 0, 0);
uint32_t lastRead = 0;
uint32_t driftLastMillis = 0;
uint64_t driftElapsedMillis = 0;
uint32_t driftReferenceEpoch = 0;
uint32_t changeRevision = 0;
bool lastSetAvailable = false;
char lastSource[24] = "";
SemaphoreHandle_t clockMutex = nullptr;

bool parseTwoDigits(const char* value, uint8_t& result) {
  if (value[0] < '0' || value[0] > '9' ||
      value[1] < '0' || value[1] > '9') {
    return false;
  }
  result = static_cast<uint8_t>((value[0] - '0') * 10 + value[1] - '0');
  return true;
}

bool parseFourDigits(const char* value, uint16_t& result) {
  result = 0;
  for (uint8_t index = 0; index < 4; ++index) {
    if (value[index] < '0' || value[index] > '9') return false;
    result = static_cast<uint16_t>(result * 10 + value[index] - '0');
  }
  return true;
}

bool applyDateTime(const DateTime& value, const char* source) {
  if (!value.isValid() || clockMutex == nullptr) return false;
  xSemaphoreTake(clockMutex, portMAX_DELAY);
  if (!available) {
    xSemaphoreGive(clockMutex);
    return false;
  }
  clockDevice.adjust(value);
  cachedTime = value;
  lastRead = millis();
  driftLastMillis = lastRead;
  driftElapsedMillis = 0;
  driftReferenceEpoch = value.unixtime();
  clockDrifted = false;
  lowBattery = false;
  lastSet = value;
  lastSetAvailable = true;
  ++changeRevision;
  strlcpy(lastSource, source, sizeof(lastSource));
  xSemaphoreGive(clockMutex);
  return true;
}
}  // namespace

namespace RtcClock {
bool begin() {
  clockMutex = xSemaphoreCreateMutex();
  if (clockMutex == nullptr) return false;
  Wire.begin(Pins::rtcSda, Pins::rtcScl);
  available = clockDevice.begin();
  if (!available) return false;
  lowBattery = clockDevice.lostPower();
  cachedTime = clockDevice.now();
  if (lowBattery) {
    clockDevice.adjust(DateTime(F(__DATE__), F(__TIME__)));
    cachedTime = clockDevice.now();
  }
  driftLastMillis = millis();
  driftElapsedMillis = 0;
  driftReferenceEpoch = cachedTime.unixtime();
  clockDrifted = false;
  return true;
}

bool update() {
  if (clockMutex == nullptr) return false;
  xSemaphoreTake(clockMutex, portMAX_DELAY);
  if (!available ||
      millis() - lastRead < Settings::Rtc::refreshIntervalMs) {
    const bool ready = available;
    xSemaphoreGive(clockMutex);
    return ready;
  }
  lastRead = millis();
  cachedTime = clockDevice.now();
  lowBattery = clockDevice.lostPower();
  const uint32_t driftCheckMillis = millis();
  driftElapsedMillis +=
      static_cast<uint32_t>(driftCheckMillis - driftLastMillis);
  driftLastMillis = driftCheckMillis;
  const uint64_t elapsedSeconds = driftElapsedMillis / 1000U;
  const int64_t expectedEpoch =
      static_cast<int64_t>(driftReferenceEpoch) +
      static_cast<int64_t>(elapsedSeconds);
  int64_t drift = static_cast<int64_t>(cachedTime.unixtime()) - expectedEpoch;
  if (drift < 0) drift = -drift;
  if (drift > Settings::Led::rtcDriftWarningSeconds) {
    clockDrifted = true;
  }
  xSemaphoreGive(clockMutex);
  return true;
}

bool isAvailable() {
  if (clockMutex == nullptr) return false;
  xSemaphoreTake(clockMutex, portMAX_DELAY);
  const bool ready = available;
  xSemaphoreGive(clockMutex);
  return ready;
}

bool hasLowBattery() {
  if (clockMutex == nullptr) return true;
  xSemaphoreTake(clockMutex, portMAX_DELAY);
  const bool low = lowBattery;
  xSemaphoreGive(clockMutex);
  return low;
}

bool hasDrifted() {
  if (clockMutex == nullptr) return true;
  xSemaphoreTake(clockMutex, portMAX_DELAY);
  const bool drifted = clockDrifted;
  xSemaphoreGive(clockMutex);
  return drifted;
}

DateTime now() {
  if (clockMutex == nullptr) return cachedTime;
  xSemaphoreTake(clockMutex, portMAX_DELAY);
  const DateTime value = cachedTime;
  xSemaphoreGive(clockMutex);
  return value;
}

bool setDateTime(const DateTime& value, const char* source) {
  return applyDateTime(value, source);
}

bool setLocalDateTime(const char* date, const char* time, const char* source) {
  if (date == nullptr || time == nullptr || strlen(date) != 10 ||
      strlen(time) != 8 || date[4] != '-' || date[7] != '-' ||
      time[2] != ':' || time[5] != ':') {
    return false;
  }
  uint16_t year = 0;
  uint8_t month = 0;
  uint8_t day = 0;
  uint8_t hour = 0;
  uint8_t minute = 0;
  uint8_t second = 0;
  if (!parseFourDigits(date, year) || !parseTwoDigits(date + 5, month) ||
      !parseTwoDigits(date + 8, day) || !parseTwoDigits(time, hour) ||
      !parseTwoDigits(time + 3, minute) ||
      !parseTwoDigits(time + 6, second)) {
    return false;
  }
  return applyDateTime(DateTime(year, month, day, hour, minute, second), source);
}

bool setFromBrowser(uint32_t utcEpoch, int16_t timezoneOffsetMinutes) {
  if (timezoneOffsetMinutes < -720 || timezoneOffsetMinutes > 840) return false;
  const int64_t localEpoch = static_cast<int64_t>(utcEpoch) +
                             static_cast<int64_t>(timezoneOffsetMinutes) * 60;
  if (localEpoch < 946684800LL || localEpoch >= 4102444800LL) return false;
  return applyDateTime(DateTime(static_cast<uint32_t>(localEpoch)),
                       "web-synchronisation");
}

uint32_t timeChangeRevision() {
  if (clockMutex == nullptr) return changeRevision;
  xSemaphoreTake(clockMutex, portMAX_DELAY);
  const uint32_t revision = changeRevision;
  xSemaphoreGive(clockMutex);
  return revision;
}

bool hasLastSet() {
  if (clockMutex == nullptr) return false;
  xSemaphoreTake(clockMutex, portMAX_DELAY);
  const bool exists = lastSetAvailable;
  xSemaphoreGive(clockMutex);
  return exists;
}

DateTime lastSetTime() {
  if (clockMutex == nullptr) return lastSet;
  xSemaphoreTake(clockMutex, portMAX_DELAY);
  const DateTime value = lastSet;
  xSemaphoreGive(clockMutex);
  return value;
}

void lastSetSource(char* output, size_t capacity) {
  if (capacity == 0) return;
  if (clockMutex == nullptr) {
    output[0] = '\0';
    return;
  }
  xSemaphoreTake(clockMutex, portMAX_DELAY);
  strlcpy(output, lastSource, capacity);
  xSemaphoreGive(clockMutex);
}
}  // namespace RtcClock
