#include "device_settings.h"

#include <Preferences.h>
#include <cstring>

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include "../../../config/settings.h"
#include "../logger/logger.h"

namespace {
constexpr char preferencesNamespace[] = "bellcfg";
constexpr char timingsKey[] = "timings";
constexpr uint32_t storedConfigMagic = 0x42454C4CUL;
constexpr uint16_t storedConfigVersion = 3;

struct StoredBellTimings {
  uint32_t magic;
  uint16_t version;
  uint16_t reserved;
  DeviceSettings::BellTimings timings;
};

struct StoredBellTimingsV1 {
  uint32_t magic;
  uint16_t version;
  uint16_t reserved;
  uint32_t shortRelayMs;
  uint32_t longRelayMs;
  uint32_t doublePulseMs;
  uint32_t doublePauseMs;
  uint32_t emergencyRelayMs;
  uint32_t manualCooldownMs;
};

struct StoredBellTimingsV2 {
  uint32_t magic;
  uint16_t version;
  uint16_t reserved;
  uint32_t shortRelayMs;
  uint32_t longRelayMs;
  uint32_t doublePulseMs;
  uint32_t doublePauseMs;
  uint32_t emergencyRelayMs;
  uint32_t manualCooldownMs;
  uint32_t toggleCommandMs;
  uint8_t toggleRelaySection;
};

static_assert(sizeof(StoredBellTimingsV1) == 32,
              "Le format NVS historique doit rester de taille fixe.");
static_assert(sizeof(StoredBellTimingsV2) == 40,
              "Le format NVS v2 doit rester de taille fixe.");
static_assert(sizeof(StoredBellTimings) == 40,
              "Le format NVS doit rester de taille fixe.");

constexpr DeviceSettings::BellTimings defaultTimings = {
    Settings::Bell::shortRelayMs,
    Settings::Bell::longRelayMs,
    Settings::Bell::doublePulseMs,
    Settings::Bell::doublePauseMs,
    Settings::Bell::emergencyRelayMs,
    Settings::Bell::manualCooldownMs,
    Settings::Bell::toggleCommandMs,
    Settings::Bell::toggleRelayMask,
    Settings::Bell::stopRelaySection};

constexpr DeviceSettings::BellTimingLimits timingLimits = {
    100, 10000, 100, 30000, 100, 5000, 50, 5000, 500, 30000, 250, 60000,
    50, 1000};

Preferences preferences;
SemaphoreHandle_t settingsMutex = nullptr;
DeviceSettings::BellTimings activeTimings = defaultTimings;
bool ready = false;

bool inRange(uint32_t value, uint32_t minimum, uint32_t maximum) {
  return value >= minimum && value <= maximum;
}

bool validate(const DeviceSettings::BellTimings& timings) {
  return inRange(timings.shortRelayMs, timingLimits.shortRelayMinMs,
                 timingLimits.shortRelayMaxMs) &&
         inRange(timings.longRelayMs, timingLimits.longRelayMinMs,
                 timingLimits.longRelayMaxMs) &&
         inRange(timings.doublePulseMs, timingLimits.doublePulseMinMs,
                 timingLimits.doublePulseMaxMs) &&
         inRange(timings.doublePauseMs, timingLimits.doublePauseMinMs,
                 timingLimits.doublePauseMaxMs) &&
         inRange(timings.emergencyRelayMs, timingLimits.emergencyRelayMinMs,
                 timingLimits.emergencyRelayMaxMs) &&
         inRange(timings.manualCooldownMs,
                 timingLimits.manualCooldownMinMs,
                 timingLimits.manualCooldownMaxMs) &&
         inRange(timings.toggleCommandMs, timingLimits.toggleCommandMinMs,
                 timingLimits.toggleCommandMaxMs) &&
         timings.toggleRelayMask <= 7 &&
         (timings.stopRelaySection < 3 ||
          timings.stopRelaySection == UINT8_MAX) &&
         (timings.stopRelaySection == UINT8_MAX ||
          (timings.toggleRelayMask &
           static_cast<uint8_t>(1U << timings.stopRelaySection)) == 0);
}
}  // namespace

