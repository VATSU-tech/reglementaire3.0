#include "schedule.h"

#include <cstring>
#include <stdio.h>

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
  const uint8_t month =
      static_cast<uint8_t>((value[5] - '0') * 10 + value[6] - '0');
  const uint8_t day =
      static_cast<uint8_t>((value[8] - '0') * 10 + value[9] - '0');
  const uint16_t year = static_cast<uint16_t>(
      (value[0] - '0') * 1000 + (value[1] - '0') * 100 +
      (value[2] - '0') * 10 + value[3] - '0');
  if (month < 1 || month > 12 || day < 1) return false;
  const uint8_t monthDays[] = {31, 28, 31, 30, 31, 30,
                               31, 31, 30, 31, 30, 31};
  uint8_t maxDay = monthDays[month - 1];
  if (month == 2 && year % 4 == 0 &&
      (year % 100 != 0 || year % 400 == 0)) {
    maxDay = 29;
  }
  return day <= maxDay;
}

size_t utf8CharacterCount(const char* text, size_t capacity) {
  size_t count = 0;
  for (size_t index = 0; index < capacity && text[index] != '\0'; ++index) {
    if ((static_cast<uint8_t>(text[index]) & 0xC0U) != 0x80U) ++count;
  }
  return count;
}

bool isBlank(const char* text) {
  for (size_t index = 0; text[index] != '\0'; ++index) {
    if (text[index] != ' ' && text[index] != '\t' &&
        text[index] != '\r' && text[index] != '\n') {
      return false;
    }
  }
  return true;
}

bool validModeId(const char* modeId) {
  for (size_t index = 0; modeId[index] != '\0'; ++index) {
    const char character = modeId[index];
    if (!((character >= 'a' && character <= 'z') ||
          (character >= '0' && character <= '9') || character == '-')) {
      return false;
    }
  }
  return modeId[0] != '\0' && modeId[0] != '-' &&
         modeId[strlen(modeId) - 1] != '-';
}

bool modeIndex(const Schedule::Snapshot& snapshot, uint8_t section,
               const char* modeId, uint8_t& foundIndex) {
  for (uint8_t index = 0; index < snapshot.modeCount; ++index) {
    const Schedule::ScheduleMode& mode = snapshot.scheduleModes[index];
    if (mode.section == section && strcmp(mode.id, modeId) == 0) {
      foundIndex = index;
      return true;
    }
  }
  return false;
}

void addDefaultMode(Schedule::Snapshot& snapshot, uint8_t section) {
  if (snapshot.modeCount >= Schedule::maxModes) return;
  Schedule::ScheduleMode& mode = snapshot.scheduleModes[snapshot.modeCount++];
  mode.section = section;
  snprintf(mode.id, sizeof(mode.id), "normal");
  snprintf(mode.name, sizeof(mode.name), "Normal");
}

void addModeIfMissing(Schedule::Snapshot& snapshot, uint8_t section,
                      const char* modeId) {
  if (strnlen(modeId, Schedule::modeIdLength) == 0 ||
      strnlen(modeId, Schedule::modeIdLength) >= Schedule::modeIdLength ||
      Schedule::scheduleModeExists(snapshot, section, modeId) ||
      snapshot.modeCount >= Schedule::maxModes) {
    return;
  }
  Schedule::ScheduleMode& mode = snapshot.scheduleModes[snapshot.modeCount++];
  mode.section = section;
  snprintf(mode.id, sizeof(mode.id), "%s", modeId);
  snprintf(mode.name, sizeof(mode.name), "%s", modeId);
}

bool hasModeForSection(const Schedule::Snapshot& snapshot, uint8_t section) {
  for (uint8_t index = 0; index < snapshot.modeCount; ++index) {
    if (snapshot.scheduleModes[index].section == section) return true;
  }
  return false;
}
}  // namespace

