#include "storage.h"

#include <ArduinoJson.h>
#include <LittleFS.h>
#include <stddef.h>
#include <stdint.h>

namespace {
constexpr char primaryPath[] = "/planning.json";
constexpr char backupPath[] = "/planning.bak";
constexpr size_t jsonCapacity = 16384;
bool filesystemReady = false;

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

  Schedule::Snapshot loaded = {};
  JsonArrayConst events = document["events"].as<JsonArrayConst>();
  if (events.size() > Schedule::maxEvents) return false;
  loaded.eventCount = static_cast<uint8_t>(events.size());
  uint8_t index = 0;
  for (JsonObjectConst item : events) {
    Schedule::Event& event = loaded.events[index++];
    event.enabled = item["enabled"] | false;
    event.section = item["section"] | 0;
    event.daysMask = item["days"] | 0;
    const char* time = item["time"] | "";
    const char* profile = item["profile"] | "normal";
    if (strlen(time) >= sizeof(event.time) ||
        strlen(profile) >= sizeof(event.profile)) return false;
    strlcpy(event.time, time, sizeof(event.time));
    strlcpy(event.profile, profile, sizeof(event.profile));
    event.pattern = static_cast<Schedule::BellPattern>(
        item["pattern"] | static_cast<uint8_t>(Schedule::BellPattern::Short));
  }

  JsonArrayConst exceptions = document["exceptions"].as<JsonArrayConst>();
  if (exceptions.size() > Schedule::maxExceptions) return false;
  loaded.exceptionCount = static_cast<uint8_t>(exceptions.size());
  index = 0;
  for (JsonObjectConst item : exceptions) {
    Schedule::Exception& exception = loaded.exceptions[index++];
    exception.enabled = item["enabled"] | false;
    exception.silent = item["silent"] | false;
    const char* date = item["date"] | "";
    const char* profile = item["profile"] | "normal";
    if (strlen(date) >= sizeof(exception.date) ||
        strlen(profile) >= sizeof(exception.profile)) return false;
    strlcpy(exception.date, date, sizeof(exception.date));
    strlcpy(exception.profile, profile, sizeof(exception.profile));
  }

  JsonArrayConst modes = document["modes"].as<JsonArrayConst>();
  if (modes.size() != Schedule::sectionCount) return false;
  index = 0;
  for (JsonObjectConst item : modes) {
    Schedule::Mode mode;
    const char* modeText = item["mode"] | "normal";
    if (!Schedule::parseMode(modeText, mode)) return false;
    loaded.modes[index].mode = mode;
    loaded.modes[index].expiresAt = item["expiresAt"] | 0UL;
    const char* profile = item["profile"] | "normal";
    if (strlen(profile) >= sizeof(loaded.modes[index].profile)) return false;
    strlcpy(loaded.modes[index].profile, profile,
            sizeof(loaded.modes[index].profile));
    ++index;
  }
  Schedule::Validation validation;
  if (!Schedule::replaceSchedule(loaded, validation)) return false;
  snapshot = loaded;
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
    item["profile"] = event.profile;
    item["pattern"] = static_cast<uint8_t>(event.pattern);
  }
  JsonArray exceptions = document.createNestedArray("exceptions");
  for (uint8_t index = 0; index < snapshot.exceptionCount; ++index) {
    const Schedule::Exception& exception = snapshot.exceptions[index];
    JsonObject item = exceptions.createNestedObject();
    item["enabled"] = exception.enabled;
    item["date"] = exception.date;
    item["profile"] = exception.profile;
    item["silent"] = exception.silent;
  }
  JsonArray modes = document.createNestedArray("modes");
  for (uint8_t index = 0; index < Schedule::sectionCount; ++index) {
    JsonObject item = modes.createNestedObject();
    item["mode"] = Schedule::modeName(snapshot.modes[index].mode);
    item["profile"] = snapshot.modes[index].profile;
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
