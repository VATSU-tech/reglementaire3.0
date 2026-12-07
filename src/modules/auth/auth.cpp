#include "auth.h"

#include <Arduino.h>
#include <Preferences.h>
#include <mbedtls/md.h>
#include <cstring>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include "../../../config/settings.h"

namespace {
Preferences authPreferences;
char expectedHash[65] = {};
char activeToken[33] = "";
uint8_t failedAttempts = 0;
uint32_t blockedUntil = 0;
bool forcedChange = true;
SemaphoreHandle_t authMutex = nullptr;

void hashPassword(const char* password, char output[65]) {
  uint8_t digest[32];
  mbedtls_md_context_t context;
  mbedtls_md_init(&context);
  mbedtls_md_setup(&context, mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), 0);
  mbedtls_md_starts(&context);
  mbedtls_md_update(&context, reinterpret_cast<const uint8_t*>(password),
                    strlen(password));
  mbedtls_md_finish(&context, digest);
  mbedtls_md_free(&context);
  for (uint8_t index = 0; index < 32; ++index) {
    snprintf(output + index * 2, 3, "%02x", digest[index]);
  }
  output[64] = '\0';
}

bool passwordMatchesLocked(const char* password) {
  if (password == nullptr ||
      strlen(password) > Settings::Auth::maxPasswordLength ||
      (blockedUntil != 0 &&
       static_cast<int32_t>(millis() - blockedUntil) < 0)) {
    return false;
  }
  char candidate[65];
  hashPassword(password, candidate);
  if (memcmp(candidate, expectedHash, sizeof(candidate)) == 0) {
    failedAttempts = 0;
    return true;
  }
  if (++failedAttempts >= Settings::Auth::maxFailedAttempts) {
    failedAttempts = 0;
    blockedUntil = millis() + Settings::Auth::lockoutDurationMs;
  }
  return false;
}
}  // namespace

namespace Auth {
void begin() {
  authMutex = xSemaphoreCreateMutex();
  if (authMutex == nullptr) return;
  authPreferences.begin("auth", false);
  const bool hasHash = authPreferences.isKey("hash");
  String stored = hasHash ? authPreferences.getString("hash", "") : "";
  forcedChange = !hasHash || stored.length() == 0;
  if (!forcedChange) strlcpy(expectedHash, stored.c_str(), sizeof(expectedHash));
  else hashPassword("admin", expectedHash);
  authPreferences.end();
}

bool login(const char* password) {
  if (authMutex == nullptr) return false;
  xSemaphoreTake(authMutex, portMAX_DELAY);
  if (passwordMatchesLocked(password)) {
    snprintf(activeToken, sizeof(activeToken), "%08lx%08lx%08lx%08lx",
             static_cast<unsigned long>(esp_random()),
             static_cast<unsigned long>(esp_random()),
             static_cast<unsigned long>(esp_random()),
             static_cast<unsigned long>(esp_random()));
    xSemaphoreGive(authMutex);
    return true;
  }
  xSemaphoreGive(authMutex);
  return false;
}

void copyToken(char* output, size_t capacity) {
  if (output == nullptr || capacity == 0) return;
  if (authMutex == nullptr) {
    output[0] = '\0';
    return;
  }
  xSemaphoreTake(authMutex, portMAX_DELAY);
  strlcpy(output, activeToken, capacity);
  xSemaphoreGive(authMutex);
}

bool isAuthenticated(const char* token) {
  if (authMutex == nullptr) return false;
  xSemaphoreTake(authMutex, portMAX_DELAY);
  const bool authenticated =
      !forcedChange && token != nullptr && strcmp(token, activeToken) == 0;
  xSemaphoreGive(authMutex);
  return authenticated;
}

bool changePassword(const char* currentPassword, const char* newPassword) {
  if (authMutex == nullptr || currentPassword == nullptr ||
      newPassword == nullptr ||
      strlen(currentPassword) > Settings::Auth::maxPasswordLength ||
      strlen(newPassword) < Settings::Auth::minPasswordLength ||
      strlen(newPassword) > Settings::Auth::maxPasswordLength) {
    return false;
  }
  xSemaphoreTake(authMutex, portMAX_DELAY);
  if (!passwordMatchesLocked(currentPassword)) {
    xSemaphoreGive(authMutex);
    return false;
  }
  char newHash[65];
  hashPassword(newPassword, newHash);
  if (!authPreferences.begin("auth", false)) {
    xSemaphoreGive(authMutex);
    return false;
  }
  const size_t written = authPreferences.putString("hash", newHash);
  authPreferences.end();
  if (written == 0) {
    xSemaphoreGive(authMutex);
    return false;
  }
  strlcpy(expectedHash, newHash, sizeof(expectedHash));
  forcedChange = false;
  xSemaphoreGive(authMutex);
  return true;
}

void logout(const char* tokenValue) {
  if (authMutex == nullptr) return;
  xSemaphoreTake(authMutex, portMAX_DELAY);
  if (tokenValue != nullptr && strcmp(tokenValue, activeToken) == 0) {
    activeToken[0] = '\0';
  }
  xSemaphoreGive(authMutex);
}

bool needsForcedChange() {
  if (authMutex == nullptr) return true;
  xSemaphoreTake(authMutex, portMAX_DELAY);
  const bool required = forcedChange;
  xSemaphoreGive(authMutex);
  return required;
}
void update() {}
}  // namespace Auth
