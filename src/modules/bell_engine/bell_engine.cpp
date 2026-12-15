#include "bell_engine.h"

#include <RTClib.h>
#include <cstring>
#include <stdio.h>

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include "../../../config/settings.h"
#include "../buzzer/buzzer.h"
#include "../device_settings/device_settings.h"
#include "../relays/relays.h"
#include "../rtc_clock/rtc_clock.h"
#include "../schedule/schedule.h"
#include "../logger/logger.h"

namespace {
bool bellActive = false;
bool relayEnabled = false;
uint32_t relayStarted = 0;
uint32_t relayDuration = 0;
uint32_t normalDuration = 0;
uint32_t relayPhaseStarted = 0;
uint32_t activeDoublePulseMs = Settings::Bell::doublePulseMs;
uint32_t activeDoublePauseMs = Settings::Bell::doublePauseMs;
uint32_t toggleCommandMs = Settings::Bell::toggleCommandMs;
uint32_t toggleRingDurationMs = 0;
uint32_t togglePhaseStarted = 0;
uint32_t stopStartedAt = 0;
uint32_t stopToggleDurationMs = 0;
uint32_t stopButtonDurationMs = 0;
uint8_t relayPhase = 0;
uint8_t activeRelayMask = 0;
uint8_t toggleRelayMask = 0;
uint8_t knownToggleOnMask = 0;
uint8_t togglePhase = 0;
uint8_t activeSectionMask = 0;
uint8_t stoppingToggleMask = 0;
uint8_t stopButtonRelayMask = 0;
bool normalSequenceActive = false;
bool simulationMode = false;
bool emergencyActive = false;
bool stopSequenceActive = false;
bool toggleStopRequested = false;
bool pendingEmergency = false;
bool pendingEmergencyFromWeb = false;
Schedule::BellPattern activePattern = Schedule::BellPattern::Short;
uint32_t suppressedBootMinute = UINT32_MAX;
uint32_t seenClockRevision = 0;
uint32_t lastFiredDate[Schedule::maxEvents] = {};
uint32_t lastEventSignature[Schedule::maxEvents] = {};
uint32_t lastManualAt = 0;
bool hasManualRequest = false;
Schedule::Snapshot currentPlan = {};
SemaphoreHandle_t stateMutex = nullptr;

enum ToggleSequencePhase : uint8_t {
  ToggleInactive,
  ToggleStartPulse,
  ToggleWaitFirstRing,
  ToggleStopPulse,
  ToggleWaitGap,
  ToggleSecondStartPulse,
  ToggleWaitSecondRing,
  ToggleSecondStopPulse,
  ToggleComplete
};

uint8_t dayMask(uint8_t dayOfWeek) {
  return static_cast<uint8_t>(1U << ((dayOfWeek + 6U) % 7U));
}

uint32_t minuteKey(const DateTime& now) {
  return now.unixtime() / 60U;
}

uint32_t localDateKey(const DateTime& now) {
  return static_cast<uint32_t>(now.year()) * 10000U +
         static_cast<uint32_t>(now.month()) * 100U + now.day();
}

uint32_t eventSignature(const Schedule::Event& event) {
  uint32_t hash = 2166136261UL;
  const char* values[] = {event.time, event.modeId};
  hash = (hash ^ event.section) * 16777619UL;
  hash = (hash ^ event.daysMask) * 16777619UL;
  hash = (hash ^ static_cast<uint8_t>(event.enabled)) * 16777619UL;
  for (const char* value : values) {
    while (*value != '\0') hash = (hash ^ static_cast<uint8_t>(*value++)) * 16777619UL;
  }
  return hash;
}

const char* activeScheduleMode(const Schedule::Snapshot& plan,
                               uint8_t section, uint8_t rtcWeekday,
                               uint32_t currentTime) {
  const Schedule::SectionMode& mode = plan.modes[section];
  if (mode.mode == Schedule::Mode::Silence ||
      mode.mode == Schedule::Mode::Manual) return nullptr;
  const bool expired =
      mode.expiresAt != 0 && currentTime >= mode.expiresAt;
  if (mode.mode == Schedule::Mode::Custom && !expired) {
    return mode.modeId;
  }
  return Schedule::modeForDay(plan, section, rtcWeekday);
}

const Schedule::Exception* exceptionForDate(
    const Schedule::Snapshot& plan, uint8_t section, const DateTime& now) {
  char date[11];
  snprintf(date, sizeof(date), "%04d-%02d-%02d",
           now.year(), now.month(), now.day());
  for (uint8_t index = 0; index < plan.exceptionCount; ++index) {
    const Schedule::Exception& exception = plan.exceptions[index];
    if (exception.enabled && strcmp(exception.date, date) == 0 &&
        (exception.section == section ||
         exception.section == Schedule::allSections)) {
      return &exception;
    }
  }
  return nullptr;
}

void activateBell(uint8_t section, Schedule::BellPattern pattern,
                  uint32_t now, const char* label, const char* source,
                  bool simulate) {
  DeviceSettings::BellTimings timings = {
      Settings::Bell::shortRelayMs,
      Settings::Bell::longRelayMs,
      Settings::Bell::doublePulseMs,
      Settings::Bell::doublePauseMs,
      Settings::Bell::emergencyRelayMs,
      Settings::Bell::manualCooldownMs,
      Settings::Bell::toggleCommandMs,
      Settings::Bell::toggleRelayMask,
      Settings::Bell::stopRelaySection};
  DeviceSettings::getBellTimings(timings);
  if (!bellActive) {
    bellActive = true;
    emergencyActive = false;
    relayStarted = now;
    activeDoublePulseMs = timings.doublePulseMs;
    activeDoublePauseMs = timings.doublePauseMs;
    toggleCommandMs = timings.toggleCommandMs;
    normalDuration =
        pattern == Schedule::BellPattern::Long
            ? timings.longRelayMs
            : pattern == Schedule::BellPattern::Double
                  ? timings.doublePulseMs * 2U + timings.doublePauseMs
                  : timings.shortRelayMs;
    relayDuration = normalDuration;
    toggleRelayMask = 0;
    togglePhase = ToggleInactive;
    toggleStopRequested = false;
    toggleRingDurationMs = pattern == Schedule::BellPattern::Long
                               ? timings.longRelayMs
                               : pattern == Schedule::BellPattern::Double
                                     ? timings.doublePulseMs
                                     : timings.shortRelayMs;
    activePattern = pattern;
    simulationMode = simulate;
    relayEnabled = false;
    relayPhase = 0;
    relayPhaseStarted = now;
    normalSequenceActive = simulate;
    switch (pattern) {
      case Schedule::BellPattern::Long: Buzzer::play(Buzzer::Pattern::BellLong); break;
      case Schedule::BellPattern::Short: Buzzer::play(Buzzer::Pattern::BellShort); break;
      case Schedule::BellPattern::Double: Buzzer::play(Buzzer::Pattern::BellDouble); break;
    }
  }
  activeSectionMask |= static_cast<uint8_t>(1U << section);
  if (!simulate) {
    const uint8_t sectionMask = static_cast<uint8_t>(1U << section);
    activeRelayMask |= sectionMask;
    simulationMode = false;
    if ((timings.toggleRelayMask & sectionMask) != 0) {
      const bool startToggleSequence =
          (toggleRelayMask & sectionMask) == 0;
      toggleRelayMask |= sectionMask;
      if (startToggleSequence) {
        togglePhase = ToggleStartPulse;
        togglePhaseStarted = now;
        const uint32_t toggleDuration =
            activePattern == Schedule::BellPattern::Double
                ? toggleCommandMs * 4U + activeDoublePulseMs * 2U +
                      activeDoublePauseMs
                : toggleCommandMs * 2U + toggleRingDurationMs;
        if (toggleDuration > relayDuration) relayDuration = toggleDuration;
      }
      Relays::set(static_cast<Relays::Section>(section), true);
      knownToggleOnMask |= sectionMask;
    } else {
      normalSequenceActive = true;
      Relays::set(static_cast<Relays::Section>(section), true);
    }
    relayEnabled = true;
  }
  Logger::bell(section, simulate ? "simulation" : source, label);
}

void deactivateRelay() {
  for (uint8_t section = 0; section < Schedule::sectionCount; ++section) {
    if ((activeRelayMask & (1U << section)) != 0) {
      Relays::set(static_cast<Relays::Section>(section), false);
    }
  }
  activeRelayMask = 0;
  toggleRelayMask = 0;
  activeSectionMask = 0;
  togglePhase = ToggleInactive;
  normalSequenceActive = false;
  relayEnabled = false;
  simulationMode = false;
  bellActive = false;
  emergencyActive = false;
}

void setActiveRelays(bool enabled) {
  if (simulationMode) return;
  for (uint8_t section = 0; section < Schedule::sectionCount; ++section) {
    const uint8_t sectionMask = static_cast<uint8_t>(1U << section);
    if ((activeRelayMask & sectionMask) != 0 &&
        (toggleRelayMask & sectionMask) == 0) {
      Relays::set(static_cast<Relays::Section>(section), enabled);
    }
  }
  relayEnabled = enabled;
}

void setToggleRelays(bool enabled) {
  if (simulationMode) return;
  for (uint8_t section = 0; section < Schedule::sectionCount; ++section) {
    if ((toggleRelayMask & (1U << section)) != 0) {
      Relays::set(static_cast<Relays::Section>(section), enabled);
    }
  }
}

void updateToggleSequence(uint32_t now) {
  if (toggleRelayMask == 0 || togglePhase == ToggleInactive ||
      togglePhase == ToggleComplete) {
    return;
  }
  const uint32_t elapsed = now - togglePhaseStarted;
  switch (togglePhase) {
    case ToggleStartPulse:
      if (elapsed >= toggleCommandMs) {
        setToggleRelays(false);
        knownToggleOnMask |= toggleRelayMask;
        if (toggleStopRequested) {
          setToggleRelays(true);
          togglePhase = ToggleStopPulse;
        } else {
          togglePhase = ToggleWaitFirstRing;
        }
        togglePhaseStarted = now;
      }
      break;
    case ToggleWaitFirstRing:
      if (elapsed >= toggleRingDurationMs) {
        setToggleRelays(true);
        togglePhase = ToggleStopPulse;
        togglePhaseStarted = now;
      }
      break;
    case ToggleStopPulse:
      if (elapsed >= toggleCommandMs) {
        setToggleRelays(false);
        knownToggleOnMask &= static_cast<uint8_t>(~toggleRelayMask);
        togglePhase = !toggleStopRequested &&
                              activePattern == Schedule::BellPattern::Double
                          ? ToggleWaitGap
                          : ToggleComplete;
        togglePhaseStarted = now;
      }
      break;
    case ToggleWaitGap:
      if (elapsed >= activeDoublePauseMs) {
        if (toggleStopRequested) {
          togglePhase = ToggleComplete;
        } else {
          setToggleRelays(true);
          togglePhase = ToggleSecondStartPulse;
          togglePhaseStarted = now;
        }
      }
      break;
    case ToggleSecondStartPulse:
      if (elapsed >= toggleCommandMs) {
        setToggleRelays(false);
        knownToggleOnMask |= toggleRelayMask;
        if (toggleStopRequested) {
          setToggleRelays(true);
          togglePhase = ToggleSecondStopPulse;
        } else {
          togglePhase = ToggleWaitSecondRing;
        }
        togglePhaseStarted = now;
      }
      break;
    case ToggleWaitSecondRing:
      if (elapsed >= toggleRingDurationMs) {
        setToggleRelays(true);
        togglePhase = ToggleSecondStopPulse;
        togglePhaseStarted = now;
      }
      break;
    case ToggleSecondStopPulse:
      if (elapsed >= toggleCommandMs) {
        setToggleRelays(false);
        knownToggleOnMask &= static_cast<uint8_t>(~toggleRelayMask);
        togglePhase = ToggleComplete;
      }
      break;
    case ToggleInactive:
    case ToggleComplete:
      break;
  }
}

void updateStopSequence(uint32_t now) {
  if (!stopSequenceActive) return;
  const uint32_t elapsed = now - stopStartedAt;
  if (stoppingToggleMask != 0 && elapsed >= stopToggleDurationMs) {
    for (uint8_t section = 0; section < Schedule::sectionCount; ++section) {
      if ((stoppingToggleMask & (1U << section)) != 0) {
        Relays::set(static_cast<Relays::Section>(section), false);
      }
    }
    stoppingToggleMask = 0;
  }
  if (stopButtonRelayMask != 0 && elapsed >= stopButtonDurationMs) {
    for (uint8_t section = 0; section < Schedule::sectionCount; ++section) {
      if ((stopButtonRelayMask & (1U << section)) != 0) {
        Relays::set(static_cast<Relays::Section>(section), false);
      }
    }
    stopButtonRelayMask = 0;
  }
  stopSequenceActive = stoppingToggleMask != 0 || stopButtonRelayMask != 0;
}

void requestToggleStop(uint32_t now) {
  if (toggleRelayMask == 0) return;
  toggleStopRequested = true;
  switch (togglePhase) {
    case ToggleWaitFirstRing:
      setToggleRelays(true);
      togglePhase = ToggleStopPulse;
      togglePhaseStarted = now;
      break;
    case ToggleWaitGap:
      togglePhase = ToggleComplete;
      break;
    case ToggleWaitSecondRing:
      setToggleRelays(true);
      togglePhase = ToggleSecondStopPulse;
      togglePhaseStarted = now;
      break;
    case ToggleInactive:
    case ToggleStartPulse:
    case ToggleStopPulse:
    case ToggleSecondStartPulse:
    case ToggleSecondStopPulse:
    case ToggleComplete:
      break;
  }
}

void startEmergencySequence(const DeviceSettings::BellTimings& timings,
                            const char* source, uint32_t now) {
  if (RtcClock::isAvailable()) {
    suppressedBootMinute = minuteKey(RtcClock::now());
  }
  activeRelayMask = 7;
  activeSectionMask = 7;
  simulationMode = false;
  emergencyActive = true;
  relayPhase = 0;
  activePattern = Schedule::BellPattern::Short;
  toggleCommandMs = timings.toggleCommandMs;
  toggleRingDurationMs = timings.emergencyRelayMs;
  toggleRelayMask = timings.toggleRelayMask;
  togglePhase = toggleRelayMask != 0 ? ToggleStartPulse : ToggleInactive;
  toggleStopRequested = false;
  normalSequenceActive = (static_cast<uint8_t>(~toggleRelayMask) & 7U) != 0;
  relayStarted = now;
  normalDuration = timings.emergencyRelayMs;
  relayDuration = toggleRelayMask != 0
                      ? timings.emergencyRelayMs + toggleCommandMs * 2U
                      : normalDuration;
  relayPhaseStarted = now;
  togglePhaseStarted = now;
  for (uint8_t section = 0; section < Schedule::sectionCount; ++section) {
    const uint8_t sectionMask = static_cast<uint8_t>(1U << section);
    Relays::set(static_cast<Relays::Section>(section), true);
    if ((toggleRelayMask & sectionMask) != 0) {
      knownToggleOnMask |= sectionMask;
    }
  }
  relayEnabled = true;
  bellActive = true;
  Buzzer::play(Buzzer::Pattern::Emergency);
  Logger::modeChange("urgence", source, 7);
}
}  // namespace

