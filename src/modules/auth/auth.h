#pragma once

#include <stdint.h>

namespace Auth {
void begin();
bool login(const char* password);
const char* token();
bool isAuthenticated(const char* token);
bool changePassword(const char* currentPassword, const char* newPassword);
void logout(const char* token);
bool needsForcedChange();
void update();
}  // namespace Auth
