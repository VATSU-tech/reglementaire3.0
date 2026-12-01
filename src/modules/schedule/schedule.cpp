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
  const uint8_t month = static_cast<uint8_t>((value[5] - '0') * 10 + value[6] - '0');
  const uint8_t day = static_cast<uint8_t>((value[8] - '0') * 10 + value[9] - '0');
  return month >= 1 && month <= 12 && day >= 1 && day <= 31;
}

uint16_t minuteOfDay(const char* time) {
  return static_cast<uint16_t>((time[0] - '0') * 600 + (time[1] - '0') * 60 +
                               (time[3] - '0') * 10 + time[4] - '0');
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

bool validProfileId(const char* profileId) {
  for (size_t index = 0; profileId[index] != '\0'; ++index) {
    const char character = profileId[index];
    if (!((character >= 'a' && character <= 'z') ||
          (character >= '0' && character <= '9') || character == '-')) {
      return false;
    }
  }
  return profileId[0] != '\0' && profileId[0] != '-' &&
         profileId[strlen(profileId) - 1] != '-';
}

bool profileIndex(const Schedule::Snapshot& snapshot, uint8_t section,
                  const char* profileId, uint8_t& foundIndex) {
  for (uint8_t index = 0; index < snapshot.profileCount; ++index) {
    const Schedule::Profile& profile = snapshot.profiles[index];
    if (profile.section == section && strcmp(profile.id, profileId) == 0) {
      foundIndex = index;
      return true;
    }
  }
  return false;
}

void addDefaultProfile(Schedule::Snapshot& snapshot, uint8_t section) {
  if (snapshot.profileCount >= Schedule::maxProfiles) return;
  Schedule::Profile& profile = snapshot.profiles[snapshot.profileCount++];
  profile.section = section;
  snprintf(profile.id, sizeof(profile.id), "normal");
  snprintf(profile.name, sizeof(profile.name), "Normal");
}

void addProfileIfMissing(Schedule::Snapshot& snapshot, uint8_t section,
                        const char* profileId) {
  if (strnlen(profileId, Schedule::profileLength) == 0 ||
      strnlen(profileId, Schedule::profileLength) >= Schedule::profileLength ||
      Schedule::profileExists(snapshot, section, profileId) ||
      snapshot.profileCount >= Schedule::maxProfiles) {
    return;
  }
  Schedule::Profile& profile = snapshot.profiles[snapshot.profileCount++];
  profile.section = section;
  snprintf(profile.id, sizeof(profile.id), "%s", profileId);
  snprintf(profile.name, sizeof(profile.name), "%s", profileId);
}

bool hasProfileForSection(const Schedule::Snapshot& snapshot, uint8_t section) {
  for (uint8_t index = 0; index < snapshot.profileCount; ++index) {
    if (snapshot.profiles[index].section == section) return true;
  }
  return false;
}
}  // namespace

