#include "storage.h"

#include <ArduinoJson.h>
#include <LittleFS.h>
#include <cstring>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "../../../config/settings.h"

namespace {
constexpr char primaryPath[] = "/planning.json";
constexpr char backupPath[] = "/planning.bak";
constexpr size_t jsonCapacity = Settings::Planning::jsonCapacityBytes;
bool filesystemReady = false;

void addLegacyScheduleMode(Schedule::Snapshot& snapshot, uint8_t section,
                           const char* modeId) {
  if (section >= Schedule::sectionCount || modeId[0] == '\0' ||
      Schedule::scheduleModeExists(snapshot, section, modeId) ||
      snapshot.modeCount >= Schedule::maxModes) {
    return;
  }
  Schedule::ScheduleMode& mode = snapshot.scheduleModes[snapshot.modeCount++];
  mode.section = section;
  strlcpy(mode.id, modeId, sizeof(mode.id));
  snprintf(mode.name, sizeof(mode.name), "%s", modeId);
  if (strcmp(modeId, "normal") == 0) {
    strlcpy(mode.name, "Normal", sizeof(mode.name));
  }
}

class Crc32Print : public Print {
 public:
  size_t write(uint8_t value) override {
    crc_ ^= value;
    for (uint8_t bit = 0; bit < 8; ++bit) {
      crc_ = (crc_ >> 1) ^ (0xEDB88320UL & (0UL - (crc_ & 1UL)));
    }
    ++length_;
    return 1;
  }

  uint32_t value() const { return ~crc_; }
  size_t length() const { return length_; }

 private:
  uint32_t crc_ = 0xFFFFFFFFUL;
  size_t length_ = 0;
};

bool readFile(const char* path, Schedule::Snapshot& snapshot) {
  File file = LittleFS.open(path, "r");
  if (!file || file.size() > jsonCapacity) return false;
  JsonDocument document;
  const DeserializationError error = deserializeJson(document, file);
  file.close();
  if (error || document["crc"].isNull()) return false;

  const uint32_t storedCrc = document["crc"].as<uint32_t>();
  document.remove("crc");
  Crc32Print checksum;
  serializeJson(document, checksum);
  if (checksum.length() == 0 || checksum.length() > jsonCapacity ||
      checksum.value() != storedCrc) {
    return false;
  }

  snapshot = {};
  JsonArrayConst events = document["events"].as<JsonArrayConst>();
  if (events.size() > Schedule::maxEvents) return false;
  snapshot.eventCount = static_cast<uint8_t>(events.size());
  uint8_t index = 0;
  for (JsonObjectConst item : events) {
    Schedule::Event& event = snapshot.events[index++];
    event.enabled = item["enabled"] | false;
    event.section = item["section"] | 0;
    event.daysMask = item["days"] | 0;
    const char* time = item["time"] | "";
    const char* label = item["label"] | "";
    const char* modeId = item["modeId"] | item["profile"] | "normal";
    if (strlen(time) >= sizeof(event.time) ||
        strlen(label) >= sizeof(event.label) ||
        strlen(modeId) >= sizeof(event.modeId)) return false;
    strlcpy(event.time, time, sizeof(event.time));
    strlcpy(event.label, label, sizeof(event.label));
    strlcpy(event.modeId, modeId, sizeof(event.modeId));
    event.pattern = static_cast<Schedule::BellPattern>(
        item["pattern"] | static_cast<uint8_t>(Schedule::BellPattern::Short));
  }

  JsonArrayConst exceptions = document["exceptions"].as<JsonArrayConst>();
  if (exceptions.size() > Schedule::maxExceptions) return false;
  snapshot.exceptionCount = static_cast<uint8_t>(exceptions.size());
  index = 0;
  for (JsonObjectConst item : exceptions) {
    Schedule::Exception& exception = snapshot.exceptions[index++];
    exception.enabled = item["enabled"] | false;
    exception.section = item["section"] | Schedule::allSections;
    exception.silent = item["silent"] | false;
    const char* date = item["date"] | "";
    const char* modeId = item["modeId"] | item["profile"] | "normal";
    if (strlen(date) >= sizeof(exception.date) ||
        strlen(modeId) >= sizeof(exception.modeId)) return false;
    strlcpy(exception.date, date, sizeof(exception.date));
    strlcpy(exception.modeId, modeId, sizeof(exception.modeId));
  }

  // Les anciennes sauvegardes utilisaient les cles de profils.
  const bool legacyModeFormat =
      !document["scheduleModes"].is<JsonArrayConst>();
  JsonArrayConst scheduleModes = !legacyModeFormat
      ? document["scheduleModes"].as<JsonArrayConst>()
      : document["profiles"].as<JsonArrayConst>();
  if (scheduleModes.size() > Schedule::maxModes) return false;
  snapshot.modeCount = static_cast<uint8_t>(scheduleModes.size());
  index = 0;
  for (JsonObjectConst item : scheduleModes) {
    Schedule::ScheduleMode& mode = snapshot.scheduleModes[index++];
    mode.section = item["section"] | 0;
    const char* id = item["id"] | "";
    const char* name = item["name"] | "";
    if (strlen(id) >= sizeof(mode.id) ||
        strlen(name) >= sizeof(mode.name)) return false;
    strlcpy(mode.id, id, sizeof(mode.id));
    strlcpy(mode.name, name, sizeof(mode.name));
  }

  JsonArrayConst dayModes = document["dayModes"].is<JsonArrayConst>()
      ? document["dayModes"].as<JsonArrayConst>()
      : document["dayProfiles"].as<JsonArrayConst>();
  if (dayModes.size() > Schedule::sectionCount * 7) return false;
  for (JsonObjectConst item : dayModes) {
    const uint8_t section = item["section"] | Schedule::sectionCount;
    const uint8_t weekday = item["weekday"] | 7;
    const char* modeId = item["modeId"] | item["profile"] | "";
    if (section >= Schedule::sectionCount || weekday >= 7 ||
        strlen(modeId) >= sizeof(snapshot.dayModes[section][weekday])) {
      return false;
    }
    strlcpy(snapshot.dayModes[section][weekday], modeId,
            sizeof(snapshot.dayModes[section][weekday]));
  }

  JsonArrayConst modes = document["modes"].as<JsonArrayConst>();
  if (modes.size() != Schedule::sectionCount) return false;
  index = 0;
  for (JsonObjectConst item : modes) {
    Schedule::Mode mode;
    const char* modeText = item["mode"] | "normal";
    if (!Schedule::parseMode(modeText, mode)) return false;
    snapshot.modes[index].mode = mode;
    snapshot.modes[index].expiresAt = item["expiresAt"] | 0UL;
    const char* modeId = item["modeId"] | item["profile"] | "normal";
    if (strlen(modeId) >= sizeof(snapshot.modes[index].modeId)) return false;
    strlcpy(snapshot.modes[index].modeId, modeId,
            sizeof(snapshot.modes[index].modeId));
    ++index;
  }
  if (legacyModeFormat) {
    for (uint8_t eventIndex = 0; eventIndex < snapshot.eventCount; ++eventIndex) {
      const Schedule::Event& event = snapshot.events[eventIndex];
      addLegacyScheduleMode(snapshot, event.section, event.modeId);
    }
    for (uint8_t section = 0; section < Schedule::sectionCount; ++section) {
      if (snapshot.modes[section].mode == Schedule::Mode::Custom) {
        addLegacyScheduleMode(snapshot, section,
                              snapshot.modes[section].modeId);
      }
    }
  }
  Schedule::Validation validation;
  if (!Schedule::replaceSchedule(snapshot, validation)) return false;
  return true;
}
}  // namespace

