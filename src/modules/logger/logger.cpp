#include "logger.h"

#include <Arduino.h>
#include <RTClib.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include "../../../config/settings.h"
#include "../rtc_clock/rtc_clock.h"

namespace {
constexpr size_t entryCount = Settings::Logger::entryCount;
constexpr size_t entrySize = Settings::Logger::entrySize;
char entries[entryCount][entrySize];
size_t nextEntry = 0;
size_t usedEntries = 0;
SemaphoreHandle_t loggerMutex = nullptr;

void appendEntry(const char* category, const char* message) {
  if (loggerMutex == nullptr) loggerMutex = xSemaphoreCreateMutex();
  if (loggerMutex == nullptr) return;
  char stamp[24] = "RTC?";
  if (RtcClock::isAvailable()) {
    const DateTime now = RtcClock::now();
    snprintf(stamp, sizeof(stamp), "%04d-%02d-%02d %02d:%02d:%02d",
             now.year(), now.month(), now.day(), now.hour(), now.minute(),
             now.second());
  }
  xSemaphoreTake(loggerMutex, portMAX_DELAY);
  snprintf(entries[nextEntry], entrySize, "%s|%s|%s", stamp, category, message);
  nextEntry = (nextEntry + 1) % entryCount;
  if (usedEntries < entryCount) ++usedEntries;
  xSemaphoreGive(loggerMutex);
}
}  // namespace

namespace Logger {
void begin() {
  if (loggerMutex == nullptr) loggerMutex = xSemaphoreCreateMutex();
}

void bell(uint8_t section, const char* source, const char* label) {
  char message[entrySize];
  snprintf(message, sizeof(message), "section=%u source=%s label=%s",
           section + 1, source, label == nullptr ? "Manuelle" : label);
  appendEntry("sonnerie", message);
}

void modeChange(const char* mode, const char* source, uint8_t sectionMask) {
  char message[entrySize];
  snprintf(message, sizeof(message), "mode=%s source=%s sections=%02X",
           mode, source, sectionMask);
  appendEntry("mode", message);
}

void add(const char* category, const char* message) {
  appendEntry(category, message);
}

size_t count() {
  if (loggerMutex == nullptr) return 0;
  xSemaphoreTake(loggerMutex, portMAX_DELAY);
  const size_t count = usedEntries;
  xSemaphoreGive(loggerMutex);
  return count;
}

bool read(size_t index, char* output, size_t capacity) {
  if (loggerMutex == nullptr || output == nullptr || capacity == 0) {
    return false;
  }
  xSemaphoreTake(loggerMutex, portMAX_DELAY);
  if (index >= usedEntries) {
    xSemaphoreGive(loggerMutex);
    return false;
  }
  const size_t ringIndex =
      usedEntries < entryCount ? index : (nextEntry + index) % entryCount;
  strlcpy(output, entries[ringIndex], capacity);
  xSemaphoreGive(loggerMutex);
  return true;
}

void clear() {
  if (loggerMutex == nullptr) return;
  xSemaphoreTake(loggerMutex, portMAX_DELAY);
  nextEntry = 0;
  usedEntries = 0;
  xSemaphoreGive(loggerMutex);
}
}  // namespace Logger
