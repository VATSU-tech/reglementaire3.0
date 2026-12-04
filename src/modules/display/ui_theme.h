#pragma once

#include <stdint.h>

namespace UiTheme {
constexpr uint16_t rgb565(uint8_t red, uint8_t green, uint8_t blue) {
  return static_cast<uint16_t>(((red & 0xF8U) << 8U) |
                               ((green & 0xFCU) << 3U) | (blue >> 3U));
}

constexpr uint16_t background = rgb565(6, 10, 18);
constexpr uint16_t panel = rgb565(14, 22, 36);
constexpr uint16_t panelRaised = rgb565(19, 31, 49);
constexpr uint16_t border = rgb565(30, 45, 68);
constexpr uint16_t cyan = rgb565(0, 229, 255);
constexpr uint16_t green = rgb565(0, 230, 118);
constexpr uint16_t amber = rgb565(255, 179, 0);
constexpr uint16_t coral = rgb565(255, 61, 87);
constexpr uint16_t slate = rgb565(107, 124, 147);
constexpr uint16_t white = rgb565(235, 243, 250);
constexpr uint16_t muted = rgb565(151, 167, 187);
}  // namespace UiTheme
