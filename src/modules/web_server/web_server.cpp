#include "web_server.h"

#include <ArduinoJson.h>
#include <AsyncJson.h>
#include <ESPAsyncWebServer.h>
#include <LittleFS.h>
#include <cstring>
#include <memory>
#include <new>
#include <stdio.h>

#include "../../../config/settings.h"
#include "../auth/auth.h"
#include "../bell_engine/bell_engine.h"
#include "../device_settings/device_settings.h"
#include "../logger/logger.h"
#include "../network/network.h"
#include "../rtc_clock/rtc_clock.h"
#include "../schedule/schedule.h"
#include "../storage/storage.h"
#include "../ui_menu/ui_menu.h"

namespace {
AsyncWebServer server(80);

void effectiveModes(const Schedule::Snapshot& plan,
                    Schedule::SectionMode output[Schedule::sectionCount]) {
  for (uint8_t section = 0; section < Schedule::sectionCount; ++section) {
    output[section] = plan.modes[section];
  }
  if (!RtcClock::isAvailable()) return;
  const DateTime now = RtcClock::now();
  char date[11];
  snprintf(date, sizeof(date), "%04d-%02d-%02d",
           now.year(), now.month(), now.day());
  for (uint8_t section = 0; section < Schedule::sectionCount; ++section) {
    Schedule::SectionMode& mode = output[section];
    if (mode.expiresAt != 0 && now.unixtime() >= mode.expiresAt) {
      mode.mode = Schedule::Mode::Normal;
      mode.expiresAt = 0;
    }
    if (mode.mode == Schedule::Mode::Normal) {
      const Schedule::Exception* dateException = nullptr;
      for (uint8_t index = 0; index < plan.exceptionCount; ++index) {
        const Schedule::Exception& exception = plan.exceptions[index];
        if (exception.enabled && strcmp(exception.date, date) == 0 &&
            (exception.section == section ||
             exception.section == Schedule::allSections)) {
          dateException = &exception;
          break;
        }
      }
      if (dateException != nullptr) {
        strlcpy(mode.modeId,
                dateException->silent ? "" : dateException->modeId,
                sizeof(mode.modeId));
      } else {
        strlcpy(mode.modeId,
                Schedule::modeForDay(plan, section, now.dayOfTheWeek()),
                sizeof(mode.modeId));
      }
    }
  }
}

uint8_t dayMask(uint8_t rtcWeekday) {
  return static_cast<uint8_t>(1U << ((rtcWeekday + 6U) % 7U));
}

bool eventMatchesDate(const Schedule::Snapshot& plan,
                      const Schedule::Event& event,
                      const DateTime& candidate) {
  const Schedule::SectionMode& mode = plan.modes[event.section];
  const bool expired =
      mode.expiresAt != 0 && candidate.unixtime() >= mode.expiresAt;
  const bool automatic = mode.mode == Schedule::Mode::Normal || expired;
  char date[11];
  snprintf(date, sizeof(date), "%04d-%02d-%02d",
           candidate.year(), candidate.month(), candidate.day());
  const Schedule::Exception* exception = nullptr;
  for (uint8_t index = 0; index < plan.exceptionCount; ++index) {
    const Schedule::Exception& item = plan.exceptions[index];
    if (item.enabled && strcmp(item.date, date) == 0 &&
        (item.section == event.section ||
         item.section == Schedule::allSections)) {
      exception = &item;
      break;
    }
  }
  const bool exceptionApplies = automatic && exception != nullptr;
  if (!exceptionApplies &&
      (event.daysMask & dayMask(candidate.dayOfTheWeek())) == 0) {
    return false;
  }
  if (exceptionApplies && exception->silent) return false;
  if (!expired && (mode.mode == Schedule::Mode::Silence ||
                   mode.mode == Schedule::Mode::Manual)) {
    return false;
  }
  const char* activeMode = exceptionApplies
      ? exception->modeId
      : mode.mode == Schedule::Mode::Custom && !expired
          ? mode.modeId
          : Schedule::modeForDay(plan, event.section,
                                 candidate.dayOfTheWeek());
  return strcmp(activeMode, event.modeId) == 0;
}

bool findNextBell(const Schedule::Snapshot& plan, const DateTime& now,
                  uint8_t& section, char* label, size_t labelCapacity,
                  DateTime& nextTime) {
  bool found = false;
  uint32_t earliest = UINT32_MAX;
  const DateTime midnight(now.year(), now.month(), now.day(), 0, 0, 0);
  for (uint8_t index = 0; index < plan.eventCount; ++index) {
    const Schedule::Event& event = plan.events[index];
    if (!event.enabled || event.section >= Schedule::sectionCount) continue;
    const uint8_t hour =
        static_cast<uint8_t>((event.time[0] - '0') * 10 + event.time[1] - '0');
    const uint8_t minute =
        static_cast<uint8_t>((event.time[3] - '0') * 10 + event.time[4] - '0');
    for (uint8_t offset = 0; offset < 8; ++offset) {
      const DateTime candidate = midnight + TimeSpan(offset, hour, minute, 0);
      if (candidate.unixtime() <= now.unixtime() ||
          candidate.unixtime() >= earliest ||
          !eventMatchesDate(plan, event, candidate)) {
        continue;
      }
      found = true;
      earliest = candidate.unixtime();
      nextTime = candidate;
      section = event.section;
      strlcpy(label, event.label, labelCapacity);
    }
  }
  return found;
}

std::unique_ptr<Schedule::Snapshot> getSnapshotForRequest(
    AsyncWebServerRequest* request) {
  std::unique_ptr<Schedule::Snapshot> snapshot(
      new (std::nothrow) Schedule::Snapshot{});
  if (!snapshot) {
    request->send(503, "application/json",
                  "{\"ok\":false,\"error\":\"Memoire insuffisante\"}");
    return nullptr;
  }
  Schedule::getSnapshot(*snapshot);
  return snapshot;
}

bool authenticated(AsyncWebServerRequest* request) {
  if (Auth::needsForcedChange()) return false;
  if (!request->hasHeader("X-Auth-Token")) return false;
  const String token = request->getHeader("X-Auth-Token")->value();
  return Auth::isAuthenticated(token.c_str());
}

void sendJson(AsyncWebServerRequest* request, JsonDocument& document,
              uint16_t code = 200) {
  AsyncResponseStream* response =
      request->beginResponseStream("application/json");
  response->setCode(code);
  serializeJson(document, *response);
  request->send(response);
}

bool copyJsonText(JsonVariantConst source, char* target, size_t capacity) {
  const char* text = source | "";
  if (strlen(text) >= capacity) return false;
  strlcpy(target, text, capacity);
  return true;
}

bool applyScheduleDocument(JsonVariantConst document,
                           Schedule::Snapshot& candidate,
                           Schedule::Validation& validation) {
  if (document["events"].is<JsonArrayConst>()) {
    JsonArrayConst events = document["events"].as<JsonArrayConst>();
    if (events.size() > Schedule::maxEvents) {
      validation = Schedule::Validation::TooManyItems;
      return false;
    }
    candidate.eventCount = static_cast<uint8_t>(events.size());
    uint8_t index = 0;
    for (JsonObjectConst item : events) {
      Schedule::Event& event = candidate.events[index++];
      event.enabled = item["enabled"] | false;
      event.section = item["section"] | Schedule::sectionCount;
      event.daysMask = item["days"] | 0;
      event.pattern = static_cast<Schedule::BellPattern>(
          item["pattern"] | static_cast<uint8_t>(Schedule::BellPattern::Short));
      if (!copyJsonText(item["time"], event.time, sizeof(event.time)) ||
          !copyJsonText(item["label"], event.label, sizeof(event.label)) ||
          !copyJsonText(item["modeId"], event.modeId, sizeof(event.modeId))) {
        validation = Schedule::Validation::InvalidLabel;
        return false;
      }
    }
  }

  if (document["exceptions"].is<JsonArrayConst>()) {
    JsonArrayConst exceptions = document["exceptions"].as<JsonArrayConst>();
    if (exceptions.size() > Schedule::maxExceptions) {
      validation = Schedule::Validation::TooManyItems;
      return false;
    }
    candidate.exceptionCount = static_cast<uint8_t>(exceptions.size());
    uint8_t index = 0;
    for (JsonObjectConst item : exceptions) {
      Schedule::Exception& exception = candidate.exceptions[index++];
      exception.enabled = item["enabled"] | false;
      const uint16_t section = item["section"] | Schedule::allSections;
      if (section != Schedule::allSections &&
          section >= Schedule::sectionCount) {
        validation = Schedule::Validation::InvalidSection;
        return false;
      }
      exception.section = static_cast<uint8_t>(section);
      exception.silent = item["silent"] | false;
      if (!copyJsonText(item["date"], exception.date, sizeof(exception.date)) ||
          !copyJsonText(item["modeId"], exception.modeId,
                        sizeof(exception.modeId))) {
        validation = Schedule::Validation::InvalidDate;
        return false;
      }
    }
  }

  if (document["scheduleModes"].is<JsonArrayConst>()) {
    JsonArrayConst modes = document["scheduleModes"].as<JsonArrayConst>();
    if (modes.size() > Schedule::maxModes) {
      validation = Schedule::Validation::TooManyItems;
      return false;
    }
    candidate.modeCount = static_cast<uint8_t>(modes.size());
    uint8_t index = 0;
    for (JsonObjectConst item : modes) {
      Schedule::ScheduleMode& mode = candidate.scheduleModes[index++];
      mode.section = item["section"] | Schedule::sectionCount;
      if (!copyJsonText(item["id"], mode.id, sizeof(mode.id)) ||
          !copyJsonText(item["name"], mode.name, sizeof(mode.name))) {
        validation = Schedule::Validation::InvalidModeDefinition;
        return false;
      }
    }
  }

  if (document["dayModes"].is<JsonArrayConst>()) {
    JsonArrayConst assignments = document["dayModes"].as<JsonArrayConst>();
    bool assigned[Schedule::sectionCount][7] = {};
    for (uint8_t section = 0; section < Schedule::sectionCount; ++section) {
      memset(candidate.dayModes[section], 0,
             sizeof(candidate.dayModes[section]));
    }
    if (assignments.size() > Schedule::sectionCount * 7) {
      validation = Schedule::Validation::InvalidModeDefinition;
      return false;
    }
    for (JsonObjectConst item : assignments) {
      const uint8_t section = item["section"] | Schedule::sectionCount;
      const uint8_t weekday = item["weekday"] | 7;
      if (section >= Schedule::sectionCount || weekday >= 7 ||
          assigned[section][weekday] ||
          !copyJsonText(item["modeId"], candidate.dayModes[section][weekday],
                        sizeof(candidate.dayModes[section][weekday]))) {
        validation = Schedule::Validation::InvalidModeDefinition;
        return false;
      }
      assigned[section][weekday] = true;
    }
  }
  return Schedule::replaceSchedule(candidate, validation);
}

void saveScheduleRequest(AsyncWebServerRequest* request,
                         JsonVariantConst document) {
  if (!authenticated(request)) {
    request->send(401, "application/json",
                  "{\"ok\":false,\"error\":\"Authentification requise\"}");
    return;
  }
  std::unique_ptr<Schedule::Snapshot> candidate =
      getSnapshotForRequest(request);
  if (!candidate) return;
  Schedule::Validation validation;
  if (!applyScheduleDocument(document, *candidate, validation)) {
    JsonDocument output;
    output["ok"] = false;
    output["error"] = Schedule::validationMessage(validation);
    sendJson(request, output, 400);
    return;
  }
  if (!Storage::save(*candidate)) {
    request->send(500, "application/json",
                  "{\"ok\":false,\"error\":\"Ecriture impossible\"}");
    return;
  }
  JsonDocument output;
  output["ok"] = true;
  sendJson(request, output);
}

void addRtcState(JsonDocument& document) {
  const bool available = RtcClock::isAvailable();
  document["available"] = available;
  document["lowBattery"] = RtcClock::hasLowBattery();
  if (available) {
    const DateTime current = RtcClock::now();
    char localText[20];
    snprintf(localText, sizeof(localText), "%04d-%02d-%02dT%02d:%02d:%02d",
             current.year(), current.month(), current.day(), current.hour(),
             current.minute(), current.second());
    document["localDateTime"] = localText;
    document["rtcEpoch"] = current.unixtime();
  }
  document["hasLastSet"] = RtcClock::hasLastSet();
  if (RtcClock::hasLastSet()) {
    const DateTime lastSet = RtcClock::lastSetTime();
    char lastSetText[20];
    char source[24];
    snprintf(lastSetText, sizeof(lastSetText), "%04d-%02d-%02dT%02d:%02d:%02d",
             lastSet.year(), lastSet.month(), lastSet.day(), lastSet.hour(),
             lastSet.minute(), lastSet.second());
    RtcClock::lastSetSource(source, sizeof(source));
    document["lastSetLocalDateTime"] = lastSetText;
    document["lastSetSource"] = source;
  }
}

void configureApi() {
  server.on("/api/auth/state", HTTP_GET, [](AsyncWebServerRequest* request) {
    JsonDocument document;
    document["forcedChange"] = Auth::needsForcedChange();
    sendJson(request, document);
  });

  server.on("/api/auth/session", HTTP_GET, [](AsyncWebServerRequest* request) {
    if (!authenticated(request)) {
      request->send(401, "application/json",
                    "{\"ok\":false,\"error\":\"Session invalide\"}");
      return;
    }
    request->send(200, "application/json", "{\"ok\":true}");
  });

  auto* loginHandler = new AsyncCallbackJsonWebHandler(
      "/api/auth/login", [](AsyncWebServerRequest* request, JsonVariant& input) {
        JsonDocument output;
        const char* password = input["password"] | "";
        if (!Auth::login(password)) {
          output["ok"] = false;
          output["error"] = "Mot de passe incorrect ou acces temporairement bloque";
          sendJson(request, output, 401);
          return;
        }
        output["ok"] = true;
        char token[33];
        Auth::copyToken(token, sizeof(token));
        output["token"] = token;
        output["forcedChange"] = Auth::needsForcedChange();
        sendJson(request, output);
      });
  loginHandler->setMethod(HTTP_POST);
  loginHandler->setMaxContentLength(256);
  server.addHandler(loginHandler);

  auto* passwordHandler = new AsyncCallbackJsonWebHandler(
      "/api/auth/change-password",
      [](AsyncWebServerRequest* request, JsonVariant& input) {
        if (!Auth::needsForcedChange() && !authenticated(request)) {
          request->send(401, "application/json",
                        "{\"ok\":false,\"error\":\"Authentification requise\"}");
          return;
        }
        JsonDocument output;
        const char* currentPassword = input["currentPassword"] | "";
        const char* newPassword = input["newPassword"] | "";
        if (strlen(currentPassword) > Settings::Auth::maxPasswordLength ||
            strlen(newPassword) < Settings::Auth::minPasswordLength ||
            strlen(newPassword) > Settings::Auth::maxPasswordLength) {
          output["ok"] = false;
          char message[80];
          snprintf(message, sizeof(message),
                   "Le mot de passe doit contenir %u a %u caracteres",
                   static_cast<unsigned>(Settings::Auth::minPasswordLength),
                   static_cast<unsigned>(Settings::Auth::maxPasswordLength));
          output["error"] = message;
          sendJson(request, output, 400);
          return;
        }
        if (!Auth::changePassword(currentPassword, newPassword)) {
          output["ok"] = false;
          output["error"] = "Mot de passe actuel incorrect ou sauvegarde impossible";
          sendJson(request, output, 400);
          return;
        }
        output["ok"] = true;
        char token[33];
        Auth::copyToken(token, sizeof(token));
        output["token"] = token;
        sendJson(request, output);
      });
  passwordHandler->setMethod(HTTP_POST);
  passwordHandler->setMaxContentLength(512);
  server.addHandler(passwordHandler);

  auto* logoutHandler = new AsyncCallbackJsonWebHandler(
      "/api/auth/logout",
      [](AsyncWebServerRequest* request, JsonVariant&) {
        if (!authenticated(request)) {
          request->send(401, "application/json",
                        "{\"ok\":false,\"error\":\"Session invalide\"}");
          return;
        }
        const String token = request->getHeader("X-Auth-Token")->value();
        Auth::logout(token.c_str());
        request->send(200, "application/json", "{\"ok\":true}");
      });
  logoutHandler->setMethod(HTTP_POST);
  logoutHandler->setMaxContentLength(64);
  server.addHandler(logoutHandler);

  server.on("/api/etat", HTTP_GET, [](AsyncWebServerRequest* request) {
    if (!authenticated(request)) {
      request->send(401, "application/json",
                    "{\"ok\":false,\"error\":\"Authentification requise\"}");
      return;
    }
    JsonDocument document;
    document["connected"] = Network::isWifiConnected();
    document["apMode"] = Network::isAccessPointMode();
    char ip[16];
    Network::copyIpAddress(ip, sizeof(ip));
    document["ip"] = ip;
    document["rtc"] = RtcClock::isAvailable();
    document["rtcLowBattery"] = RtcClock::hasLowBattery();
    JsonObject limits = document.createNestedObject("limits");
    limits["events"] = Schedule::maxEvents;
    limits["modes"] = Schedule::maxModes;
    limits["exceptions"] = Schedule::maxExceptions;
    limits["labelCharacters"] = Schedule::labelMaxCharacters;
    limits["modeIdCharacters"] = Schedule::modeIdLength - 1U;
    limits["planningBytes"] = Settings::Planning::jsonCapacityBytes;
    limits["passwordMinLength"] = Settings::Auth::minPasswordLength;
    limits["passwordMaxLength"] = Settings::Auth::maxPasswordLength;
    limits["modeDurationDays"] = Settings::Ui::modeDurationDays;
    JsonArray modes = document.createNestedArray("modes");
    std::unique_ptr<Schedule::Snapshot> plan = getSnapshotForRequest(request);
    if (!plan) return;
    Schedule::SectionMode sectionModes[Schedule::sectionCount] = {};
    effectiveModes(*plan, sectionModes);
    JsonArray modeIds = document.createNestedArray("modeIds");
    JsonArray expiresAt = document.createNestedArray("expiresAt");
    for (uint8_t index = 0; index < Schedule::sectionCount; ++index) {
      modes.add(Schedule::modeName(sectionModes[index].mode));
      modeIds.add(sectionModes[index].modeId);
      expiresAt.add(sectionModes[index].expiresAt);
    }
    JsonObject nextBell = document.createNestedObject("nextBell");
    nextBell["available"] = false;
    if (RtcClock::isAvailable()) {
      uint8_t nextSection = 0;
      char nextLabel[Schedule::labelLength] = {};
      DateTime nextTime;
      if (findNextBell(*plan, RtcClock::now(), nextSection, nextLabel,
                       sizeof(nextLabel), nextTime)) {
        char localText[20];
        snprintf(localText, sizeof(localText), "%04d-%02d-%02dT%02d:%02d",
                 nextTime.year(), nextTime.month(), nextTime.day(),
                 nextTime.hour(), nextTime.minute());
        nextBell["available"] = true;
        nextBell["section"] = nextSection;
        nextBell["label"] = nextLabel;
        nextBell["localDateTime"] = localText;
      }
    }
    sendJson(request, document);
  });

  server.on("/api/parametres/sonneries", HTTP_GET,
            [](AsyncWebServerRequest* request) {
              if (!authenticated(request)) {
                request->send(401, "application/json",
                              "{\"ok\":false,\"error\":\"Authentification requise\"}");
                return;
              }
              DeviceSettings::BellTimings timings = {};
              if (!DeviceSettings::getBellTimings(timings)) {
                request->send(503, "application/json",
                              "{\"ok\":false,\"error\":\"Reglages non initialises\"}");
                return;
              }
              const DeviceSettings::BellTimingLimits limits =
                  DeviceSettings::getBellTimingLimits();
              JsonDocument document;
              JsonObject values = document.createNestedObject("timings");
              values["shortRelayMs"] = timings.shortRelayMs;
              values["longRelayMs"] = timings.longRelayMs;
              values["doublePulseMs"] = timings.doublePulseMs;
              values["doublePauseMs"] = timings.doublePauseMs;
              values["emergencyRelayMs"] = timings.emergencyRelayMs;
              values["manualCooldownMs"] = timings.manualCooldownMs;
              values["toggleCommandMs"] = timings.toggleCommandMs;
              values["toggleRelayMask"] = timings.toggleRelayMask;
              values["stopRelaySection"] = timings.stopRelaySection;
              JsonObject bounds = document.createNestedObject("limits");
              bounds["shortRelayMsMin"] = limits.shortRelayMinMs;
              bounds["shortRelayMsMax"] = limits.shortRelayMaxMs;
              bounds["longRelayMsMin"] = limits.longRelayMinMs;
              bounds["longRelayMsMax"] = limits.longRelayMaxMs;
              bounds["doublePulseMsMin"] = limits.doublePulseMinMs;
              bounds["doublePulseMsMax"] = limits.doublePulseMaxMs;
              bounds["doublePauseMsMin"] = limits.doublePauseMinMs;
              bounds["doublePauseMsMax"] = limits.doublePauseMaxMs;
              bounds["emergencyRelayMsMin"] = limits.emergencyRelayMinMs;
              bounds["emergencyRelayMsMax"] = limits.emergencyRelayMaxMs;
              bounds["manualCooldownMsMin"] = limits.manualCooldownMinMs;
              bounds["manualCooldownMsMax"] = limits.manualCooldownMaxMs;
              bounds["toggleCommandMsMin"] = limits.toggleCommandMinMs;
              bounds["toggleCommandMsMax"] = limits.toggleCommandMaxMs;
              sendJson(request, document);
            });

  auto* bellSettingsHandler = new AsyncCallbackJsonWebHandler(
      "/api/parametres/sonneries",
      [](AsyncWebServerRequest* request, JsonVariant& input) {
        if (!authenticated(request)) {
          request->send(401, "application/json",
                        "{\"ok\":false,\"error\":\"Authentification requise\"}");
          return;
        }
        static const char* const fields[] = {
            "shortRelayMs", "longRelayMs", "doublePulseMs",
            "doublePauseMs", "emergencyRelayMs", "manualCooldownMs",
            "toggleCommandMs"};
        for (const char* field : fields) {
          if (!input[field].is<uint32_t>()) {
            request->send(400, "application/json",
                          "{\"ok\":false,\"error\":\"Tous les reglages doivent etre des durees entieres en millisecondes\"}");
            return;
          }
        }
        if (!input["toggleRelayMask"].is<int>() ||
            !input["stopRelaySection"].is<int>()) {
          request->send(400, "application/json",
                        "{\"ok\":false,\"error\":\"Configuration des relais invalide\"}");
          return;
        }
        const int toggleRelayMask = input["toggleRelayMask"].as<int>();
        const int stopRelaySection = input["stopRelaySection"].as<int>();
        if (toggleRelayMask < 0 || toggleRelayMask > 7 ||
            (stopRelaySection != UINT8_MAX &&
             (stopRelaySection < 0 ||
              stopRelaySection >= Schedule::sectionCount))) {
          request->send(400, "application/json",
                        "{\"ok\":false,\"error\":\"Choisissez des relais valides pour la bascule et l'arrêt\"}");
          return;
        }
        DeviceSettings::BellTimings timings = {
            input["shortRelayMs"].as<uint32_t>(),
            input["longRelayMs"].as<uint32_t>(),
            input["doublePulseMs"].as<uint32_t>(),
            input["doublePauseMs"].as<uint32_t>(),
            input["emergencyRelayMs"].as<uint32_t>(),
            input["manualCooldownMs"].as<uint32_t>(),
            input["toggleCommandMs"].as<uint32_t>(),
            static_cast<uint8_t>(toggleRelayMask),
            static_cast<uint8_t>(stopRelaySection)};
        if (!DeviceSettings::isValid(timings)) {
          request->send(400, "application/json",
                        "{\"ok\":false,\"error\":\"Durées invalides ou le relais Arrêt est également configuré en bascule\"}");
          return;
        }
        if (!DeviceSettings::setBellTimings(timings)) {
          request->send(500, "application/json",
                        "{\"ok\":false,\"error\":\"Enregistrement des reglages de sonnerie impossible\"}");
          return;
        }
        Logger::add("configuration",
                    "Durees des sonneries modifiees depuis le Web");
        request->send(200, "application/json", "{\"ok\":true}");
      });
  bellSettingsHandler->setMethod(HTTP_POST);
  bellSettingsHandler->setMaxContentLength(256);
  server.addHandler(bellSettingsHandler);

  server.on("/api/network/config", HTTP_GET,
            [](AsyncWebServerRequest* request) {
              if (!authenticated(request)) {
                request->send(401, "application/json",
                              "{\"ok\":false,\"error\":\"Authentification requise\"}");
                return;
              }
              char ssid[33] = {};
              if (!Network::getConfiguredSsid(ssid, sizeof(ssid))) {
                request->send(500, "application/json",
                              "{\"ok\":false,\"error\":\"Lecture de la configuration Wi-Fi impossible\"}");
                return;
              }
              JsonDocument output;
              output["ssid"] = ssid;
              output["connected"] = Network::isWifiConnected();
              output["apMode"] = Network::isAccessPointMode();
              sendJson(request, output);
            });

  auto* wifiConfigHandler = new AsyncCallbackJsonWebHandler(
      "/api/network/config",
      [](AsyncWebServerRequest* request, JsonVariant& input) {
        if (!authenticated(request)) {
          request->send(401, "application/json",
                        "{\"ok\":false,\"error\":\"Authentification requise\"}");
          return;
        }
        if (!input["ssid"].is<const char*>() ||
            !input["password"].is<const char*>()) {
          request->send(400, "application/json",
                        "{\"ok\":false,\"error\":\"SSID et mot de passe requis\"}");
          return;
        }
        const char* ssid = input["ssid"].as<const char*>();
        const char* password = input["password"].as<const char*>();
        const size_t ssidLength = strlen(ssid);
        const size_t passwordLength = strlen(password);
        if (ssidLength == 0 || ssidLength > 32 ||
            (passwordLength != 0 &&
             (passwordLength < 8 || passwordLength > 63))) {
          request->send(400, "application/json",
                        "{\"ok\":false,\"error\":\"SSID invalide ou mot de passe Wi-Fi hors limites\"}");
          return;
        }
        if (!Network::saveCredentials(ssid, password)) {
          request->send(500, "application/json",
                        "{\"ok\":false,\"error\":\"Enregistrement des identifiants Wi-Fi impossible\"}");
          return;
        }
        Logger::add("reseau", "Identifiants Wi-Fi mis a jour depuis le Web");
        JsonDocument output;
        output["ok"] = true;
        output["restartAfterMs"] = 2000;
        sendJson(request, output);
      });
  wifiConfigHandler->setMethod(HTTP_POST);
  wifiConfigHandler->setMaxContentLength(256);
  server.addHandler(wifiConfigHandler);

  auto* menuPinHandler = new AsyncCallbackJsonWebHandler(
      "/api/menu/pin",
      [](AsyncWebServerRequest* request, JsonVariant& input) {
        if (!authenticated(request)) {
          request->send(401, "application/json",
                        "{\"ok\":false,\"error\":\"Authentification requise\"}");
          return;
        }
        const char* pin = input["pin"] | "";
        bool validPin = strlen(pin) == 4;
        for (size_t index = 0; validPin && index < 4; ++index) {
          validPin = pin[index] >= '0' && pin[index] <= '9';
        }
        if (!validPin) {
          request->send(400, "application/json",
                        "{\"ok\":false,\"error\":\"Le code PIN doit contenir exactement quatre chiffres\"}");
          return;
        }
        if (!UiMenu::setPin(pin)) {
          request->send(500, "application/json",
                        "{\"ok\":false,\"error\":\"Enregistrement du code PIN impossible\"}");
          return;
        }
        Logger::add("securite", "Code PIN du menu modifie depuis le Web");
        request->send(200, "application/json", "{\"ok\":true}");
      });
  menuPinHandler->setMethod(HTTP_POST);
  menuPinHandler->setMaxContentLength(128);
  server.addHandler(menuPinHandler);

  server.on("/api/rtc", HTTP_GET, [](AsyncWebServerRequest* request) {
    if (!authenticated(request)) {
      request->send(401, "application/json",
                    "{\"ok\":false,\"error\":\"Authentification requise\"}");
      return;
    }
    JsonDocument document;
    addRtcState(document);
    sendJson(request, document);
  });

  auto* browserTimeHandler = new AsyncCallbackJsonWebHandler(
      "/api/rtc/synchroniser",
      [](AsyncWebServerRequest* request, JsonVariant& input) {
        if (!authenticated(request)) {
          request->send(401, "application/json",
                        "{\"ok\":false,\"error\":\"Authentification requise\"}");
          return;
        }
        JsonVariantConst epochValue = input["utcEpoch"];
        JsonVariantConst offsetValue = input["timezoneOffsetMinutes"];
        if (!epochValue.is<uint32_t>() || !offsetValue.is<int16_t>()) {
          request->send(400, "application/json",
                        "{\"ok\":false,\"error\":\"Horodatage ou fuseau invalide\"}");
          return;
        }
        if (!RtcClock::isAvailable()) {
          request->send(503, "application/json",
                        "{\"ok\":false,\"error\":\"RTC indisponible\"}");
          return;
        }
        const uint32_t utcEpoch = epochValue.as<uint32_t>();
        const int16_t offset = offsetValue.as<int16_t>();
        if (!RtcClock::setFromBrowser(utcEpoch, offset)) {
          request->send(400, "application/json",
                        "{\"ok\":false,\"error\":\"Date hors plage ou fuseau invalide\"}");
          return;
        }
        char message[96];
        snprintf(message, sizeof(message),
                 "Synchronisation navigateur; fuseau UTC%+d minutes",
                 offset);
        Logger::add("horloge", message);
        JsonDocument output;
        output["ok"] = true;
        addRtcState(output);
        sendJson(request, output);
      });
  browserTimeHandler->setMethod(HTTP_POST);
  browserTimeHandler->setMaxContentLength(256);
  server.addHandler(browserTimeHandler);

  auto* manualTimeHandler = new AsyncCallbackJsonWebHandler(
      "/api/rtc/regler",
      [](AsyncWebServerRequest* request, JsonVariant& input) {
        if (!authenticated(request)) {
          request->send(401, "application/json",
                        "{\"ok\":false,\"error\":\"Authentification requise\"}");
          return;
        }
        if (!RtcClock::isAvailable()) {
          request->send(503, "application/json",
                        "{\"ok\":false,\"error\":\"RTC indisponible\"}");
          return;
        }
        const char* date = input["date"] | "";
        const char* time = input["time"] | "";
        if (!RtcClock::setLocalDateTime(date, time, "web-manuel")) {
          request->send(400, "application/json",
                        "{\"ok\":false,\"error\":\"Date ou heure invalide\"}");
          return;
        }
        char message[64];
        snprintf(message, sizeof(message), "Reglage manuel %.10s %.8s",
                 date, time);
        Logger::add("horloge", message);
        JsonDocument output;
        output["ok"] = true;
        addRtcState(output);
        sendJson(request, output);
      });
  manualTimeHandler->setMethod(HTTP_POST);
  manualTimeHandler->setMaxContentLength(256);
  server.addHandler(manualTimeHandler);

  server.on("/api/planning", HTTP_GET, [](AsyncWebServerRequest* request) {
    if (!authenticated(request)) {
      request->send(401, "application/json",
                    "{\"ok\":false,\"error\":\"Authentification requise\"}");
      return;
    }
    std::unique_ptr<Schedule::Snapshot> plan = getSnapshotForRequest(request);
    if (!plan) return;
    JsonDocument document;
    JsonArray events = document.createNestedArray("events");
    for (uint8_t index = 0; index < plan->eventCount; ++index) {
      const Schedule::Event& source = plan->events[index];
      JsonObject item = events.createNestedObject();
      item["enabled"] = source.enabled;
      item["section"] = source.section;
      item["days"] = source.daysMask;
      item["time"] = source.time;
      item["label"] = source.label;
      item["modeId"] = source.modeId;
      item["pattern"] = static_cast<uint8_t>(source.pattern);
    }
    JsonArray exceptions = document.createNestedArray("exceptions");
    for (uint8_t index = 0; index < plan->exceptionCount; ++index) {
      const Schedule::Exception& source = plan->exceptions[index];
      JsonObject item = exceptions.createNestedObject();
      item["enabled"] = source.enabled;
      item["section"] = source.section;
      item["date"] = source.date;
      item["modeId"] = source.modeId;
      item["silent"] = source.silent;
    }
    sendJson(request, document);
  });

  auto* planningHandler = new AsyncCallbackJsonWebHandler(
      "/api/planning", [](AsyncWebServerRequest* request, JsonVariant& document) {
        saveScheduleRequest(request, document);
      });
  planningHandler->setMethod(HTTP_POST);
  planningHandler->setMaxContentLength(
      Settings::Planning::jsonCapacityBytes);
  server.addHandler(planningHandler);

  server.on("/api/modes-horaires", HTTP_GET, [](AsyncWebServerRequest* request) {
    if (!authenticated(request)) {
      request->send(401, "application/json",
                    "{\"ok\":false,\"error\":\"Authentification requise\"}");
      return;
    }
    std::unique_ptr<Schedule::Snapshot> plan = getSnapshotForRequest(request);
    if (!plan) return;
    JsonDocument document;
    JsonArray scheduleModes = document.createNestedArray("scheduleModes");
    for (uint8_t index = 0; index < plan->modeCount; ++index) {
      JsonObject item = scheduleModes.createNestedObject();
      item["section"] = plan->scheduleModes[index].section;
      item["id"] = plan->scheduleModes[index].id;
      item["name"] = plan->scheduleModes[index].name;
    }
    JsonArray dayModes = document.createNestedArray("dayModes");
    for (uint8_t section = 0; section < Schedule::sectionCount; ++section) {
      for (uint8_t weekday = 0; weekday < 7; ++weekday) {
        JsonObject item = dayModes.createNestedObject();
        item["section"] = section;
        item["weekday"] = weekday;
        item["modeId"] = plan->dayModes[section][weekday];
      }
    }
    sendJson(request, document);
  });

  auto* scheduleModesHandler = new AsyncCallbackJsonWebHandler(
      "/api/modes-horaires", [](AsyncWebServerRequest* request, JsonVariant& document) {
        saveScheduleRequest(request, document);
      });
  scheduleModesHandler->setMethod(HTTP_POST);
  scheduleModesHandler->setMaxContentLength(
      Settings::Planning::jsonCapacityBytes);
  server.addHandler(scheduleModesHandler);

  server.on("/api/mode", HTTP_GET, [](AsyncWebServerRequest* request) {
    if (!authenticated(request)) {
      request->send(401, "application/json",
                    "{\"ok\":false,\"error\":\"Authentification requise\"}");
      return;
    }
    std::unique_ptr<Schedule::Snapshot> plan = getSnapshotForRequest(request);
    if (!plan) return;
    JsonDocument document;
    Schedule::SectionMode effective[Schedule::sectionCount] = {};
    effectiveModes(*plan, effective);
    JsonArray modes = document.createNestedArray("modes");
    for (uint8_t index = 0; index < Schedule::sectionCount; ++index) {
      JsonObject item = modes.createNestedObject();
      item["mode"] = Schedule::modeName(effective[index].mode);
      item["modeId"] = effective[index].modeId;
      item["expiresAt"] = effective[index].expiresAt;
    }
    sendJson(request, document);
  });

  auto* modeHandler = new AsyncCallbackJsonWebHandler(
      "/api/mode", [](AsyncWebServerRequest* request, JsonVariant& input) {
              if (!authenticated(request)) {
                request->send(401, "application/json",
                              "{\"ok\":false,\"error\":\"Authentification requise\"}");
                return;
              }
              Schedule::Mode mode;
              if (!Schedule::parseMode(input["mode"] | "", mode)) {
                request->send(400, "application/json",
                              "{\"ok\":false,\"error\":\"Mode invalide\"}");
                return;
              }
              const uint16_t scopeValue = input["scope"] | 7;
              if (scopeValue == 0 || scopeValue > 7) {
                request->send(400, "application/json",
                              "{\"ok\":false,\"error\":\"Portee invalide\"}");
                return;
              }
              const uint8_t scope = static_cast<uint8_t>(scopeValue);
              const char* modeId = input["modeId"] | "normal";
              uint32_t expiresAt = input["expiresAt"] | 0UL;
              const char* duration = input["duration"] | "";
              const bool limitedDuration =
                  strcmp(duration, "today") == 0 ||
                  strcmp(duration, "week") == 0;
              if (duration[0] != '\0' &&
                  !limitedDuration && strcmp(duration, "manual") != 0) {
                request->send(400, "application/json",
                              "{\"ok\":false,\"error\":\"Duree invalide\"}");
                return;
              }
              if (limitedDuration && !RtcClock::isAvailable()) {
                request->send(503, "application/json",
                              "{\"ok\":false,\"error\":\"RTC indisponible: choisissez jusqu'a annulation\"}");
                return;
              }
              if (limitedDuration) {
                const DateTime now = RtcClock::now();
                const DateTime target = strcmp(duration, "week") == 0
                    ? now + TimeSpan(Settings::Ui::modeDurationDays, 0, 0, 0)
                    : now;
                expiresAt = DateTime(target.year(), target.month(),
                                     target.day(), 23, 59, 59)
                                .unixtime() + 1U;
              } else if (strcmp(duration, "manual") == 0 ||
                         !RtcClock::isAvailable()) {
                expiresAt = 0;
              }
              std::unique_ptr<Schedule::Snapshot> plan =
                  getSnapshotForRequest(request);
              if (!plan) return;
              char selectedModeIds[Schedule::sectionCount]
                                  [Schedule::modeIdLength] = {};
              for (uint8_t section = 0; section < Schedule::sectionCount;
                   ++section) {
                strlcpy(selectedModeIds[section], modeId,
                        sizeof(selectedModeIds[section]));
              }
              JsonArrayConst sectionModes =
                  input["modeIds"].as<JsonArrayConst>();
              if (!sectionModes.isNull()) {
                bool provided[Schedule::sectionCount] = {};
                if (sectionModes.size() > Schedule::sectionCount) {
                  request->send(400, "application/json",
                                "{\"ok\":false,\"error\":\"Liste des modes invalide\"}");
                  return;
                }
                for (JsonObjectConst item : sectionModes) {
                  const uint16_t sectionValue =
                      item["section"] | Schedule::sectionCount;
                  const char* selectedId = item["modeId"] | "";
                  if (sectionValue >= Schedule::sectionCount ||
                      (scope & (1U << sectionValue)) == 0 ||
                      provided[sectionValue] ||
                      strlen(selectedId) >=
                          sizeof(selectedModeIds[sectionValue])) {
                    request->send(400, "application/json",
                                  "{\"ok\":false,\"error\":\"Liste des modes invalide\"}");
                    return;
                  }
                  const uint8_t section =
                      static_cast<uint8_t>(sectionValue);
                  provided[section] = true;
                  strlcpy(selectedModeIds[section], selectedId,
                          sizeof(selectedModeIds[section]));
                }
              }
              if (mode == Schedule::Mode::Custom) {
                for (uint8_t section = 0; section < Schedule::sectionCount;
                     ++section) {
                  if ((scope & (1U << section)) != 0 &&
                      !Schedule::scheduleModeExists(
                          *plan, section, selectedModeIds[section])) {
                    request->send(400, "application/json",
                                  "{\"ok\":false,\"error\":\"Mode horaire absent pour une institution selectionnee\"}");
                    return;
                  }
                }
              }
              for (uint8_t section = 0; section < Schedule::sectionCount; ++section) {
                if ((scope & (1U << section)) == 0) continue;
                plan->modes[section].mode = mode;
                plan->modes[section].expiresAt = expiresAt;
                const char* activeModeId =
                    mode == Schedule::Mode::Normal
                        ? Schedule::modeForDay(
                              *plan, section,
                              RtcClock::isAvailable()
                                  ? RtcClock::now().dayOfTheWeek()
                                  : 1)
                        : selectedModeIds[section];
                strlcpy(plan->modes[section].modeId, activeModeId,
                        sizeof(plan->modes[section].modeId));
              }
              Schedule::Validation validation;
              if (!Schedule::replaceSchedule(*plan, validation)) {
                JsonDocument output;
                output["ok"] = false;
                output["error"] = Schedule::validationMessage(validation);
                sendJson(request, output, 400);
                return;
              }
              const char* appliedLabel = Schedule::modeName(mode);
              if (mode == Schedule::Mode::Custom) {
                for (uint8_t section = 0;
                     section < Schedule::sectionCount; ++section) {
                  if ((scope & (1U << section)) == 0) continue;
                  for (uint8_t index = 0; index < plan->modeCount; ++index) {
                    if (plan->scheduleModes[index].section == section &&
                        strcmp(plan->scheduleModes[index].id,
                               selectedModeIds[section]) == 0) {
                      appliedLabel = plan->scheduleModes[index].name;
                      break;
                    }
                  }
                  break;
                }
              }
              Logger::modeChange(appliedLabel, "web", scope);
              if (!Storage::save(*plan)) {
                request->send(500, "application/json",
                              "{\"ok\":false,\"error\":\"Sauvegarde impossible\"}");
                return;
              }
              JsonDocument output;
              output["ok"] = true;
              sendJson(request, output);
            });
  modeHandler->setMethod(HTTP_POST);
  modeHandler->setMaxContentLength(512);
  server.addHandler(modeHandler);

  auto* testHandler = new AsyncCallbackJsonWebHandler(
      "/api/test",
      [](AsyncWebServerRequest* request, JsonVariant&) {
        if (!authenticated(request)) {
          request->send(401, "application/json",
                        "{\"ok\":false,\"error\":\"Authentification requise\"}");
          return;
        }
        const bool started = BellEngine::requestManual(
            7, Schedule::BellPattern::Short, "web", true);
        JsonDocument document;
        document["started"] = started;
        document["simulation"] = true;
        sendJson(request, document);
      });
  testHandler->setMethod(HTTP_POST);
  testHandler->setMaxContentLength(64);
  server.addHandler(testHandler);

  auto* stopHandler = new AsyncCallbackJsonWebHandler(
      "/api/arret",
      [](AsyncWebServerRequest* request, JsonVariant&) {
        if (!authenticated(request)) {
          request->send(401, "application/json",
                        "{\"ok\":false,\"error\":\"Authentification requise\"}");
          return;
        }
        JsonDocument output;
        output["ok"] = true;
        output["stopped"] = BellEngine::requestStop("web");
        sendJson(request, output);
      });
  stopHandler->setMethod(HTTP_POST);
  stopHandler->setMaxContentLength(64);
  server.addHandler(stopHandler);

  auto* emergencyHandler = new AsyncCallbackJsonWebHandler(
      "/api/urgence",
      [](AsyncWebServerRequest* request, JsonVariant& input) {
        if (!authenticated(request)) {
          request->send(401, "application/json",
                        "{\"ok\":false,\"error\":\"Authentification requise\"}");
          return;
        }
        const JsonVariantConst phrase = input["confirmation"];
        const JsonVariantConst secondConfirmation =
            input["secondConfirmation"];
        if (!phrase.is<const char*>() ||
            strcmp(phrase.as<const char*>(), "URGENCE") != 0 ||
            !secondConfirmation.is<bool>() ||
            !secondConfirmation.as<bool>()) {
          request->send(400, "application/json",
                        "{\"ok\":false,\"error\":\"Les deux confirmations sont requises\"}");
          return;
        }
        BellEngine::requestEmergency("web");
        JsonDocument output;
        output["ok"] = true;
        output["triggered"] = true;
        sendJson(request, output);
      });
  emergencyHandler->setMethod(HTTP_POST);
  emergencyHandler->setMaxContentLength(128);
  server.addHandler(emergencyHandler);

  auto* manualBellHandler = new AsyncCallbackJsonWebHandler(
      "/api/sonnerie-manuelle",
      [](AsyncWebServerRequest* request, JsonVariant& input) {
        if (!authenticated(request)) {
          request->send(401, "application/json",
                        "{\"ok\":false,\"error\":\"Authentification requise\"}");
          return;
        }
        const JsonVariantConst scopeValue = input["scope"];
        const JsonVariantConst patternValue = input["pattern"];
        if (!scopeValue.is<uint16_t>() || !patternValue.is<const char*>()) {
          request->send(400, "application/json",
                        "{\"ok\":false,\"error\":\"Portee ou motif invalide\"}");
          return;
        }
        const uint16_t requestedScope = scopeValue.as<uint16_t>();
        if (requestedScope < 1 || requestedScope > 7) {
          request->send(400, "application/json",
                        "{\"ok\":false,\"error\":\"Portee invalide (1 a 7)\"}");
          return;
        }
        const char* patternName = patternValue.as<const char*>();
        Schedule::BellPattern pattern;
        if (strcmp(patternName, "courte") == 0) {
          pattern = Schedule::BellPattern::Short;
        } else if (strcmp(patternName, "longue") == 0) {
          pattern = Schedule::BellPattern::Long;
        } else if (strcmp(patternName, "double") == 0) {
          pattern = Schedule::BellPattern::Double;
        } else {
          request->send(400, "application/json",
                        "{\"ok\":false,\"error\":\"Motif invalide\"}");
          return;
        }
        const bool started = BellEngine::requestManual(
            static_cast<uint8_t>(requestedScope), pattern, "web", false);
        if (!started) {
          request->send(
              409, "application/json",
              "{\"ok\":false,\"error\":\"Sonnerie non déclenchée : vérifiez le mode Silence, une sonnerie en cours ou le délai de sécurité.\"}");
          return;
        }
        JsonDocument output;
        output["ok"] = true;
        output["started"] = true;
        sendJson(request, output);
      });
  manualBellHandler->setMethod(HTTP_POST);
  manualBellHandler->setMaxContentLength(256);
  server.addHandler(manualBellHandler);

  server.on("/api/journal", HTTP_GET, [](AsyncWebServerRequest* request) {
    if (!authenticated(request)) {
      request->send(401, "application/json",
                    "{\"ok\":false,\"error\":\"Authentification requise\"}");
      return;
    }
    JsonDocument document;
    JsonArray entries = document.createNestedArray("entries");
    char line[180];
    const size_t count = Logger::count();
    for (size_t offset = 0; offset < count; ++offset) {
      if (Logger::read(count - offset - 1, line, sizeof(line))) {
        entries.add(line);
      }
    }
    sendJson(request, document);
  });

  auto* clearJournalHandler = new AsyncCallbackJsonWebHandler(
      "/api/journal/effacer",
      [](AsyncWebServerRequest* request, JsonVariant&) {
        if (!authenticated(request)) {
          request->send(401, "application/json",
                        "{\"ok\":false,\"error\":\"Authentification requise\"}");
          return;
        }
        Logger::clear();
        request->send(200, "application/json", "{\"ok\":true}");
      });
  clearJournalHandler->setMethod(HTTP_POST);
  clearJournalHandler->setMaxContentLength(64);
  server.addHandler(clearJournalHandler);

  server.serveStatic("/", LittleFS, "/").setDefaultFile("index.html");
  server.onNotFound([](AsyncWebServerRequest* request) {
    request->send(404, "text/plain", "Introuvable");
  });
}
}  // namespace

namespace WebServer {
bool begin() {
  configureApi();
  server.begin();
  return true;
}
void update() {}
}  // namespace WebServer
