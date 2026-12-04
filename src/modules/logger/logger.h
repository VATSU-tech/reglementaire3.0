#pragma once

#include <stddef.h>
#include <stdint.h>

namespace Logger {
void begin();
void bell(uint8_t section, const char* source, const char* label = nullptr);
void modeChange(const char* mode, const char* source, uint8_t sectionMask);
void add(const char* category, const char* message);
size_t count();
bool read(size_t index, char* output, size_t capacity);
void clear();
}  // namespace Logger