namespace Schedule {
void begin() {
  if (scheduleMutex == nullptr) scheduleMutex = xSemaphoreCreateMutex();
  current = {};
  current.modeCount = sectionCount;
  for (uint8_t index = 0; index < sectionCount; ++index) {
    ScheduleMode& mode = current.scheduleModes[index];
    mode.section = index;
    strlcpy(mode.id, "normal", sizeof(mode.id));
    strlcpy(mode.name, "Normal", sizeof(mode.name));
    for (uint8_t weekday = 0; weekday < 7; ++weekday) {
      strlcpy(current.dayModes[index][weekday], "normal",
              sizeof(current.dayModes[index][weekday]));
    }
    current.modes[index].mode = Mode::Normal;
    strlcpy(current.modes[index].modeId, "normal",
            sizeof(current.modes[index].modeId));
  }
}

void getSnapshot(Snapshot& output) {
  if (scheduleMutex == nullptr) {
    output = current;
    return;
  }
  xSemaphoreTake(scheduleMutex, portMAX_DELAY);
  output = current;
  xSemaphoreGive(scheduleMutex);
}

void getModes(SectionMode output[sectionCount]) {
  if (scheduleMutex == nullptr) {
    for (uint8_t index = 0; index < sectionCount; ++index) {
      output[index] = current.modes[index];
    }
    return;
  }
  xSemaphoreTake(scheduleMutex, portMAX_DELAY);
  for (uint8_t index = 0; index < sectionCount; ++index) {
    output[index] = current.modes[index];
  }
  xSemaphoreGive(scheduleMutex);
}

bool replaceSchedule(Snapshot& candidate, Validation& result) {
  if (candidate.eventCount > maxEvents ||
      candidate.exceptionCount > maxExceptions ||
      candidate.modeCount > maxModes) {
    result = Validation::TooManyItems;
    return false;
  }

  const bool legacyModes = candidate.modeCount == 0;
  for (uint8_t section = 0; section < sectionCount; ++section) {
    if (!hasModeForSection(candidate, section)) addDefaultMode(candidate, section);
  }
  if (legacyModes) {
    for (uint8_t index = 0; index < candidate.eventCount; ++index) {
      addModeIfMissing(candidate, candidate.events[index].section,
                       candidate.events[index].modeId);
    }
    for (uint8_t section = 0; section < sectionCount; ++section) {
      if (candidate.modes[section].mode == Mode::Custom) {
        addModeIfMissing(candidate, section, candidate.modes[section].modeId);
      }
    }
  }
  if (candidate.modeCount > maxModes) {
    result = Validation::TooManyItems;
    return false;
  }

  for (uint8_t index = 0; index < candidate.modeCount; ++index) {
    const ScheduleMode& mode = candidate.scheduleModes[index];
    if (mode.section >= sectionCount ||
        strnlen(mode.id, sizeof(mode.id)) == 0 ||
        strnlen(mode.id, sizeof(mode.id)) >= sizeof(mode.id) ||
        !validModeId(mode.id) ||
        strnlen(mode.name, sizeof(mode.name)) == 0 ||
        strnlen(mode.name, sizeof(mode.name)) >= sizeof(mode.name) ||
        isBlank(mode.name) ||
        utf8CharacterCount(mode.name, sizeof(mode.name)) >
            labelMaxCharacters) {
      result = Validation::InvalidModeDefinition;
      return false;
    }
    for (uint8_t previous = 0; previous < index; ++previous) {
      if (candidate.scheduleModes[previous].section == mode.section &&
          strcmp(candidate.scheduleModes[previous].id, mode.id) == 0) {
        result = Validation::InvalidModeDefinition;
        return false;
      }
    }
  }

  for (uint8_t section = 0; section < sectionCount; ++section) {
    uint8_t firstModeIndex = 0;
    while (firstModeIndex < candidate.modeCount &&
           candidate.scheduleModes[firstModeIndex].section != section) {
      ++firstModeIndex;
    }
    if (firstModeIndex >= candidate.modeCount) {
      result = Validation::InvalidModeDefinition;
      return false;
    }
    for (uint8_t weekday = 0; weekday < 7; ++weekday) {
      char* assignedMode = candidate.dayModes[section][weekday];
      if (strnlen(assignedMode, modeIdLength) == 0) {
        strlcpy(assignedMode, candidate.scheduleModes[firstModeIndex].id,
                modeIdLength);
      }
      uint8_t assignedIndex = 0;
      if (!modeIndex(candidate, section, assignedMode, assignedIndex)) {
        result = Validation::ScheduleModeInUse;
        return false;
      }
    }
  }

  for (uint8_t index = 0; index < candidate.eventCount; ++index) {
    Event& event = candidate.events[index];
    if (event.section >= sectionCount) {
      result = Validation::InvalidSection;
      return false;
    }
    if (!validTime(event.time)) {
      result = Validation::InvalidTime;
      return false;
    }
    const size_t labelSize = strnlen(event.label, sizeof(event.label));
    if (labelSize == 0 || isBlank(event.label)) {
      snprintf(event.label, sizeof(event.label), "Sonnerie %s", event.time);
    } else if (labelSize >= sizeof(event.label) ||
               utf8CharacterCount(event.label, sizeof(event.label)) >
                   labelMaxCharacters) {
      result = Validation::InvalidLabel;
      return false;
    }
    if (event.pattern > BellPattern::Double) {
      result = Validation::InvalidPattern;
      return false;
    }
    uint8_t eventModeIndex = 0;
    if (!modeIndex(candidate, event.section, event.modeId, eventModeIndex)) {
      result = Validation::ScheduleModeInUse;
      return false;
    }
    for (uint8_t previous = 0; previous < index; ++previous) {
      const Event& other = candidate.events[previous];
      if (event.enabled && other.enabled && event.section == other.section &&
          strcmp(event.modeId, other.modeId) == 0 &&
          event.time[0] == other.time[0] && event.time[1] == other.time[1] &&
          event.time[3] == other.time[3] && event.time[4] == other.time[4] &&
          (event.daysMask & other.daysMask) != 0) {
        result = Validation::Overlap;
        return false;
      }
    }
  }

  for (uint8_t index = 0; index < candidate.exceptionCount; ++index) {
    const Exception& exception = candidate.exceptions[index];
    if (!validDate(exception.date) ||
        (exception.section != allSections &&
         exception.section >= sectionCount)) {
      result = Validation::InvalidDate;
      return false;
    }
    if (exception.enabled && !exception.silent) {
      bool validMode = true;
      if (exception.section == allSections) {
        for (uint8_t section = 0; section < sectionCount; ++section) {
          uint8_t foundIndex = 0;
          validMode = validMode &&
                      modeIndex(candidate, section, exception.modeId,
                                foundIndex);
        }
      } else {
        uint8_t foundIndex = 0;
        validMode = modeIndex(candidate, exception.section,
                              exception.modeId, foundIndex);
      }
      if (!validMode) {
        result = Validation::ScheduleModeInUse;
        return false;
      }
    }
    for (uint8_t previous = 0; previous < index; ++previous) {
      const Exception& other = candidate.exceptions[previous];
      if (other.enabled && exception.enabled &&
          strcmp(other.date, exception.date) == 0 &&
          (other.section == exception.section ||
           other.section == allSections ||
           exception.section == allSections)) {
        result = Validation::InvalidDate;
        return false;
      }
    }
  }

  for (uint8_t section = 0; section < sectionCount; ++section) {
    if (candidate.modes[section].mode > Mode::Manual) {
      result = Validation::InvalidMode;
      return false;
    }
    if (candidate.modes[section].mode == Mode::Custom) {
      uint8_t activeModeIndex = 0;
      if (!modeIndex(candidate, section, candidate.modes[section].modeId,
                     activeModeIndex)) {
        result = Validation::ScheduleModeInUse;
        return false;
      }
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
    case Validation::TooManyItems: return "Trop de sonneries, modes ou exceptions";
    case Validation::InvalidSection: return "Institution invalide";
    case Validation::InvalidTime: return "Heure attendue au format HH:MM";
    case Validation::InvalidDate: return "Date attendue au format AAAA-MM-JJ";
    case Validation::InvalidPattern: return "Motif de sonnerie invalide";
    case Validation::Overlap: return "Deux sonneries se chevauchent";
    case Validation::InvalidMode: return "Mode actif invalide";
    case Validation::InvalidModeDefinition: return "Mode horaire invalide";
    case Validation::ScheduleModeInUse: return "Mode horaire introuvable ou encore utilise";
    case Validation::InvalidLabel: return "Le nom de sonnerie ne doit pas depasser 24 caracteres";
  }
  return "Erreur de validation";
}

const char* modeName(Mode mode) {
  switch (mode) {
    case Mode::Normal: return "normal";
    case Mode::Custom: return "custom";
    case Mode::Silence: return "silence";
    case Mode::Manual: return "manuel";
  }
  return "normal";
}

bool parseMode(const char* text, Mode& mode) {
  if (strcmp(text, "normal") == 0) mode = Mode::Normal;
  else if (strcmp(text, "custom") == 0 || strcmp(text, "special") == 0) {
    mode = Mode::Custom;
  } else if (strcmp(text, "silence") == 0) mode = Mode::Silence;
  else if (strcmp(text, "manuel") == 0) mode = Mode::Manual;
  else return false;
  return true;
}

const char* modeForDay(const Snapshot& snapshot, uint8_t section,
                       uint8_t rtcDayOfWeek) {
  if (section >= sectionCount) return "";
  const uint8_t weekday = static_cast<uint8_t>((rtcDayOfWeek + 6U) % 7U);
  return snapshot.dayModes[section][weekday];
}

bool scheduleModeExists(const Snapshot& snapshot, uint8_t section,
                        const char* modeId) {
  uint8_t index = 0;
  return modeIndex(snapshot, section, modeId, index);
}
}  // namespace Schedule