namespace Storage {
bool begin() {
  filesystemReady = LittleFS.begin(false);
  return filesystemReady;
}

bool load(Schedule::Snapshot& snapshot) {
  if (!filesystemReady) return false;
  if (!LittleFS.exists(primaryPath) && !LittleFS.exists(backupPath)) {
    Schedule::getSnapshot(snapshot);
    Schedule::Validation validation;
    return Schedule::replaceSchedule(snapshot, validation);
  }
  if (readFile(primaryPath, snapshot)) return true;
  return readFile(backupPath, snapshot);
}

bool save(const Schedule::Snapshot& snapshot) {
  if (!filesystemReady) return false;
  JsonDocument document;
  JsonArray events = document.createNestedArray("events");
  for (uint8_t index = 0; index < snapshot.eventCount; ++index) {
    const Schedule::Event& event = snapshot.events[index];
    JsonObject item = events.createNestedObject();
    item["enabled"] = event.enabled;
    item["section"] = event.section;
    item["days"] = event.daysMask;
    item["time"] = event.time;
    item["label"] = event.label;
    item["modeId"] = event.modeId;
    item["pattern"] = static_cast<uint8_t>(event.pattern);
  }
  JsonArray exceptions = document.createNestedArray("exceptions");
  for (uint8_t index = 0; index < snapshot.exceptionCount; ++index) {
    const Schedule::Exception& exception = snapshot.exceptions[index];
    JsonObject item = exceptions.createNestedObject();
    item["enabled"] = exception.enabled;
    item["section"] = exception.section;
    item["date"] = exception.date;
    item["modeId"] = exception.modeId;
    item["silent"] = exception.silent;
  }
  JsonArray scheduleModes = document.createNestedArray("scheduleModes");
  for (uint8_t index = 0; index < snapshot.modeCount; ++index) {
    const Schedule::ScheduleMode& mode = snapshot.scheduleModes[index];
    JsonObject item = scheduleModes.createNestedObject();
    item["section"] = mode.section;
    item["id"] = mode.id;
    item["name"] = mode.name;
  }
  JsonArray dayModes = document.createNestedArray("dayModes");
  for (uint8_t section = 0; section < Schedule::sectionCount; ++section) {
    for (uint8_t weekday = 0; weekday < 7; ++weekday) {
      JsonObject item = dayModes.createNestedObject();
      item["section"] = section;
      item["weekday"] = weekday;
      item["modeId"] = snapshot.dayModes[section][weekday];
    }
  }
  JsonArray modes = document.createNestedArray("modes");
  for (uint8_t index = 0; index < Schedule::sectionCount; ++index) {
    JsonObject item = modes.createNestedObject();
    item["mode"] = Schedule::modeName(snapshot.modes[index].mode);
    item["modeId"] = snapshot.modes[index].modeId;
    item["expiresAt"] = snapshot.modes[index].expiresAt;
  }
  Crc32Print checksum;
  serializeJson(document, checksum);
  if (checksum.length() == 0 || checksum.length() > jsonCapacity) return false;
  document["crc"] = checksum.value();
  if (LittleFS.exists(primaryPath)) {
    LittleFS.remove(backupPath);
    if (!LittleFS.rename(primaryPath, backupPath)) return false;
  }
  File file = LittleFS.open(primaryPath, "w");
  if (!file) return false;
  const size_t written = serializeJson(document, file);
  file.flush();
  file.close();
  return written > 0;
}
}  // namespace Storage
