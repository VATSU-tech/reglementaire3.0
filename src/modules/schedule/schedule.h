#pragma once

#include <stdint.h>

namespace Schedule {
constexpr uint8_t sectionCount = 3;
constexpr uint8_t maxEvents = 48;
constexpr uint8_t maxExceptions = 24;
constexpr uint8_t maxProfiles = 24;
constexpr uint8_t profileLength = 20;
constexpr uint8_t labelMaxCharacters = 24;
constexpr uint8_t labelLength = labelMaxCharacters * 2 + 1;

enum class Mode : uint8_t { Normal, Special, Silence, Manual };
enum class BellPattern : uint8_t { Long, Short, Double };

struct Event {
  bool enabled;
  uint8_t section;
  uint8_t daysMask;
  char time[6];
  char label[labelLength];
  char profile[profileLength];
  BellPattern pattern;
};

struct Exception {
  bool enabled;
  char date[11];
  char profile[profileLength];
  bool silent;
};

struct Profile {
  uint8_t section;
  char id[profileLength];
  char name[labelLength];
};

struct SectionMode {
  Mode mode;
  char profile[profileLength];
  uint32_t expiresAt;
};

struct Snapshot {
  uint8_t eventCount;
  Event events[maxEvents];
  uint8_t exceptionCount;
  Exception exceptions[maxExceptions];
  uint8_t profileCount;
  Profile profiles[maxProfiles];
  char dayProfiles[sectionCount][7][profileLength];
  SectionMode modes[sectionCount];
};

enum class Validation : uint8_t {
  Ok,
  TooManyItems,
  InvalidSection,
  InvalidTime,
  InvalidDate,
  InvalidLabel,
  InvalidPattern,
  Overlap,
  InvalidMode,
  InvalidProfile,
  ProfileInUse
};

void begin();
void getSnapshot(Snapshot& output);
void getModes(SectionMode output[sectionCount]);
bool replaceSchedule(Snapshot& candidate, Validation& result);
void setModes(const SectionMode modes[sectionCount]);
const char* validationMessage(Validation validation);
const char* modeName(Mode mode);
bool parseMode(const char* text, Mode& mode);
const char* profileForDay(const Snapshot& snapshot, uint8_t section,
                          uint8_t rtcDayOfWeek);
bool profileExists(const Snapshot& snapshot, uint8_t section,
                   const char* profileId);
}  // namespace Schedule
