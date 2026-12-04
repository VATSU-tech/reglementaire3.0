#pragma once

#include <stdbool.h>

namespace UiMenu {
void begin();
void update();
bool isOpen();
bool setPin(const char* pin);
}  // namespace UiMenu
