#pragma once

#include <stddef.h>
#include <stdint.h>

namespace Auth {
void begin();
bool login(const char* password);
void copyToken(char* output, size_t capacity);
bool isAuthenticated(const char* token);
bool changePassword(const char* currentPassword, const char* newPassword);
void logout(const char* token);
bool needsForcedChange();
void update();
}  // namespace Auth
