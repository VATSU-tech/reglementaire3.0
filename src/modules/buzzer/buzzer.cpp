#include "buzzer.h"

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include "../../../config/pins.h"
#include "../../../config/settings.h"

namespace {
struct ToneStep {
  uint16_t frequency;
  uint16_t duration;
};

static_assert(Settings::Buzzer::emergencyToneCount > 0,
              "Le motif d'urgence doit contenir au moins un bip.");
constexpr uint8_t emergencyStepCapacity =
    Settings::Buzzer::emergencyToneCount * 2U - 1U;
constexpr uint8_t stepCapacity =
    emergencyStepCapacity > 3 ? emergencyStepCapacity : 3;
ToneStep steps[stepCapacity];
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
      steps[stepCount++] = {Settings::Buzzer::confirmationFrequencyHz,
                            Settings::Buzzer::confirmationDurationMs};
      break;
    case Pattern::Error:
      steps[stepCount++] = {Settings::Buzzer::errorFrequencyHz,
                            Settings::Buzzer::errorToneMs};
      steps[stepCount++] = {0, Settings::Buzzer::errorPauseMs};
      steps[stepCount++] = {Settings::Buzzer::errorFrequencyHz,
                            Settings::Buzzer::errorToneMs};
      break;
    case Pattern::BellShort:
      steps[stepCount++] = {Settings::Buzzer::shortFrequencyHz,
                            Settings::Buzzer::shortDurationMs};
      break;
    case Pattern::BellLong:
      steps[stepCount++] = {Settings::Buzzer::longFrequencyHz,
                            Settings::Buzzer::longDurationMs};
      break;
    case Pattern::BellDouble:
      steps[stepCount++] = {Settings::Buzzer::doubleFrequencyHz,
                            Settings::Buzzer::doublePulseMs};
      steps[stepCount++] = {0, Settings::Buzzer::doublePauseMs};
      steps[stepCount++] = {Settings::Buzzer::doubleFrequencyHz,
                            Settings::Buzzer::doublePulseMs};
      break;
    case Pattern::Emergency:
      for (uint8_t index = 0;
           index < Settings::Buzzer::emergencyToneCount; ++index) {
        steps[stepCount++] = {
            static_cast<uint16_t>(
                index % 2 == 0
                    ? Settings::Buzzer::emergencyHighFrequencyHz
                    : Settings::Buzzer::emergencyLowFrequencyHz),
            Settings::Buzzer::emergencyToneMs};
        if (index + 1U < Settings::Buzzer::emergencyToneCount) {
          steps[stepCount++] = {0, Settings::Buzzer::emergencyPauseMs};
        }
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
