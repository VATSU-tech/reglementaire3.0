#include "auth.h"

#include <Preferences.h>
#include <mbedtls/md.h>
#include <cstring>

namespace {
Preferences authPreferences;
char expectedHash[65] = {};
char activeToken[33] = "";
uint8_t failedAttempts = 0;
uint32_t blockedUntil = 0;
bool forcedChange = true;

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
}  // namespace

namespace Auth {
void begin() {
  authPreferences.begin("auth", false);
  const bool hasHash = authPreferences.isKey("hash");
  String stored = hasHash ? authPreferences.getString("hash", "") : "";
  forcedChange = !hasHash || stored.length() == 0;
  if (!forcedChange) strlcpy(expectedHash, stored.c_str(), sizeof(expectedHash));
  else hashPassword("admin", expectedHash);
  authPreferences.end();
}

bool login(const char* password) {
  if (millis() < blockedUntil) return false;
  char candidate[65];
  hashPassword(password, candidate);
  if (memcmp(candidate, expectedHash, sizeof(candidate)) == 0) {
    failedAttempts = 0;
    snprintf(activeToken, sizeof(activeToken), "%08lx%08lx%08lx%08lx",
             static_cast<unsigned long>(esp_random()),
             static_cast<unsigned long>(esp_random()),
             static_cast<unsigned long>(esp_random()),
             static_cast<unsigned long>(esp_random()));
    return true;
  }

  if (++failedAttempts >= 5) {
    failedAttempts = 0;
    blockedUntil = millis() + 300000;
  }

  return false;
}

const char* token() { return activeToken; }

bool isAuthenticated(const char* token) {
  return forcedChange ? false : token != nullptr && strcmp(token, activeToken) == 0;
}

bool changePassword(const char* currentPassword, const char* newPassword) {
  if (strlen(newPassword) < 8) return false;
  if (!login(currentPassword)) return false;
  hashPassword(newPassword, expectedHash);
  if (!authPreferences.begin("auth", false)) return false;
  const size_t written = authPreferences.putString("hash", expectedHash);
  authPreferences.end();
  if (written == 0) return false;
  forcedChange = false;
  return true;
}

void logout(const char* tokenValue) {
  if (tokenValue != nullptr && strcmp(tokenValue, activeToken) == 0) {
    activeToken[0] = '\0';
  }
}

bool needsForcedChange() { return forcedChange; }
void update() {}
}  // namespace Auth
