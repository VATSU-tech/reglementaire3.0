#include "web_server.h"

#include <ArduinoJson.h>
#include <AsyncJson.h>
#include <ESPAsyncWebServer.h>
#include <LittleFS.h>

#include "../auth/auth.h"
#include "../bell_engine/bell_engine.h"
#include "../logger/logger.h"
#include "../network/network.h"
#include "../rtc_clock/rtc_clock.h"
#include "../schedule/schedule.h"
#include "../storage/storage.h"

namespace {
AsyncWebServer server(80);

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
        output["token"] = Auth::token();
        output["forcedChange"] = Auth::needsForcedChange();
        sendJson(request, output);
      });
  loginHandler->setMethod(HTTP_POST);
  loginHandler->setMaxContentLength(256);
  server.addHandler(loginHandler);

  auto* passwordHandler = new AsyncCallbackJsonWebHandler(
      "/api/auth/change-password",
      [](AsyncWebServerRequest* request, JsonVariant& input) {
        JsonDocument output;
        const char* currentPassword = input["currentPassword"] | "";
        const char* newPassword = input["newPassword"] | "";
        if (strlen(newPassword) < 8) {
          output["ok"] = false;
          output["error"] = "Le nouveau mot de passe doit contenir au moins 8 caracteres";
          sendJson(request, output, 400);
          return;
        }
        if (!Auth::changePassword(currentPassword, newPassword)) {
          output["ok"] = false;
          output["error"] = "Mot de passe actuel incorrect ou sauvegarde impossible";
          sendJson(request, output, 401);
          return;
        }
        output["ok"] = true;
        output["token"] = Auth::token();
        sendJson(request, output);
      });
  passwordHandler->setMethod(HTTP_POST);
  passwordHandler->setMaxContentLength(512);
  server.addHandler(passwordHandler);

  server.on("/api/auth/logout", HTTP_POST, [](AsyncWebServerRequest* request) {
    if (!authenticated(request)) {
      request->send(401, "application/json",
                    "{\"ok\":false,\"error\":\"Session invalide\"}");
      return;
    }
    const String token = request->getHeader("X-Auth-Token")->value();
    Auth::logout(token.c_str());
    request->send(200, "application/json", "{\"ok\":true}");
  });

  server.on("/api/etat", HTTP_GET, [](AsyncWebServerRequest* request) {
    JsonDocument document;
    document["connected"] = Network::isConnected();
    document["ip"] = Network::ipAddress();
    document["rtc"] = RtcClock::isAvailable();
    document["rtcLowBattery"] = RtcClock::hasLowBattery();
    JsonArray modes = document.createNestedArray("modes");
    const Schedule::Snapshot plan = Schedule::getSnapshot();
    for (uint8_t index = 0; index < Schedule::sectionCount; ++index) {
      modes.add(Schedule::modeName(plan.modes[index].mode));
    }
    sendJson(request, document);
  });

  server.on("/api/planning", HTTP_GET, [](AsyncWebServerRequest* request) {
    if (!authenticated(request)) {
      request->send(401, "application/json",
                    "{\"ok\":false,\"error\":\"Authentification requise\"}");
      return;
    }
    const Schedule::Snapshot plan = Schedule::getSnapshot();
    JsonDocument document;
    JsonArray events = document.createNestedArray("events");
    for (uint8_t index = 0; index < plan.eventCount; ++index) {
      const Schedule::Event& source = plan.events[index];
      JsonObject item = events.createNestedObject();
      item["enabled"] = source.enabled;
      item["section"] = source.section;
      item["days"] = source.daysMask;
      item["time"] = source.time;
      item["profile"] = source.profile;
      item["pattern"] = static_cast<uint8_t>(source.pattern);
    }
    JsonArray exceptions = document.createNestedArray("exceptions");
    for (uint8_t index = 0; index < plan.exceptionCount; ++index) {
      const Schedule::Exception& source = plan.exceptions[index];
      JsonObject item = exceptions.createNestedObject();
      item["enabled"] = source.enabled;
      item["date"] = source.date;
      item["profile"] = source.profile;
      item["silent"] = source.silent;
    }
    sendJson(request, document);
  });

  auto* planningHandler = new AsyncCallbackJsonWebHandler(
      "/api/planning", [](AsyncWebServerRequest* request, JsonVariant& document) {
              if (!authenticated(request)) {
                request->send(401, "application/json",
                              "{\"ok\":false,\"error\":\"Authentification requise\"}");
                return;
              }
              Schedule::Snapshot candidate = Schedule::getSnapshot();
              candidate.eventCount = 0;
              JsonArray events = document["events"].as<JsonArray>();
              if (events.size() > Schedule::maxEvents) {
                request->send(400, "application/json",
                              "{\"ok\":false,\"error\":\"Nombre d'evenements depasse\"}");
                return;
              }
              uint8_t eventIndex = 0;
              for (JsonObject item : events) {
                Schedule::Event& event = candidate.events[eventIndex++];
                event.enabled = item["enabled"] | false;
                event.section = item["section"] | 0;
                event.daysMask = item["days"] | 0;
                strlcpy(event.time, item["time"] | "", sizeof(event.time));
                strlcpy(event.profile, item["profile"] | "normal",
                        sizeof(event.profile));
                event.pattern = static_cast<Schedule::BellPattern>(
                    item["pattern"] | static_cast<uint8_t>(Schedule::BellPattern::Short));
              }
              candidate.eventCount = eventIndex;
              JsonArray exceptions = document["exceptions"].as<JsonArray>();
              if (exceptions.size() > Schedule::maxExceptions) {
                request->send(400, "application/json",
                              "{\"ok\":false,\"error\":\"Nombre d'exceptions depasse\"}");
                return;
              }
              uint8_t exceptionIndex = 0;
              for (JsonObject item : exceptions) {
                Schedule::Exception& exception =
                    candidate.exceptions[exceptionIndex++];
                exception.enabled = item["enabled"] | false;
                exception.silent = item["silent"] | false;
                strlcpy(exception.date, item["date"] | "",
                        sizeof(exception.date));
                strlcpy(exception.profile, item["profile"] | "normal",
                        sizeof(exception.profile));
              }
              candidate.exceptionCount = exceptionIndex;
              Schedule::Validation validation;
              if (!Schedule::replaceSchedule(candidate, validation)) {
                JsonDocument output;
                output["ok"] = false;
                output["error"] = Schedule::validationMessage(validation);
                sendJson(request, output, 400);
                return;
              }
              if (!Storage::save(candidate)) {
                request->send(500, "application/json",
                              "{\"ok\":false,\"error\":\"Ecriture impossible\"}");
                return;
              }
              JsonDocument output;
              output["ok"] = true;
              sendJson(request, output);
            });
  planningHandler->setMethod(HTTP_POST);
  planningHandler->setMaxContentLength(16384);
  server.addHandler(planningHandler);

  server.on("/api/mode", HTTP_GET, [](AsyncWebServerRequest* request) {
    if (!authenticated(request)) {
      request->send(401, "application/json",
                    "{\"ok\":false,\"error\":\"Authentification requise\"}");
      return;
    }
    const Schedule::Snapshot plan = Schedule::getSnapshot();
    JsonDocument document;
    JsonArray modes = document.createNestedArray("modes");
    for (uint8_t index = 0; index < Schedule::sectionCount; ++index) {
      JsonObject item = modes.createNestedObject();
      item["mode"] = Schedule::modeName(plan.modes[index].mode);
      item["profile"] = plan.modes[index].profile;
      item["expiresAt"] = plan.modes[index].expiresAt;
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
              uint8_t scope = input["scope"] | 7;
              const char* profile = input["profile"] | "normal";
              uint32_t expiresAt = input["expiresAt"] | 0UL;
              Schedule::Snapshot plan = Schedule::getSnapshot();
              for (uint8_t section = 0; section < Schedule::sectionCount; ++section) {
                if ((scope & (1U << section)) == 0) continue;
                plan.modes[section].mode = mode;
                plan.modes[section].expiresAt = expiresAt;
                strlcpy(plan.modes[section].profile, profile,
                        sizeof(plan.modes[section].profile));
              }
              Schedule::setModes(plan.modes);
              Logger::modeChange(Schedule::modeName(mode), "web", scope);
              if (!Storage::save(Schedule::getSnapshot())) {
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

  server.on("/api/test", HTTP_POST, [](AsyncWebServerRequest* request) {
    if (!authenticated(request)) {
      request->send(401, "application/json",
                    "{\"ok\":false,\"error\":\"Authentification requise\"}");
      return;
    }
    BellEngine::setSimulation(true);
    bool started = BellEngine::requestManual(7);
    BellEngine::setSimulation(false);
    JsonDocument document;
    document["started"] = started;
    document["simulation"] = true;
    sendJson(request, document);
  });

  server.on("/api/journal", HTTP_GET, [](AsyncWebServerRequest* request) {
    if (!authenticated(request)) {
      request->send(401, "application/json",
                    "{\"ok\":false,\"error\":\"Authentification requise\"}");
      return;
    }
    JsonDocument document;
    JsonArray entries = document.createNestedArray("entries");
    char line[180];
    for (size_t index = 0; index < Logger::count(); ++index) {
      if (Logger::read(index, line, sizeof(line))) entries.add(line);
    }
    sendJson(request, document);
  });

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