namespace Schedule {
void begin() {
  if (scheduleMutex == nullptr) scheduleMutex = xSemaphoreCreateMutex();
  for (uint8_t index = 0; index < sectionCount; ++index) {
    current.modes[index].mode = Mode::Normal;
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
      candidate.profileCount > maxProfiles) {
    result = Validation::TooManyItems;
    return false;
  }

  const bool legacyProfiles = candidate.profileCount == 0;
  for (uint8_t section = 0; section < sectionCount; ++section) {
    if (!hasProfileForSection(candidate, section)) addDefaultProfile(candidate, section);
  }
  if (legacyProfiles) {
    for (uint8_t index = 0; index < candidate.eventCount; ++index) {
      addProfileIfMissing(candidate, candidate.events[index].section,
                          candidate.events[index].profile);
    }
    for (uint8_t section = 0; section < sectionCount; ++section) {
      if (candidate.modes[section].mode == Mode::Special) {
        addProfileIfMissing(candidate, section,
                            candidate.modes[section].profile);
      }
    }
  }
  if (candidate.profileCount > maxProfiles) {
    result = Validation::TooManyItems;
    return false;
  }

  for (uint8_t index = 0; index < candidate.profileCount; ++index) {
    const Profile& profile = candidate.profiles[index];
    if (profile.section >= sectionCount ||
        strnlen(profile.id, sizeof(profile.id)) == 0 ||
        strnlen(profile.id, sizeof(profile.id)) >= sizeof(profile.id) ||
        !validProfileId(profile.id) ||
        strnlen(profile.name, sizeof(profile.name)) == 0 ||
        strnlen(profile.name, sizeof(profile.name)) >= sizeof(profile.name) ||
        isBlank(profile.name) ||
        utf8CharacterCount(profile.name, sizeof(profile.name)) >
            labelMaxCharacters) {
      result = Validation::InvalidProfile;
      return false;
    }
    for (uint8_t previous = 0; previous < index; ++previous) {
      if (candidate.profiles[previous].section == profile.section &&
          strcmp(candidate.profiles[previous].id, profile.id) == 0) {
        result = Validation::InvalidProfile;
        return false;
      }
    }
  }

  for (uint8_t section = 0; section < sectionCount; ++section) {
    uint8_t firstProfileIndex = 0;
    while (firstProfileIndex < candidate.profileCount &&
           candidate.profiles[firstProfileIndex].section != section) {
      ++firstProfileIndex;
    }
    if (firstProfileIndex >= candidate.profileCount) {
      result = Validation::InvalidProfile;
      return false;
    }
    for (uint8_t weekday = 0; weekday < 7; ++weekday) {
      char* assignedProfile = candidate.dayProfiles[section][weekday];
      if (strnlen(assignedProfile, profileLength) == 0) {
        strlcpy(assignedProfile, candidate.profiles[firstProfileIndex].id,
                profileLength);
      }
      uint8_t assignedIndex = 0;
      if (!profileIndex(candidate, section, assignedProfile, assignedIndex)) {
        result = Validation::ProfileInUse;
        return false;
      }
    }
  }

  for (uint8_t i = 0; i < candidate.eventCount; ++i) {
    Event& event = candidate.events[i];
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
    uint8_t eventProfileIndex = 0;
    if (!profileIndex(candidate, event.section, event.profile,
                      eventProfileIndex)) {
      result = Validation::ProfileInUse;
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
    if (candidate.modes[i].mode == Mode::Special) {
      uint8_t activeProfileIndex = 0;
      if (!profileIndex(candidate, i, candidate.modes[i].profile,
                        activeProfileIndex)) {
        result = Validation::ProfileInUse;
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
    case Validation::TooManyItems: return "Trop d'evenements ou d'exceptions";
    case Validation::InvalidSection: return "Section invalide";
    case Validation::InvalidTime: return "Heure attendue au format HH:MM";
    case Validation::InvalidDate: return "Date attendue au format AAAA-MM-JJ";
    case Validation::InvalidPattern: return "Motif de sonnerie invalide";
    case Validation::Overlap: return "Deux sonneries se chevauchent";
    case Validation::InvalidMode: return "Mode invalide";
    case Validation::InvalidProfile: return "Profil invalide";
    case Validation::ProfileInUse: return "Profil utilise par des sonneries, un jour ou un mode actif";
    case Validation::InvalidLabel: return "Le libelle ne doit pas depasser 24 caracteres";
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

const char* profileForDay(const Snapshot& snapshot, uint8_t section,
                          uint8_t rtcDayOfWeek) {
  if (section >= sectionCount) return "";
  const uint8_t weekday = static_cast<uint8_t>((rtcDayOfWeek + 6U) % 7U);
  return snapshot.dayProfiles[section][weekday];
}

bool profileExists(const Snapshot& snapshot, uint8_t section,
                   const char* profileId) {
  uint8_t index = 0;
  return profileIndex(snapshot, section, profileId, index);
}
}  // namespace Schedule
