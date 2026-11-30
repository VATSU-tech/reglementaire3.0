#include "bell_engine.h"

#include <RTClib.h>
#include <cstring>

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
uint32_t lastMinuteKey[Schedule::sectionCount] = {UINT32_MAX, UINT32_MAX,
                                                    UINT32_MAX};
uint32_t lastManualAt = 0;
constexpr uint32_t manualCooldownMs = 1000;

uint8_t dayMask(uint8_t dayOfWeek) {
  return static_cast<uint8_t>(1U << ((dayOfWeek + 6U) % 7U));
}

uint32_t minuteKey(const DateTime& now) {
  return now.unixtime() / 60U;
}

bool modeAllows(const Schedule::SectionMode& mode, const char* profile,
                uint32_t currentTime) {
  if (mode.mode == Schedule::Mode::Silence ||
      mode.mode == Schedule::Mode::Manual) return false;
  if (mode.expiresAt != 0 && currentTime >= mode.expiresAt) return true;
  if (mode.mode == Schedule::Mode::Special) {
    return strcmp(mode.profile, profile) == 0;
  }
  return strcmp(profile, "normal") == 0;
}

void activateBell(uint8_t section, Schedule::BellPattern pattern,
                  uint32_t now) {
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
  Logger::bell(section, simulation ? "simulation" : "auto");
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
}

void update(uint32_t now) {
  if (bellActive && now - relayStarted >= relayDuration) deactivateRelay();
  if (!RtcClock::isAvailable() || !RtcClock::update()) return;

  const DateTime currentTime = RtcClock::now();
  const uint32_t key = minuteKey(currentTime);
  const uint8_t today = dayMask(currentTime.dayOfTheWeek());
  const Schedule::Snapshot plan = Schedule::getSnapshot();
  for (uint8_t index = 0; index < plan.eventCount; ++index) {
    const Schedule::Event& event = plan.events[index];
    if (!event.enabled || (event.daysMask & today) == 0 ||
        event.time[0] != (currentTime.hour() / 10 + '0') ||
        event.time[1] != (currentTime.hour() % 10 + '0') ||
        event.time[3] != (currentTime.minute() / 10 + '0') ||
        event.time[4] != (currentTime.minute() % 10 + '0') ||
        lastMinuteKey[event.section] == key ||
        !modeAllows(plan.modes[event.section], event.profile,
                    currentTime.unixtime())) {
      continue;
    }
    lastMinuteKey[event.section] = key;
    activateBell(event.section, event.pattern, now);
  }
}

bool requestManual(uint8_t sectionMask) {
  const uint32_t now = millis();
  if (sectionMask == 0 || bellActive || now - lastManualAt < manualCooldownMs) {
    return false;
  }
  lastManualAt = now;
  const Schedule::Snapshot plan = Schedule::getSnapshot();
  bool requested = false;
  for (uint8_t section = 0; section < Schedule::sectionCount; ++section) {
    if ((sectionMask & (1U << section)) == 0 ||
        plan.modes[section].mode == Schedule::Mode::Silence) continue;
    activateBell(section, Schedule::BellPattern::Short, now);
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
