#pragma once

#include <stdint.h>

namespace Display {
bool begin();
void showHome();
void showMenu(const char* title, const char* line1, const char* line2);
void showList(const char* title, const char* const items[], uint8_t count,
              uint8_t selected, const char* footer);
void showPin(const char* digits, uint8_t cursor, bool locked);
void showToast(const char* message, bool success);
void setLocked(bool locked);
void showText(const char* title, const char* line);
void update();
}  // namespace Display
