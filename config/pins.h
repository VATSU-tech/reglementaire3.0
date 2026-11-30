#pragma once

#include <stdint.h>

namespace Pins {
constexpr uint8_t tftCs = 5;
constexpr uint8_t tftDc = 27;
constexpr uint8_t tftReset = 26;
constexpr uint8_t tftBacklight = 14;
constexpr uint8_t rtcSda = 21;
constexpr uint8_t rtcScl = 22;
constexpr uint8_t relayMaternelle = 16;
constexpr uint8_t relayPrimaire = 17;
constexpr uint8_t relaySecondaire = 25;
constexpr uint8_t ledGreen = 32;
constexpr uint8_t ledRed = 33;
constexpr uint8_t ledYellow = 2;
constexpr uint8_t ledBlue = 13;
constexpr uint8_t buttonPrevious = 34;
constexpr uint8_t buttonNext = 35;
constexpr uint8_t buttonOk = 36;
constexpr uint8_t buzzer = 4;
constexpr uint8_t spiClock = 18;
constexpr uint8_t spiMiso = 19;
constexpr uint8_t spiMosi = 23;
}  // namespace Pins
