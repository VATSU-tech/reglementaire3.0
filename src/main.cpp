
#include <Arduino.h>
#include <esp_task_wdt.h>
#include <memory>
#include <new>

#include "../config/features.h"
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
  const bool storageReady = Storage::begin();
  Serial.printf("LittleFS: %s\n", storageReady ? "monte" : "indisponible");

  {
    std::unique_ptr<Schedule::Snapshot> plan(
        new (std::nothrow) Schedule::Snapshot{});
    if (plan && storageReady && Storage::load(*plan)) {
      Schedule::Validation validation;
      Schedule::replaceSchedule(*plan, validation);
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
  Leds::setStatus(RtcClock::isAvailable(), !RtcClock::isAvailable(), false,
                  Network::isConnected());
  logStartup("pret");
}

void loop() {
  const uint32_t now = millis();
  RtcClock::update();
  Buttons::update(now);
  Buzzer::update(now);
  BellEngine::update(now);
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