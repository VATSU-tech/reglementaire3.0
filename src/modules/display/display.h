#pragma once

namespace Display {
bool begin();
void showHome();
void showMenu(const char* title, const char* line1, const char* line2);
void showText(const char* title, const char* line);
void update();
}  // namespace Display
