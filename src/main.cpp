
#include <Arduino.h>
#include <esp_task_wdt.h>
#include <memory>
#include <new>

#include "../config/features.h"
#include "../config/settings.h"
#include "modules/auth/auth.h"
#include "modules/bell_engine/bell_engine.h"
#include "modules/buttons/buttons.h"
#include "modules/buzzer/buzzer.h"
#include "modules/display/display.h"
#include "modules/device_settings/device_settings.h"
#include "modules/leds/leds.h"
#include "modules/logger/logger.h"
#include "modules/network/network.h"
#include "modules/ota/ota.h"
#include "modules/relays/relays.h"
#include "modules/rtc_clock/rtc_clock.h"
#include "modules/schedule/schedule.h"
#include "modules/storage/storage.h"
#include "modules/ui_menu/ui_menu.h"
#include "modules/web_server/web_server.h"

namespace {
bool watchdogRegistered = false;
bool storageReadyState = false;
bool planningReadyState = false;
bool previousWarningState = false;
uint32_t lastHealthRefresh = 0;

void initializeWatchdog() {
  const esp_err_t initResult = esp_task_wdt_init(30, true);
  if (initResult != ESP_OK && initResult != ESP_ERR_INVALID_STATE) {
    Serial.printf("Erreur initialisation watchdog: %d\n", initResult);
  }

  const esp_err_t taskStatus = esp_task_wdt_status(nullptr);
  if (taskStatus == ESP_ERR_NOT_FOUND) {
    const esp_err_t addResult = esp_task_wdt_add(nullptr);
    watchdogRegistered = addResult == ESP_OK;
    if (!watchdogRegistered) {
      Serial.printf("Erreur inscription watchdog: %d\n", addResult);
    }
  } else {
    watchdogRegistered = taskStatus == ESP_OK;
  }
}

void feedWatchdog() {
  if (watchdogRegistered) esp_task_wdt_reset();
}

void logStartup(const char* stage) {
  Serial.printf("Demarrage: %s\n", stage);
  feedWatchdog();
}

void refreshIndicators(uint32_t now, bool force = false) {
  if (!force &&
      now - lastHealthRefresh < Settings::Led::healthRefreshIntervalMs) {
    return;
  }
  lastHealthRefresh = now;
  const bool rtcAvailable = RtcClock::isAvailable();
  const bool rtcWarning = !rtcAvailable || RtcClock::hasLowBattery() ||
                          RtcClock::hasDrifted();
  bool networkWarning = false;
#if FEATURE_WIFI
  networkWarning = !Network::isWifiConnected() &&
                   !Network::isAccessPointMode();
#endif
  const bool warning = !storageReadyState || !planningReadyState ||
                       rtcWarning || networkWarning;
  Schedule::SectionMode activeModes[Schedule::sectionCount] = {};
  Schedule::getModes(activeModes);
  bool specialMode = false;
  for (uint8_t section = 0; section < Schedule::sectionCount; ++section) {
    if (activeModes[section].mode != Schedule::Mode::Normal) {
      specialMode = true;
      break;
    }
  }
  BellEngine::Status bellStatus = {};
  BellEngine::getStatus(bellStatus);
  bool wifiConnected = false;
  bool accessPoint = false;
#if FEATURE_WIFI
  wifiConnected = Network::isWifiConnected();
  accessPoint = Network::isAccessPointMode();
#endif
  Leds::setStatus(storageReadyState && !warning,
                  warning, specialMode, wifiConnected, accessPoint,
                  bellStatus.active);
  if (warning != previousWarningState) {
    Logger::add("systeme", warning ? "Alerte systeme detectee"
                                   : "Etat systeme normal");
    previousWarningState = warning;
  }
}
}  // namespace

void setup() {
  Serial.begin(115200);
  initializeWatchdog();
  logStartup("drivers materiels");
  Relays::begin();
  Leds::begin();
  Buzzer::begin();
  Buttons::begin();
  logStartup("planning et journal");
  Schedule::begin();
  Logger::begin();
  DeviceSettings::begin();
  logStartup("authentification et stockage");
  Auth::begin();
  storageReadyState = Storage::begin();
  Serial.printf("LittleFS: %s\n",
                storageReadyState ? "monte" : "indisponible");

  planningReadyState = false;
  {
    std::unique_ptr<Schedule::Snapshot> plan(
        new (std::nothrow) Schedule::Snapshot{});
    if (plan && storageReadyState && Storage::load(*plan)) {
      Schedule::Validation validation;
      planningReadyState = Schedule::replaceSchedule(*plan, validation);
    }
  }

  logStartup("horloge RTC");
  RtcClock::begin();
  logStartup("affichage");
  Display::begin();
  BellEngine::begin();
  UiMenu::begin();
#if FEATURE_WIFI
  logStartup("reseau");
  Network::begin();
#endif
#if FEATURE_WEB_SERVER
  logStartup("serveur web");
  WebServer::begin();
#endif
#if FEATURE_OTA
  logStartup("OTA");
  Ota::begin();
#endif
  refreshIndicators(millis(), true);
  logStartup("pret");
}

void loop() {
  const uint32_t now = millis();
  RtcClock::update();
  Buttons::update(now);
  Buzzer::update(now);
  BellEngine::update(now);
  refreshIndicators(now);
  Leds::update(now);
  Display::update();
  UiMenu::update();
#if FEATURE_WIFI
  Network::update();
#endif
  Ota::update();
  feedWatchdog();
  yield();
}