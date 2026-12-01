#include "logger.h"

#include <Arduino.h>
#include <RTClib.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include "../rtc_clock/rtc_clock.h"

namespace {
constexpr size_t entryCount = 64;
constexpr size_t entrySize = 180;
char entries[entryCount][entrySize];
size_t nextEntry = 0;
size_t usedEntries = 0;
SemaphoreHandle_t loggerMutex = nullptr;

void appendEntry(const char* category, const char* message) {
  if (loggerMutex == nullptr) loggerMutex = xSemaphoreCreateMutex();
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

size_t count() { return usedEntries; }

bool read(size_t index, char* output, size_t capacity) {
  if (index >= usedEntries) return false;
  size_t ringIndex =
      usedEntries < entryCount ? index : (nextEntry + index) % entryCount;
  xSemaphoreTake(loggerMutex, portMAX_DELAY);
  strlcpy(output, entries[ringIndex], capacity);
  xSemaphoreGive(loggerMutex);
  return true;
}
}  // namespace Logger
