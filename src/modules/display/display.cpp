#include "display.h"

#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>
#include <cstring>
#include <stdio.h>

#include "../../../config/pins.h"
#include "../rtc_clock/rtc_clock.h"
#include "../schedule/schedule.h"

namespace {
Adafruit_ST7735* screen = nullptr;
uint32_t lastRefresh = 0;
const char* currentTitle = "";
const char* currentLine1 = "";
const char* currentLine2 = "";
bool homeMode = true;
Schedule::Snapshot currentPlan = {};

uint8_t maskForDay(uint8_t rtcDayOfWeek) {
  return static_cast<uint8_t>(1U << ((rtcDayOfWeek + 6U) % 7U));
}

const char* scheduledModeForDate(const Schedule::Snapshot& plan,
                                 uint8_t section, const DateTime& now);
const Schedule::Exception* exceptionForDate(
    const Schedule::Snapshot& plan, uint8_t section, const DateTime& now);

bool eventMatchesMode(const Schedule::Snapshot& plan,
                      const Schedule::Event& event,
                      const DateTime& candidateTime) {
  const Schedule::SectionMode& mode = plan.modes[event.section];
  const bool expired =
      mode.expiresAt != 0 && candidateTime.unixtime() >= mode.expiresAt;
  const Schedule::Exception* exception =
      exceptionForDate(plan, event.section, candidateTime);
  const bool exceptionApplies =
      exception != nullptr &&
      (mode.mode == Schedule::Mode::Normal || expired);
  if (!exceptionApplies &&
      (event.daysMask & maskForDay(candidateTime.dayOfTheWeek())) == 0) {
    return false;
  }
  if (exceptionApplies && exception->silent) return false;
  if (!expired && (mode.mode == Schedule::Mode::Silence ||
                   mode.mode == Schedule::Mode::Manual)) {
    return false;
  }
  const char* activeMode = scheduledModeForDate(
      plan, event.section, candidateTime);
  return strcmp(event.modeId, activeMode) == 0;
}

const char* namedMode(const Schedule::Snapshot& plan, uint8_t section,
                      const char* modeId) {
  for (uint8_t index = 0; index < plan.modeCount; ++index) {
    const Schedule::ScheduleMode& mode = plan.scheduleModes[index];
    if (mode.section == section && strcmp(mode.id, modeId) == 0) {
      return mode.name;
    }
  }
  return modeId;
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

const char* scheduledModeForDate(const Schedule::Snapshot& plan,
                                 uint8_t section, const DateTime& now) {
  const Schedule::SectionMode& mode = plan.modes[section];
  const bool expired =
      mode.expiresAt != 0 && now.unixtime() >= mode.expiresAt;
  const Schedule::Exception* exception =
      exceptionForDate(plan, section, now);
  if ((mode.mode == Schedule::Mode::Normal || expired) &&
      exception != nullptr) {
    return exception->silent ? "" : exception->modeId;
  }
  if (mode.mode == Schedule::Mode::Custom && !expired) return mode.modeId;
  return Schedule::modeForDay(plan, section, now.dayOfTheWeek());
}

const char* currentModeName(const Schedule::Snapshot& plan, uint8_t section,
                            const DateTime& now) {
  const Schedule::SectionMode& mode = plan.modes[section];
  if ((mode.mode == Schedule::Mode::Silence ||
       mode.mode == Schedule::Mode::Manual) &&
      (mode.expiresAt == 0 || now.unixtime() < mode.expiresAt)) {
    return Schedule::modeName(mode.mode);
  }
  const char* scheduledMode = scheduledModeForDate(plan, section, now);
  return scheduledMode[0] == '\0'
      ? "Ferie"
      : namedMode(plan, section, scheduledMode);
}

void drawNextBell(const Schedule::Snapshot& plan, const DateTime& now) {
  const Schedule::Event* next = nullptr;
  uint32_t nextTime = UINT32_MAX;
  const DateTime today(now.year(), now.month(), now.day(), 0, 0, 0);

  for (uint8_t index = 0; index < plan.eventCount; ++index) {
    const Schedule::Event& event = plan.events[index];
    if (!event.enabled || event.section >= Schedule::sectionCount) continue;
    const uint8_t hour = static_cast<uint8_t>((event.time[0] - '0') * 10 +
                                               event.time[1] - '0');
    const uint8_t minute = static_cast<uint8_t>((event.time[3] - '0') * 10 +
                                                 event.time[4] - '0');
    for (uint8_t dayOffset = 0; dayOffset < 8; ++dayOffset) {
      const DateTime candidate = today + TimeSpan(dayOffset, hour, minute, 0);
      if (candidate.unixtime() <= now.unixtime() ||
          !eventMatchesMode(plan, event, candidate)) {
        continue;
      }
      if (candidate.unixtime() < nextTime) {
        next = &event;
        nextTime = candidate.unixtime();
      }
      break;
    }
  }

  screen->setTextColor(ST77XX_CYAN);
  screen->setCursor(4, 84);
  if (next == nullptr) {
    screen->print("Prochaine: aucune");
    return;
  }
  const DateTime nextDate(nextTime);
  char timeText[18];
  snprintf(timeText, sizeof(timeText), "Suivante %02d:%02d",
           nextDate.hour(), nextDate.minute());
  screen->print(timeText);
  screen->setTextColor(ST77XX_WHITE);
  screen->setCursor(4, 96);
  screen->print(next->label);
}
}  // namespace

namespace Display {
bool begin() {
  SPI.begin(Pins::spiClock, Pins::spiMiso, Pins::spiMosi, Pins::tftCs);
  pinMode(Pins::tftBacklight, OUTPUT);
  digitalWrite(Pins::tftBacklight, HIGH);
  screen = new Adafruit_ST7735(Pins::tftCs, Pins::tftDc, Pins::tftReset);
  screen->initR(INITR_BLACKTAB);
  screen->setRotation(1);
  screen->fillScreen(ST77XX_BLACK);
  return true;
}

void showHome() {
  homeMode = true;
  lastRefresh = 0;
}

void showMenu(const char* title, const char* line1, const char* line2) {
  homeMode = false;
  currentTitle = title;
  currentLine1 = line1;
  currentLine2 = line2;
  lastRefresh = 0;
}

void showText(const char* title, const char* line) {
  showMenu(title, line, "");
}

void update() {
  const uint32_t now = millis();
  if (now - lastRefresh < 250) return;
  lastRefresh = now;
  if (screen == nullptr) return;

  screen->fillScreen(ST77XX_BLACK);
  screen->setTextWrap(false);
  screen->setTextSize(1);
  screen->setTextColor(ST77XX_CYAN);
  screen->setCursor(18, 4);
  screen->print("REGLEMENTAIRE VATSU");
  screen->drawLine(4, 16, 156, 16, ST77XX_WHITE);

  if (!homeMode) {
    screen->setTextColor(ST77XX_YELLOW);
    screen->setCursor(4, 24);
    screen->print(currentTitle);
    screen->setTextColor(ST77XX_WHITE);
    screen->setCursor(4, 48);
    screen->print(currentLine1);
    screen->setCursor(4, 62);
    screen->print(currentLine2);
    return;
  }

  const DateTime time = RtcClock::now();
  char dateText[12];
  char timeText[9];
  snprintf(dateText, sizeof(dateText), "%02d/%02d/%04d",
           time.day(), time.month(), time.year());
  snprintf(timeText, sizeof(timeText), "%02d:%02d:%02d",
           time.hour(), time.minute(), time.second());
  screen->setTextColor(ST77XX_YELLOW);
  screen->setCursor(4, 24);
  screen->print(dateText);
  screen->setTextSize(2);
  screen->setTextColor(ST77XX_GREEN);
  screen->setCursor(4, 42);
  screen->print(timeText);
  screen->setTextSize(1);
  Schedule::getSnapshot(currentPlan);
  const Schedule::Snapshot& plan = currentPlan;
  screen->setTextColor(ST77XX_WHITE);
  screen->setCursor(4, 68);
  screen->print("M:");
  char modeText[9];
  snprintf(modeText, sizeof(modeText), "%.7s", currentModeName(plan, 0, time));
  screen->print(modeText);
  screen->setCursor(58, 68);
  screen->print("P:");
  snprintf(modeText, sizeof(modeText), "%.7s", currentModeName(plan, 1, time));
  screen->print(modeText);
  screen->setCursor(112, 68);
  screen->print("S:");
  snprintf(modeText, sizeof(modeText), "%.7s", currentModeName(plan, 2, time));
  screen->print(modeText);
  drawNextBell(plan, time);
  screen->setTextColor(RtcClock::isAvailable() ? ST77XX_GREEN : ST77XX_RED);
  screen->setCursor(4, 110);
  screen->print(RtcClock::isAvailable() ? "RTC OK" : "RTC ABSENT");
}
}  // namespace Display
