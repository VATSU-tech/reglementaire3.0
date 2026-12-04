#include "bell_engine.h"

#include <RTClib.h>
#include <cstring>
#include <stdio.h>

#include "../buzzer/buzzer.h"
#include "../relays/relays.h"
#include "../rtc_clock/rtc_clock.h"
#include "../schedule/schedule.h"
#include "../logger/logger.h"

namespace {
bool simulation = false;
bool bellActive = false;
bool relayEnabled = false;
uint32_t relayStarted = 0;
uint32_t relayDuration = 0;
uint32_t suppressedBootMinute = UINT32_MAX;
uint32_t seenClockRevision = 0;
uint32_t lastFiredDate[Schedule::maxEvents] = {};
uint32_t lastEventSignature[Schedule::maxEvents] = {};
uint32_t lastManualAt = 0;
constexpr uint32_t manualCooldownMs = 1000;
Schedule::Snapshot currentPlan = {};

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
                  uint32_t now, const char* label, const char* source) {
  bellActive = true;
  relayEnabled = !simulation;
  relayStarted = now;
  relayDuration = pattern == Schedule::BellPattern::Long ? 900U : 300U;
  if (!simulation) {
    Relays::set(static_cast<Relays::Section>(section), true);
  }
  switch (pattern) {
    case Schedule::BellPattern::Long: Buzzer::play(Buzzer::Pattern::BellLong); break;
    case Schedule::BellPattern::Short: Buzzer::play(Buzzer::Pattern::BellShort); break;
    case Schedule::BellPattern::Double: Buzzer::play(Buzzer::Pattern::BellDouble); break;
  }
  Logger::bell(section, simulation ? "simulation" : source, label);
}

void deactivateRelay() {
  if (relayEnabled) {
    Relays::setAll(false);
    relayEnabled = false;
  }
  bellActive = false;
}
}  // namespace

namespace BellEngine {
void begin() {
  bellActive = false;
  relayEnabled = false;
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
  if (bellActive && now - relayStarted >= relayDuration) deactivateRelay();
  if (!RtcClock::isAvailable() || !RtcClock::update()) return;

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
    if (key == suppressedBootMinute || !event.enabled ||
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
    activateBell(event.section, event.pattern, now, event.label, "auto");
  }
}

bool requestManual(uint8_t sectionMask) {
  const uint32_t now = millis();
  if (sectionMask == 0 || bellActive || now - lastManualAt < manualCooldownMs) {
    return false;
  }
  lastManualAt = now;
  Schedule::SectionMode modes[Schedule::sectionCount] = {};
  Schedule::getModes(modes);
  bool requested = false;
  for (uint8_t section = 0; section < Schedule::sectionCount; ++section) {
    if ((sectionMask & (1U << section)) == 0 ||
        modes[section].mode == Schedule::Mode::Silence) continue;
    activateBell(section, Schedule::BellPattern::Short, now, "Manuelle",
                 "bouton");
    requested = true;
  }
  return requested;
}

void requestEmergency() {
  if (bellActive) deactivateRelay();
  Buzzer::play(Buzzer::Pattern::Emergency);
  if (!simulation) Relays::setAll(true);
  relayEnabled = !simulation;
  bellActive = true;
  relayStarted = millis();
  relayDuration = 3000;
  Logger::modeChange("urgence", "bouton", 7);
}

void setSimulation(bool enabled) { simulation = enabled; }
}  // namespace BellEngine
