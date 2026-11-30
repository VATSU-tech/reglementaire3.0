#include "schedule.h"

#include <cstring>

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

namespace {
Schedule::Snapshot current = {};
SemaphoreHandle_t scheduleMutex = nullptr;

bool validTime(const char* value) {
  if (strlen(value) != 5 || value[2] != ':') return false;
  if (value[0] < '0' || value[0] > '2' || value[1] < '0' ||
      value[1] > '9' || value[3] < '0' || value[3] > '5' ||
      value[4] < '0' || value[4] > '9') {
    return false;
  }
  const uint8_t hour =
      static_cast<uint8_t>((value[0] - '0') * 10 + value[1] - '0');
  return hour < 24;
}

bool validDate(const char* value) {
  if (strlen(value) != 10 || value[4] != '-' || value[7] != '-') return false;
  for (uint8_t index = 0; index < 10; ++index) {
    if (index == 4 || index == 7) continue;
    if (value[index] < '0' || value[index] > '9') return false;
  }
  const uint8_t month = static_cast<uint8_t>((value[5] - '0') * 10 + value[6] - '0');
  const uint8_t day = static_cast<uint8_t>((value[8] - '0') * 10 + value[9] - '0');
  return month >= 1 && month <= 12 && day >= 1 && day <= 31;
}

uint16_t minuteOfDay(const char* time) {
  return static_cast<uint16_t>((time[0] - '0') * 600 + (time[1] - '0') * 60 +
                               (time[3] - '0') * 10 + time[4] - '0');
}
}  // namespace

namespace Schedule {
void begin() {
  if (scheduleMutex == nullptr) scheduleMutex = xSemaphoreCreateMutex();
  for (uint8_t index = 0; index < sectionCount; ++index) {
    current.modes[index].mode = Mode::Normal;
  }
}

Snapshot getSnapshot() {
  Snapshot copy = {};
  if (scheduleMutex == nullptr) return current;
  xSemaphoreTake(scheduleMutex, portMAX_DELAY);
  copy = current;
  xSemaphoreGive(scheduleMutex);
  return copy;
}

bool replaceSchedule(const Snapshot& candidate, Validation& result) {
  if (candidate.eventCount > maxEvents ||
      candidate.exceptionCount > maxExceptions) {
    result = Validation::TooManyItems;
    return false;
  }
  for (uint8_t i = 0; i < candidate.eventCount; ++i) {
    const Event& event = candidate.events[i];
    if (event.section >= sectionCount) {
      result = Validation::InvalidSection;
      return false;
    }
    if (!validTime(event.time)) {
      result = Validation::InvalidTime;
      return false;
    }
    if (event.pattern > BellPattern::Double) {
      result = Validation::InvalidPattern;
      return false;
    }
    for (uint8_t j = 0; j < i; ++j) {
      const Event& other = candidate.events[j];
      if (event.enabled && other.enabled && event.section == other.section &&
          strcmp(event.profile, other.profile) == 0 &&
          event.time[0] == other.time[0] && event.time[1] == other.time[1] &&
          event.time[3] == other.time[3] && event.time[4] == other.time[4] &&
          (event.daysMask & other.daysMask) != 0) {
        result = Validation::Overlap;
        return false;
      }
    }
  }
  for (uint8_t i = 0; i < candidate.exceptionCount; ++i) {
    if (!validDate(candidate.exceptions[i].date)) {
      result = Validation::InvalidDate;
      return false;
    }
  }
  for (uint8_t i = 0; i < sectionCount; ++i) {
    if (candidate.modes[i].mode > Mode::Manual) {
      result = Validation::InvalidMode;
      return false;
    }
  }
  if (scheduleMutex == nullptr) begin();
  xSemaphoreTake(scheduleMutex, portMAX_DELAY);
  current = candidate;
  xSemaphoreGive(scheduleMutex);
  result = Validation::Ok;
  return true;
}

void setModes(const SectionMode modes[sectionCount]) {
  if (scheduleMutex == nullptr) begin();
  xSemaphoreTake(scheduleMutex, portMAX_DELAY);
  for (uint8_t index = 0; index < sectionCount; ++index) {
    current.modes[index] = modes[index];
  }
  xSemaphoreGive(scheduleMutex);
}

const char* validationMessage(Validation validation) {
  switch (validation) {
    case Validation::Ok: return "Valide";
    case Validation::TooManyItems: return "Trop d'evenements ou d'exceptions";
    case Validation::InvalidSection: return "Section invalide";
    case Validation::InvalidTime: return "Heure attendue au format HH:MM";
    case Validation::InvalidDate: return "Date attendue au format AAAA-MM-JJ";
    case Validation::InvalidPattern: return "Motif de sonnerie invalide";
    case Validation::Overlap: return "Deux sonneries se chevauchent";
    case Validation::InvalidMode: return "Mode invalide";
  }
  return "Erreur de validation";
}

const char* modeName(Mode mode) {
  switch (mode) {
    case Mode::Normal: return "normal";
    case Mode::Special: return "special";
    case Mode::Silence: return "silence";
    case Mode::Manual: return "manuel";
  }
  return "normal";
}

bool parseMode(const char* text, Mode& mode) {
  if (strcmp(text, "normal") == 0) mode = Mode::Normal;
  else if (strcmp(text, "special") == 0) mode = Mode::Special;
  else if (strcmp(text, "silence") == 0) mode = Mode::Silence;
  else if (strcmp(text, "manuel") == 0) mode = Mode::Manual;
  else return false;
  return true;
}
}  // namespace Schedule
