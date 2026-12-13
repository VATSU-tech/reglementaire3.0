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
constexpr uint16_t storedConfigVersion = 1;

struct StoredBellTimings {
  uint32_t magic;
  uint16_t version;
  uint16_t reserved;
  DeviceSettings::BellTimings timings;
};

static_assert(sizeof(StoredBellTimings) == 32,
              "Le format NVS doit rester de taille fixe.");

constexpr DeviceSettings::BellTimings defaultTimings = {
    Settings::Bell::shortRelayMs,
    Settings::Bell::longRelayMs,
    Settings::Bell::doublePulseMs,
    Settings::Bell::doublePauseMs,
    Settings::Bell::emergencyRelayMs,
    Settings::Bell::manualCooldownMs};

constexpr DeviceSettings::BellTimingLimits timingLimits = {
    100, 10000, 100, 30000, 100, 5000, 50, 5000, 500, 30000, 250, 60000};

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
                 timingLimits.manualCooldownMaxMs);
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
    StoredBellTimings stored = {};
    const size_t bytes = preferences.getBytes(timingsKey, &stored,
                                              sizeof(stored));
    if (bytes == sizeof(stored) && stored.magic == storedConfigMagic &&
        stored.version == storedConfigVersion && validate(stored.timings)) {
      activeTimings = stored.timings;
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
