#include "leds.h"

#include <Arduino.h>

#include "../../../config/pins.h"
#include "../../../config/settings.h"
#include "../buzzer/buzzer.h"

namespace {
bool readyState = false;
bool warningState = false;
bool specialState = false;
bool wifiState = false;
bool accessPointState = false;
bool bellState = false;
bool yellowOn = false;
bool blueOn = false;
uint32_t lastYellowChange = 0;
uint32_t lastBlueChange = 0;
uint32_t lastWarningBeep = 0;
}  // namespace

namespace Leds {
void begin() {
  pinMode(Pins::ledGreen, OUTPUT);
  pinMode(Pins::ledRed, OUTPUT);
  pinMode(Pins::ledYellow, OUTPUT);
  pinMode(Pins::ledBlue, OUTPUT);
  digitalWrite(Pins::ledGreen, LOW);
  digitalWrite(Pins::ledRed, HIGH);
  digitalWrite(Pins::ledYellow, LOW);
  digitalWrite(Pins::ledBlue, LOW);
}

void setStatus(bool ready, bool warning, bool specialMode, bool wifiConnected,
               bool accessPoint, bool bellActive) {
  readyState = ready;
  warningState = warning;
  specialState = specialMode;
  wifiState = wifiConnected;
  accessPointState = accessPoint;
  bellState = bellActive;
}

void update(uint32_t now) {
  digitalWrite(Pins::ledRed, HIGH);
  digitalWrite(Pins::ledGreen, readyState ? HIGH : LOW);

  if (!warningState && !specialState) {
    yellowOn = false;
    digitalWrite(Pins::ledYellow, LOW);
  } else if (now - lastYellowChange >=
             (warningState ? Settings::Led::blinkIntervalMs
                           : Settings::Led::specialModeBlinkIntervalMs)) {
    lastYellowChange = now;
    yellowOn = !yellowOn;
    digitalWrite(Pins::ledYellow, yellowOn ? HIGH : LOW);
  }

  if (wifiState) {
    blueOn = true;
    digitalWrite(Pins::ledBlue, HIGH);
  } else if (accessPointState) {
    if (now - lastBlueChange >= Settings::Led::accessPointBlinkIntervalMs) {
      lastBlueChange = now;
      blueOn = !blueOn;
      digitalWrite(Pins::ledBlue, blueOn ? HIGH : LOW);
    }
  } else {
    blueOn = false;
    digitalWrite(Pins::ledBlue, LOW);
  }

  if (warningState && !bellState &&
      now - lastWarningBeep >= Settings::Buzzer::warningIntervalMs) {
    if (Buzzer::playWarning()) lastWarningBeep = now;
  } else if (bellState) {
    lastWarningBeep = now;
  }
}
}  // namespace Leds
