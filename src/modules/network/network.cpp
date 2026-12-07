#include "network.h"

#include <Arduino.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <WiFi.h>
#include <cstring>
#include <freertos/FreeRTOS.h>

#include "../../../config/features.h"
#include "../../../config/settings.h"

namespace {
Preferences preferences;
bool apMode = false;
bool connecting = false;
bool mdnsStarted = false;
bool restartPending = false;
uint32_t connectionStartedAt = 0;
uint32_t restartAt = 0;
char ipText[16] = "0.0.0.0";
constexpr uint32_t connectionTimeoutMs =
    Settings::Network::connectionTimeoutMs;
portMUX_TYPE restartMux = portMUX_INITIALIZER_UNLOCKED;

void formatIp(const IPAddress& address) {
  char formatted[16];
  snprintf(formatted, sizeof(formatted), "%u.%u.%u.%u",
           static_cast<unsigned>(address[0]),
           static_cast<unsigned>(address[1]),
           static_cast<unsigned>(address[2]),
           static_cast<unsigned>(address[3]));
  portENTER_CRITICAL(&restartMux);
  strlcpy(ipText, formatted, sizeof(ipText));
  portEXIT_CRITICAL(&restartMux);
}

void refreshIp() {
  formatIp(WiFi.localIP());
}
}  // namespace

namespace Network {
bool begin() {
  WiFi.mode(WIFI_STA);
  preferences.begin("network", true);
  String ssid = preferences.isKey("ssid") ? preferences.getString("ssid", "") : "";
  String password =
      preferences.isKey("password") ? preferences.getString("password", "") : "";
  preferences.end();
  if (ssid.length() == 0) {
    startAccessPoint();
    return false;
  }
  WiFi.begin(ssid.c_str(), password.c_str());
  connecting = true;
  connectionStartedAt = millis();
  return true;
}

void update() {
  bool restartNow = false;
  portENTER_CRITICAL(&restartMux);
  if (restartPending &&
      static_cast<int32_t>(millis() - restartAt) >= 0) {
    restartPending = false;
    restartNow = true;
  }
  portEXIT_CRITICAL(&restartMux);
  if (restartNow) {
    ESP.restart();
    return;
  }
  if (apMode) return;
  if (WiFi.status() == WL_CONNECTED) {
    connecting = false;
    refreshIp();
    if (!mdnsStarted) mdnsStarted = MDNS.begin("sonnerie");
    return;
  }
  if (connecting) {
    if (millis() - connectionStartedAt >= connectionTimeoutMs) {
      connecting = false;
      startAccessPoint();
    }
    return;
  }
  static uint32_t lastTry = 0;
  if (millis() - lastTry >= Settings::Network::reconnectIntervalMs) {
    lastTry = millis();
    WiFi.reconnect();
    connecting = true;
    connectionStartedAt = millis();
  }
}

void copyIpAddress(char* output, size_t capacity) {
  if (output == nullptr || capacity == 0) return;
  portENTER_CRITICAL(&restartMux);
  strlcpy(output, ipText, capacity);
  portEXIT_CRITICAL(&restartMux);
}
bool isConnected() {
  return isWifiConnected() || isAccessPointMode();
}
bool isWifiConnected() { return WiFi.status() == WL_CONNECTED; }
bool isAccessPointMode() {
  portENTER_CRITICAL(&restartMux);
  const bool active = apMode;
  portEXIT_CRITICAL(&restartMux);
  return active;
}

bool getConfiguredSsid(char* output, size_t capacity) {
  if (output == nullptr || capacity == 0) return false;
  Preferences settings;
  if (!settings.begin("network", false)) return false;
  const String ssid = settings.getString("ssid", "");
  settings.end();
  if (ssid.length() >= capacity) return false;
  strlcpy(output, ssid.c_str(), capacity);
  return true;
}

bool saveCredentials(const char* ssid, const char* password) {
  if (ssid == nullptr || password == nullptr) return false;
  const size_t ssidLength = strlen(ssid);
  const size_t passwordLength = strlen(password);
  if (ssidLength == 0 || ssidLength > 32 ||
      (passwordLength != 0 &&
       (passwordLength < 8 || passwordLength > 63))) {
    return false;
  }
  Preferences settings;
  if (!settings.begin("network", false)) return false;
  const size_t ssidWritten = settings.putString("ssid", ssid);
  const bool passwordStored = passwordLength == 0
      ? (!settings.isKey("password") || settings.remove("password"))
      : settings.putString("password", password) == passwordLength;
  settings.end();
  if (ssidWritten != ssidLength || !passwordStored) return false;
  portENTER_CRITICAL(&restartMux);
  restartAt = millis() + 2000U;
  restartPending = true;
  portEXIT_CRITICAL(&restartMux);
  return true;
}

void startAccessPoint() {
  portENTER_CRITICAL(&restartMux);
  apMode = true;
  portEXIT_CRITICAL(&restartMux);
  connecting = false;
  WiFi.mode(WIFI_AP);
  WiFi.softAP("Sonnerie-Ecole", "sonnerie2026");
  formatIp(WiFi.softAPIP());
  mdnsStarted = MDNS.begin("sonnerie");
}
}  // namespace Network
