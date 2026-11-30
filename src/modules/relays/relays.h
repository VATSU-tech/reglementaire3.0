#pragma once

#include <stdint.h>

namespace Relays {
enum class Section : uint8_t { Maternelle = 0, Primaire = 1, Secondaire = 2 };

void begin();
void set(Section section, bool enabled);
void setAll(bool enabled);
bool isEnabled(Section section);
}  // namespace Relays