namespace BellEngine {
void begin() {
  if (stateMutex == nullptr) stateMutex = xSemaphoreCreateMutex();
  if (stateMutex == nullptr) {
    Logger::add("sonnerie", "Mutex indisponible; moteur desactive");
    return;
  }
  bellActive = false;
  relayEnabled = false;
  activeRelayMask = 0;
  toggleRelayMask = 0;
  knownToggleOnMask = 0;
  toggleStopRequested = false;
  activeSectionMask = 0;
  normalSequenceActive = false;
  stopSequenceActive = false;
  pendingEmergency = false;
  for (uint8_t index = 0; index < Schedule::maxEvents; ++index) {
    lastFiredDate[index] = UINT32_MAX;
    lastEventSignature[index] = 0;
  }
  seenClockRevision = RtcClock::timeChangeRevision();
  if (RtcClock::isAvailable()) {
    suppressedBootMinute = minuteKey(RtcClock::now());
  }
}

void update(uint32_t now) {
  if (stateMutex == nullptr ||
      xSemaphoreTake(stateMutex, 0) != pdTRUE) {
    return;
  }
  const bool wasStopping = stopSequenceActive;
  updateStopSequence(now);
  if (wasStopping && !stopSequenceActive && RtcClock::isAvailable()) {
    suppressedBootMinute = minuteKey(RtcClock::now());
  }
  if (!stopSequenceActive && !bellActive && pendingEmergency) {
    DeviceSettings::BellTimings timings = {
        Settings::Bell::shortRelayMs,
        Settings::Bell::longRelayMs,
        Settings::Bell::doublePulseMs,
        Settings::Bell::doublePauseMs,
        Settings::Bell::emergencyRelayMs,
        Settings::Bell::manualCooldownMs,
        Settings::Bell::toggleCommandMs,
        Settings::Bell::toggleRelayMask,
        Settings::Bell::stopRelaySection};
    DeviceSettings::getBellTimings(timings);
    pendingEmergency = false;
    startEmergencySequence(timings,
                           pendingEmergencyFromWeb ? "web" : "bouton", now);
  }
  if (bellActive) {
    updateToggleSequence(now);
    if (normalSequenceActive) {
      if (activePattern == Schedule::BellPattern::Double) {
        if (relayPhase == 0 &&
            now - relayPhaseStarted >= activeDoublePulseMs) {
          setActiveRelays(false);
          relayPhase = 1;
          relayPhaseStarted = now;
        } else if (relayPhase == 1 &&
                   now - relayPhaseStarted >= activeDoublePauseMs) {
          setActiveRelays(true);
          relayPhase = 2;
          relayPhaseStarted = now;
        } else if (relayPhase == 2 &&
                   now - relayPhaseStarted >= activeDoublePulseMs) {
          setActiveRelays(false);
          normalSequenceActive = false;
        }
      } else if (now - relayStarted >= normalDuration) {
        setActiveRelays(false);
        normalSequenceActive = false;
      }
    }
    if (!normalSequenceActive &&
        (toggleRelayMask == 0 || togglePhase == ToggleComplete)) {
      deactivateRelay();
    }
  }
  if (!RtcClock::isAvailable() || !RtcClock::update()) {
    xSemaphoreGive(stateMutex);
    return;
  }

  const DateTime currentTime = RtcClock::now();
  const uint32_t key = minuteKey(currentTime);
  const uint32_t dateKey = localDateKey(currentTime);
  const uint32_t clockRevision = RtcClock::timeChangeRevision();
  if (clockRevision != seenClockRevision) {
    seenClockRevision = clockRevision;
    suppressedBootMinute = UINT32_MAX;
    Logger::add("horloge", "Correction RTC detectee; doublons du jour bloques");
  }
  Schedule::getSnapshot(currentPlan);
  Schedule::Snapshot& plan = currentPlan;
  bool modeExpired = false;
  for (uint8_t section = 0; section < Schedule::sectionCount; ++section) {
    Schedule::SectionMode& mode = plan.modes[section];
    if (mode.expiresAt == 0 || currentTime.unixtime() < mode.expiresAt) {
      continue;
    }
    mode.mode = Schedule::Mode::Normal;
    strlcpy(mode.modeId,
            Schedule::modeForDay(plan, section,
                                 currentTime.dayOfTheWeek()),
            sizeof(mode.modeId));
    mode.expiresAt = 0;
    modeExpired = true;
  }
  if (modeExpired) {
    Schedule::setModes(plan.modes);
    Logger::add("mode", "Expiration du mode temporaire; retour au planning");
  }
  const bool bellBusyAtStart = bellActive;
  const Schedule::Event* selectedEvent = nullptr;
  uint8_t dueEventCount = 0;
  for (uint8_t index = 0; index < plan.eventCount; ++index) {
    const Schedule::Event& event = plan.events[index];
    if (event.section >= Schedule::sectionCount) continue;
    const uint32_t signature = eventSignature(event);
    if (signature != lastEventSignature[index]) {
      lastEventSignature[index] = signature;
      lastFiredDate[index] = UINT32_MAX;
    }
    const Schedule::Exception* exception =
        exceptionForDate(plan, event.section, currentTime);
    const char* activeMode =
        activeScheduleMode(plan, event.section, currentTime.dayOfTheWeek(),
                           currentTime.unixtime());
    if (plan.modes[event.section].mode == Schedule::Mode::Normal &&
        exception != nullptr) {
      activeMode = exception->silent ? nullptr : exception->modeId;
    }
    const bool exceptionApplies =
        exception != nullptr &&
        plan.modes[event.section].mode == Schedule::Mode::Normal;
    if (stopSequenceActive || key == suppressedBootMinute || !event.enabled ||
        (!exceptionApplies &&
         (event.daysMask & dayMask(currentTime.dayOfTheWeek())) == 0) ||
        event.time[0] != (currentTime.hour() / 10 + '0') ||
        event.time[1] != (currentTime.hour() % 10 + '0') ||
        event.time[3] != (currentTime.minute() / 10 + '0') ||
        event.time[4] != (currentTime.minute() % 10 + '0') ||
        lastFiredDate[index] == dateKey ||
        activeMode == nullptr || strcmp(activeMode, event.modeId) != 0) {
      continue;
    }
    lastFiredDate[index] = dateKey;
    ++dueEventCount;
    if (!bellBusyAtStart &&
        (selectedEvent == nullptr ||
         event.section < selectedEvent->section)) {
      selectedEvent = &event;
    }
  }
  if (selectedEvent != nullptr) {
    activateBell(selectedEvent->section, selectedEvent->pattern, now,
                 selectedEvent->label, "auto", false);
  }
  if (dueEventCount > 1 || (bellBusyAtStart && dueEventCount > 0)) {
    Logger::add(
        "sonnerie",
        bellBusyAtStart
            ? "Sonneries simultanees ignorees: une sonnerie est deja active"
            : "Conflit horaire: une seule sonnerie prioritaire declenchee");
  }
  xSemaphoreGive(stateMutex);
}

bool getStatus(Status& output) {
  if (stateMutex == nullptr ||
      xSemaphoreTake(stateMutex, 0) != pdTRUE) {
    return false;
  }
  output.active = bellActive;
  output.simulation = simulationMode;
  output.emergency = emergencyActive;
  output.sectionMask = activeSectionMask;
  const uint32_t elapsed = millis() - relayStarted;
  output.remainingMs =
      bellActive && elapsed < relayDuration ? relayDuration - elapsed : 0;
  xSemaphoreGive(stateMutex);
  return true;
}

bool requestManual(uint8_t sectionMask, Schedule::BellPattern pattern,
                   const char* source, bool simulate) {
  if (stateMutex == nullptr ||
      static_cast<uint8_t>(pattern) >
          static_cast<uint8_t>(Schedule::BellPattern::Double)) {
    return false;
  }
  const char* safeSource =
      source != nullptr && strcmp(source, "web") == 0 ? "web" : "bouton";
  Schedule::SectionMode modes[Schedule::sectionCount] = {};
  Schedule::getModes(modes);
  uint8_t eligibleSections = 0;
  for (uint8_t section = 0; section < Schedule::sectionCount; ++section) {
    if ((sectionMask & (1U << section)) != 0 &&
        (simulate || modes[section].mode != Schedule::Mode::Silence)) {
      eligibleSections |= static_cast<uint8_t>(1U << section);
    }
  }
  if (eligibleSections == 0 ||
      xSemaphoreTake(stateMutex, portMAX_DELAY) != pdTRUE) {
    return false;
  }
  const uint32_t now = millis();
  DeviceSettings::BellTimings timings = {
      Settings::Bell::shortRelayMs,
      Settings::Bell::longRelayMs,
      Settings::Bell::doublePulseMs,
      Settings::Bell::doublePauseMs,
      Settings::Bell::emergencyRelayMs,
      Settings::Bell::manualCooldownMs,
      Settings::Bell::toggleCommandMs,
      Settings::Bell::toggleRelayMask,
      Settings::Bell::stopRelaySection};
  DeviceSettings::getBellTimings(timings);
  if (bellActive || stopSequenceActive ||
      (hasManualRequest && now - lastManualAt < timings.manualCooldownMs)) {
    xSemaphoreGive(stateMutex);
    return false;
  }
  lastManualAt = now;
  hasManualRequest = true;
  for (uint8_t section = 0; section < Schedule::sectionCount; ++section) {
    if ((eligibleSections & (1U << section)) == 0) continue;
    activateBell(section, pattern, now, "Manuelle", safeSource, simulate);
  }
  xSemaphoreGive(stateMutex);
  return true;
}

bool requestStop(const char* source) {
  if (stateMutex == nullptr ||
      xSemaphoreTake(stateMutex, portMAX_DELAY) != pdTRUE) {
    return false;
  }
  if (stopSequenceActive) {
    xSemaphoreGive(stateMutex);
    return true;
  }
  DeviceSettings::BellTimings timings = {
      Settings::Bell::shortRelayMs,
      Settings::Bell::longRelayMs,
      Settings::Bell::doublePulseMs,
      Settings::Bell::doublePauseMs,
      Settings::Bell::emergencyRelayMs,
      Settings::Bell::manualCooldownMs,
      Settings::Bell::toggleCommandMs,
      Settings::Bell::toggleRelayMask,
      Settings::Bell::stopRelaySection};
  DeviceSettings::getBellTimings(timings);
  bool relayWasOn = false;
  for (uint8_t section = 0; section < Schedule::sectionCount; ++section) {
    relayWasOn =
        relayWasOn || Relays::isEnabled(static_cast<Relays::Section>(section));
  }
  const bool wasActive =
      bellActive || stopSequenceActive || knownToggleOnMask != 0 || relayWasOn;
  Buzzer::stop();
  pendingEmergency = false;

  if (bellActive && toggleRelayMask != 0) {
    setActiveRelays(false);
    normalSequenceActive = false;
    requestToggleStop(millis());
  } else {
    if (bellActive) deactivateRelay();
    Relays::setAll(false);
    stoppingToggleMask = knownToggleOnMask;
    knownToggleOnMask &= static_cast<uint8_t>(~stoppingToggleMask);
  }
  stopButtonRelayMask =
      timings.stopRelaySection < Schedule::sectionCount
          ? static_cast<uint8_t>(1U << timings.stopRelaySection)
          : 0;
  stopButtonRelayMask &=
      static_cast<uint8_t>(~(stoppingToggleMask | toggleRelayMask));
  stopStartedAt = millis();
  stopToggleDurationMs = timings.toggleCommandMs;
  stopButtonDurationMs = timings.shortRelayMs;
  for (uint8_t section = 0; section < Schedule::sectionCount; ++section) {
    const uint8_t sectionMask = static_cast<uint8_t>(1U << section);
    if ((stoppingToggleMask & sectionMask) != 0 ||
        (stopButtonRelayMask & sectionMask) != 0) {
      Relays::set(static_cast<Relays::Section>(section), true);
    }
  }
  stopSequenceActive = stopSequenceActive || stoppingToggleMask != 0 ||
                       stopButtonRelayMask != 0;
  if (RtcClock::isAvailable()) {
    suppressedBootMinute = minuteKey(RtcClock::now());
  }
  Logger::add("sonnerie",
              source != nullptr && strcmp(source, "bouton") == 0
                  ? "Arret general demande par bouton"
                  : "Arret general demande depuis le Web");
  const bool started = wasActive || stopSequenceActive;
  xSemaphoreGive(stateMutex);
  return started;
}

void requestEmergency(const char* source) {
  DeviceSettings::BellTimings timings = {
      Settings::Bell::shortRelayMs,
      Settings::Bell::longRelayMs,
      Settings::Bell::doublePulseMs,
      Settings::Bell::doublePauseMs,
      Settings::Bell::emergencyRelayMs,
      Settings::Bell::manualCooldownMs,
      Settings::Bell::toggleCommandMs,
      Settings::Bell::toggleRelayMask,
      Settings::Bell::stopRelaySection};
  DeviceSettings::getBellTimings(timings);
  if (stateMutex == nullptr ||
      xSemaphoreTake(stateMutex, portMAX_DELAY) != pdTRUE) {
    return;
  }
  pendingEmergencyFromWeb =
      source != nullptr && strcmp(source, "web") == 0;
  Buzzer::stop();
  if (stopSequenceActive) {
    pendingEmergency = true;
    xSemaphoreGive(stateMutex);
    return;
  }
  if (bellActive && toggleRelayMask != 0) {
    setActiveRelays(false);
    normalSequenceActive = false;
    requestToggleStop(millis());
    pendingEmergency = true;
    xSemaphoreGive(stateMutex);
    return;
  }
  if (bellActive) deactivateRelay();
  Relays::setAll(false);
  if (knownToggleOnMask != 0) {
    stoppingToggleMask = knownToggleOnMask;
    knownToggleOnMask &= static_cast<uint8_t>(~stoppingToggleMask);
    stopButtonRelayMask = 0;
    stopStartedAt = millis();
    stopToggleDurationMs = timings.toggleCommandMs;
    for (uint8_t section = 0; section < Schedule::sectionCount; ++section) {
      if ((stoppingToggleMask & (1U << section)) != 0) {
        Relays::set(static_cast<Relays::Section>(section), true);
      }
    }
    stopSequenceActive = true;
    pendingEmergency = true;
    xSemaphoreGive(stateMutex);
    return;
  } else {
    pendingEmergency = false;
    startEmergencySequence(timings,
                           pendingEmergencyFromWeb ? "web" : "bouton",
                           millis());
  }
  xSemaphoreGive(stateMutex);
}
}  // namespace BellEngine
