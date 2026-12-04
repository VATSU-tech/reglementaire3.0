#include "buzzer.h"

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include "../../../config/pins.h"

namespace {
struct ToneStep {
  uint16_t frequency;
  uint16_t duration;
};

ToneStep steps[8];
uint8_t stepCount = 0;
uint8_t stepIndex = 0;
uint32_t stepStarted = 0;
bool playing = false;
SemaphoreHandle_t buzzerMutex = nullptr;
}  // namespace

namespace Buzzer {
void begin() {
  buzzerMutex = xSemaphoreCreateMutex();
  pinMode(Pins::buzzer, OUTPUT);
  digitalWrite(Pins::buzzer, LOW);
}

void play(Pattern pattern) {
  if (buzzerMutex == nullptr) return;
  xSemaphoreTake(buzzerMutex, portMAX_DELAY);
  stepCount = 0;
  stepIndex = 0;
  switch (pattern) {
    case Pattern::Confirm:
      steps[stepCount++] = {1800, 90};
      break;
    case Pattern::Error:
      steps[stepCount++] = {500, 140};
      steps[stepCount++] = {0, 70};
      steps[stepCount++] = {500, 140};
      break;
    case Pattern::BellShort:
      steps[stepCount++] = {1300, 250};
      break;
    case Pattern::BellLong:
      steps[stepCount++] = {1300, 900};
      break;
    case Pattern::BellDouble:
      steps[stepCount++] = {1300, 250};
      steps[stepCount++] = {0, 180};
      steps[stepCount++] = {1300, 250};
      break;
    case Pattern::Emergency:
      for (uint8_t index = 0; index < 4; ++index) {
        steps[stepCount++] = {static_cast<uint16_t>(index % 2 == 0 ? 1900 : 700), 180};
        if (index < 3) steps[stepCount++] = {0, 80};
      }
      break;
  }
  stepStarted = millis();
  playing = stepCount > 0;
  if (playing && steps[0].frequency != 0) {
    tone(Pins::buzzer, steps[0].frequency);
  } else {
    noTone(Pins::buzzer);
  }
  xSemaphoreGive(buzzerMutex);
}

void update(uint32_t now) {
  if (buzzerMutex == nullptr) return;
  xSemaphoreTake(buzzerMutex, portMAX_DELAY);
  if (!playing || now - stepStarted < steps[stepIndex].duration) {
    xSemaphoreGive(buzzerMutex);
    return;
  }
  stepStarted = now;
  ++stepIndex;
  if (stepIndex >= stepCount) {
    playing = false;
    noTone(Pins::buzzer);
    xSemaphoreGive(buzzerMutex);
    return;
  }
  if (steps[stepIndex].frequency == 0) {
    noTone(Pins::buzzer);
  } else {
    tone(Pins::buzzer, steps[stepIndex].frequency);
  }
  xSemaphoreGive(buzzerMutex);
}
}  // namespace Buzzer
