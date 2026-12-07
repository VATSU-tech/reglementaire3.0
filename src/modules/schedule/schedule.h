#pragma once

#include <stdint.h>

#include "../../../config/settings.h"

namespace Schedule {
constexpr uint8_t sectionCount = 3;
constexpr uint8_t allSections = UINT8_MAX;
constexpr uint8_t maxEvents = Settings::Planning::maxEvents;
constexpr uint8_t maxExceptions = Settings::Planning::maxExceptions;
constexpr uint8_t maxModes = Settings::Planning::maxModes;
constexpr uint8_t modeIdLength = Settings::Planning::modeIdLength;
constexpr uint8_t labelMaxCharacters =
    Settings::Planning::labelMaxCharacters;
constexpr uint8_t labelLength = labelMaxCharacters * 2 + 1;

enum class Mode : uint8_t { Normal, Custom, Silence, Manual };
enum class BellPattern : uint8_t { Long, Short, Double };

struct Event {
  bool enabled;
  uint8_t section;
  uint8_t daysMask;
  char time[6];
  char label[labelLength];
  char modeId[modeIdLength];
  BellPattern pattern;
};

struct Exception {
  bool enabled;
  uint8_t section;
  char date[11];
  char modeId[modeIdLength];
  bool silent;
};

struct ScheduleMode {
  uint8_t section;
  char id[modeIdLength];
  char name[labelLength];
};

struct SectionMode {
  Mode mode;
  char modeId[modeIdLength];
  uint32_t expiresAt;
};

struct Snapshot {
  uint8_t eventCount;
  Event events[maxEvents];
  uint8_t exceptionCount;
  Exception exceptions[maxExceptions];
  uint8_t modeCount;
  ScheduleMode scheduleModes[maxModes];
  char dayModes[sectionCount][7][modeIdLength];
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
  InvalidModeDefinition,
  ScheduleModeInUse
};

void begin();
void getSnapshot(Snapshot& output);
void getModes(SectionMode output[sectionCount]);
bool replaceSchedule(Snapshot& candidate, Validation& result);
void setModes(const SectionMode modes[sectionCount]);
const char* validationMessage(Validation validation);
const char* modeName(Mode mode);
bool parseMode(const char* text, Mode& mode);
const char* modeForDay(const Snapshot& snapshot, uint8_t section,
                       uint8_t rtcDayOfWeek);
bool scheduleModeExists(const Snapshot& snapshot, uint8_t section,
                        const char* modeId);
}  // namespace Schedule