namespace DeviceSettings {
void begin() {
  if (settingsMutex == nullptr) settingsMutex = xSemaphoreCreateMutex();
  if (settingsMutex == nullptr) {
    Logger::add("configuration", "Mutex des reglages indisponible");
    return;
  }
  if (!preferences.begin(preferencesNamespace, false)) {
    Logger::add("configuration", "Ouverture des reglages NVS impossible");
    return;
  }

  if (preferences.isKey(timingsKey)) {
    const size_t storedLength = preferences.getBytesLength(timingsKey);
    if (storedLength == sizeof(StoredBellTimings)) {
      StoredBellTimings stored = {};
      const size_t bytes = preferences.getBytes(timingsKey, &stored,
                                                sizeof(stored));
      if (bytes == sizeof(stored) && stored.magic == storedConfigMagic &&
          stored.version == storedConfigVersion && validate(stored.timings)) {
        activeTimings = stored.timings;
      } else if (bytes == sizeof(stored) &&
                 stored.magic == storedConfigMagic && stored.version == 2) {
        StoredBellTimingsV2 previous = {};
        memcpy(&previous, &stored, sizeof(previous));
        if (previous.toggleCommandMs >= timingLimits.toggleCommandMinMs &&
            previous.toggleCommandMs <= timingLimits.toggleCommandMaxMs &&
            (previous.toggleRelaySection < 3 ||
             previous.toggleRelaySection == UINT8_MAX)) {
          BellTimings migrated = defaultTimings;
          migrated.shortRelayMs = previous.shortRelayMs;
          migrated.longRelayMs = previous.longRelayMs;
          migrated.doublePulseMs = previous.doublePulseMs;
          migrated.doublePauseMs = previous.doublePauseMs;
          migrated.emergencyRelayMs = previous.emergencyRelayMs;
          migrated.manualCooldownMs = previous.manualCooldownMs;
          migrated.toggleCommandMs = previous.toggleCommandMs;
          migrated.toggleRelayMask =
              previous.toggleRelaySection < 3
                  ? static_cast<uint8_t>(1U << previous.toggleRelaySection)
                  : 0;
          if (validate(migrated)) {
            activeTimings = migrated;
          } else {
            Logger::add("configuration",
                        "Valeurs NVS v2 hors limites; valeurs par defaut utilisees");
          }
        } else {
          Logger::add("configuration",
                      "Ancien format NVS v2 invalide; valeurs par defaut utilisees");
        }
      } else {
        Logger::add("configuration",
                    "Reglages de sonnerie NVS invalides; valeurs par defaut utilisees");
      }
    } else if (storedLength == sizeof(StoredBellTimingsV1)) {
      StoredBellTimingsV1 previous = {};
      const size_t bytes = preferences.getBytes(timingsKey, &previous,
                                                sizeof(previous));
      if (bytes == sizeof(previous) && previous.magic == storedConfigMagic &&
          previous.version == 1) {
        BellTimings migrated = defaultTimings;
        migrated.shortRelayMs = previous.shortRelayMs;
        migrated.longRelayMs = previous.longRelayMs;
        migrated.doublePulseMs = previous.doublePulseMs;
        migrated.doublePauseMs = previous.doublePauseMs;
        migrated.emergencyRelayMs = previous.emergencyRelayMs;
        migrated.manualCooldownMs = previous.manualCooldownMs;
        if (validate(migrated)) {
          activeTimings = migrated;
        } else {
          Logger::add("configuration",
                      "Valeurs NVS v1 hors limites; valeurs par defaut utilisees");
        }
      } else {
        Logger::add("configuration",
                    "Ancien format NVS invalide; valeurs par defaut utilisees");
      }
    } else {
      Logger::add("configuration",
                  "Reglages de sonnerie NVS invalides; valeurs par defaut utilisees");
    }
  }
  preferences.end();

  xSemaphoreTake(settingsMutex, portMAX_DELAY);
  ready = true;
  xSemaphoreGive(settingsMutex);
}

bool isReady() {
  if (settingsMutex == nullptr) return false;
  xSemaphoreTake(settingsMutex, portMAX_DELAY);
  const bool initialized = ready;
  xSemaphoreGive(settingsMutex);
  return initialized;
}

bool getBellTimings(BellTimings& output) {
  if (settingsMutex == nullptr) return false;
  xSemaphoreTake(settingsMutex, portMAX_DELAY);
  if (!ready) {
    xSemaphoreGive(settingsMutex);
    return false;
  }
  output = activeTimings;
  xSemaphoreGive(settingsMutex);
  return true;
}

bool setBellTimings(const BellTimings& timings) {
  if (settingsMutex == nullptr || !validate(timings)) {
    return false;
  }

  xSemaphoreTake(settingsMutex, portMAX_DELAY);
  if (!ready) {
    xSemaphoreGive(settingsMutex);
    return false;
  }
  StoredBellTimings stored = {
      storedConfigMagic, storedConfigVersion, 0, timings};
  if (!preferences.begin(preferencesNamespace, false)) {
    xSemaphoreGive(settingsMutex);
    return false;
  }
  const size_t bytes =
      preferences.putBytes(timingsKey, &stored, sizeof(stored));
  preferences.end();
  if (bytes != sizeof(stored)) {
    xSemaphoreGive(settingsMutex);
    return false;
  }
  activeTimings = timings;
  xSemaphoreGive(settingsMutex);
  return true;
}

BellTimingLimits getBellTimingLimits() { return timingLimits; }

bool isValid(const BellTimings& timings) { return validate(timings); }
}  // namespace DeviceSettings
