#include "web_server.h"

#include <ArduinoJson.h>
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

bool jsonBody(AsyncWebServerRequest* request, JsonDocument& document) {
  if (request->hasParam("body", true)) {
    const String body = request->getParam("body", true)->value();
    return !deserializeJson(document, body);
  }
  return false;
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

void configureApi() {
  server.on("/api/auth/login", HTTP_POST, [](AsyncWebServerRequest* request) {},
            nullptr, [](AsyncWebServerRequest* request, uint8_t* data,
                        size_t len, size_t index, size_t total) {
              JsonDocument input;
              JsonDocument output;
              if (deserializeJson(input, data, len) ||
                  !Auth::login(input["password"] | "")) {
                output["ok"] = false;
                sendJson(request, output, 401);
                return;
              }
              output["ok"] = true;
              output["token"] = Auth::token();
              output["forcedChange"] = Auth::needsForcedChange();
              sendJson(request, output);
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

  server.on("/api/planning", HTTP_POST, [](AsyncWebServerRequest* request) {},
            nullptr, [](AsyncWebServerRequest* request, uint8_t* data,
                        size_t len, size_t index, size_t total) {
              if (!authenticated(request)) {
                request->send(401, "application/json",
                              "{\"ok\":false,\"error\":\"Authentification requise\"}");
                return;
              }
              if (total > 16384) {
                request->send(413, "application/json",
                              "{\"ok\":false,\"error\":\"Planning trop volumineux\"}");
                return;
              }
              JsonDocument document;
              if (deserializeJson(document, data, len)) {
                request->send(400, "application/json",
                              "{\"ok\":false,\"error\":\"JSON invalide\"}");
                return;
              }
              Schedule::Snapshot candidate = Schedule::getSnapshot();
              candidate.eventCount = 0;
              candidate.exceptionCount = 0;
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

  server.on("/api/mode", HTTP_GET, [](AsyncWebServerRequest* request) {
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

  server.on("/api/mode", HTTP_POST, [](AsyncWebServerRequest* request) {},
            nullptr, [](AsyncWebServerRequest* request, uint8_t* data,
                        size_t len, size_t index, size_t total) {
              if (!authenticated(request)) {
                request->send(401, "application/json",
                              "{\"ok\":false,\"error\":\"Authentification requise\"}");
                return;
              }
              if (total > 512) {
                request->send(413, "application/json",
                              "{\"ok\":false,\"error\":\"Requete trop volumineuse\"}");
                return;
              }
              JsonDocument input;
              if (deserializeJson(input, data, len)) {
                request->send(400, "application/json",
                              "{\"ok\":false,\"error\":\"JSON invalide\"}");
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

  server.on("/api/test", HTTP_POST, [](AsyncWebServerRequest* request) {
    BellEngine::setSimulation(true);
    bool started = BellEngine::requestManual(7);
    BellEngine::setSimulation(false);
    JsonDocument document;
    document["started"] = started;
    document["simulation"] = true;
    sendJson(request, document);
  });

  server.on("/api/journal", HTTP_GET, [](AsyncWebServerRequest* request) {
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
