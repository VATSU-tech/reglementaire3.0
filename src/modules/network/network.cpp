#include "network.h"

#include <Arduino.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <WiFi.h>

#include "../../../config/features.h"

namespace {
Preferences preferences;
bool apMode = false;
bool connecting = false;
bool mdnsStarted = false;
uint32_t connectionStartedAt = 0;
char ipText[16] = "0.0.0.0";
constexpr uint32_t connectionTimeoutMs = 10000;

void refreshIp() {
  strlcpy(ipText, WiFi.localIP().toString().c_str(), sizeof(ipText));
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
  if (millis() - lastTry >= 30000) {
    lastTry = millis();
    WiFi.reconnect();
    connecting = true;
    connectionStartedAt = millis();
  }
}

const char* ipAddress() { return ipText; }
bool isConnected() { return WiFi.status() == WL_CONNECTED || apMode; }

void startAccessPoint() {
  apMode = true;
  connecting = false;
  WiFi.mode(WIFI_AP);
  WiFi.softAP("Sonnerie-Ecole", "sonnerie2026");
  strlcpy(ipText, WiFi.softAPIP().toString().c_str(), sizeof(ipText));
  mdnsStarted = MDNS.begin("sonnerie");
}
}  // namespace Network
