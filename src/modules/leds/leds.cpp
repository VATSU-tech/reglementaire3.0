#include "leds.h"

#include <Arduino.h>

#include "../../../config/pins.h"
#include "../../../config/settings.h"

namespace {
bool readyState = false;
bool errorState = false;
bool specialState = false;
bool networkState = false;
bool yellowOn = false;
uint32_t lastBlink = 0;
}  // namespace

namespace Leds {
void begin() {
  pinMode(Pins::ledGreen, OUTPUT);
  pinMode(Pins::ledRed, OUTPUT);
  pinMode(Pins::ledYellow, OUTPUT);
  pinMode(Pins::ledBlue, OUTPUT);
  digitalWrite(Pins::ledGreen, LOW);
  digitalWrite(Pins::ledRed, LOW);
  digitalWrite(Pins::ledYellow, LOW);
  digitalWrite(Pins::ledBlue, LOW);
}

void setStatus(bool ready, bool error, bool specialMode, bool network) {
  readyState = ready;
  errorState = error;
  specialState = specialMode;
  networkState = network;
  digitalWrite(Pins::ledGreen, readyState ? HIGH : LOW);
  digitalWrite(Pins::ledRed, errorState ? HIGH : LOW);
  digitalWrite(Pins::ledBlue, networkState ? HIGH : LOW);
}

void update(uint32_t now) {
  if (!specialState) {
    yellowOn = false;
    digitalWrite(Pins::ledYellow, LOW);
    return;
  }
  if (now - lastBlink >= Settings::Led::blinkIntervalMs) {
    lastBlink = now;
    yellowOn = !yellowOn;
    digitalWrite(Pins::ledYellow, yellowOn ? HIGH : LOW);
  }
}
}  // namespace Leds
