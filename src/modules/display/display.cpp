#include "display.h"

#include <Arduino.h>
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>
#include <cstring>
#include <new>
#include <stdio.h>

#include "../../../config/pins.h"
#include "../../../config/settings.h"
#include "../../../config/version.h"
#include "../bell_engine/bell_engine.h"
#include "../network/network.h"
#include "../rtc_clock/rtc_clock.h"
#include "../schedule/schedule.h"
#include "ui_theme.h"

namespace {
constexpr int16_t screenWidth = 160;
constexpr int16_t screenHeight = 128;
constexpr uint8_t maxListItems = Schedule::maxModes;
constexpr size_t listItemLength = Schedule::labelLength;
constexpr uint16_t redrawIntervalMs = Settings::Ui::displayRefreshMs;
constexpr uint16_t toastDurationMs = Settings::Ui::toastDurationMs;

enum class View : uint8_t { Home, Text, List, Pin };

Adafruit_ST7735* screen = nullptr;
GFXcanvas16* canvas = nullptr;
View currentView = View::Home;
View lastRenderedView = View::Home;
bool dirty = true;
bool clearListArea = true;
bool locked = false;
bool toastVisible = false;
bool toastSuccess = false;
bool rtcAvailable = false;
bool rtcLowBattery = false;
bool wifiConnected = false;
bool apMode = false;
uint32_t toastStarted = 0;
uint32_t lastRenderedSecond = UINT32_MAX;
uint32_t lastRenderMs = 0;
uint8_t selectedItem = 0;
uint8_t itemCount = 0;
uint8_t pinCursor = 0;
bool pinLocked = false;
char titleText[32] = {};
char primaryText[64] = {};
char secondaryText[64] = {};
char pinDigits[5] = "0000";
char (*listItems)[listItemLength] = nullptr;
Schedule::Snapshot currentPlan = {};

Adafruit_GFX* drawingSurface() {
  return canvas != nullptr ? static_cast<Adafruit_GFX*>(canvas)
                           : static_cast<Adafruit_GFX*>(screen);
}

void copyText(char* target, size_t capacity, const char* source) {
  if (capacity == 0) return;
  strlcpy(target, source != nullptr ? source : "", capacity);
}

void drawText(int16_t x, int16_t y, const char* text, uint16_t color,
              uint8_t size = 1) {
  Adafruit_GFX* gfx = drawingSurface();
  gfx->setTextSize(size);
  gfx->setTextColor(color);
  gfx->setTextWrap(false);
  gfx->setCursor(x, y);
  gfx->print(text != nullptr ? text : "");
}

void drawFittedText(int16_t x, int16_t y, int16_t maxWidth,
                    const char* text, uint16_t color, uint8_t size = 1) {
  char fitted[64];
  copyText(fitted, sizeof(fitted), text);
  const size_t maxCharacters =
      static_cast<size_t>(maxWidth / (6 * static_cast<int16_t>(size)));
  if (strlen(fitted) > maxCharacters) {
    if (maxCharacters <= 3) {
      fitted[maxCharacters] = '\0';
    } else {
      fitted[maxCharacters - 3] = '.';
      fitted[maxCharacters - 2] = '.';
      fitted[maxCharacters - 1] = '.';
      fitted[maxCharacters] = '\0';
    }
  }
  drawText(x, y, fitted, color, size);
}

void drawClockIcon(int16_t x, int16_t y, uint16_t color) {
  Adafruit_GFX* gfx = drawingSurface();
  gfx->drawCircle(x, y, 4, color);
  gfx->drawLine(x, y, x, y - 2, color);
  gfx->drawLine(x, y, x + 2, y + 1, color);
}

void drawWifiIcon(int16_t x, int16_t y, uint16_t color) {
  Adafruit_GFX* gfx = drawingSurface();
  gfx->drawLine(x - 5, y - 2, x, y - 6, color);
  gfx->drawLine(x, y - 6, x + 5, y - 2, color);
  gfx->drawLine(x - 3, y + 1, x, y - 1, color);
  gfx->drawLine(x, y - 1, x + 3, y + 1, color);
  gfx->fillCircle(x, y + 4, 1, color);
}

void drawLockIcon(int16_t x, int16_t y, uint16_t color) {
  Adafruit_GFX* gfx = drawingSurface();
  gfx->drawRoundRect(x - 5, y - 1, 10, 8, 2, color);
  gfx->drawRoundRect(x - 3, y - 6, 6, 7, 3, color);
  gfx->fillCircle(x, y + 2, 1, color);
}

void drawBellIcon(int16_t x, int16_t y, uint16_t color) {
  Adafruit_GFX* gfx = drawingSurface();
  gfx->drawLine(x - 5, y + 4, x - 4, y - 1, color);
  gfx->drawLine(x - 4, y - 1, x - 2, y - 4, color);
  gfx->drawLine(x - 2, y - 4, x + 2, y - 4, color);
  gfx->drawLine(x + 2, y - 4, x + 4, y - 1, color);
  gfx->drawLine(x + 4, y - 1, x + 5, y + 4, color);
  gfx->drawLine(x - 6, y + 4, x + 6, y + 4, color);
  gfx->fillCircle(x, y + 6, 1, color);
}

uint16_t activeStatusColor() {
  if (!RtcClock::isAvailable()) return UiTheme::coral;
  return RtcClock::hasLowBattery() ? UiTheme::amber : UiTheme::green;
}

void drawStatusBar() {
  Adafruit_GFX* gfx = drawingSurface();
  gfx->fillRect(0, 0, screenWidth, 17, UiTheme::panel);
  drawText(5, 5, SCHOOL_NAME, UiTheme::cyan);
  gfx->drawFastHLine(4, 16, 152, UiTheme::border);

  const uint16_t rtcColor = activeStatusColor();
  const bool connected = Network::isWifiConnected();
  const bool accessPoint = Network::isAccessPointMode();
  const uint16_t wifiColor =
      connected ? UiTheme::green
                : accessPoint ? UiTheme::amber : UiTheme::slate;
  drawClockIcon(88, 8, rtcColor);
  drawWifiIcon(111, 8, wifiColor);
  drawText(119, 4, accessPoint ? "AP" : connected ? "W" : "-", wifiColor);
  if (locked) drawLockIcon(141, 8, UiTheme::coral);
}

uint8_t weekdayMask(uint8_t rtcWeekday) {
  return static_cast<uint8_t>(1U << ((rtcWeekday + 6U) % 7U));
}

const Schedule::Exception* exceptionForDate(
    const Schedule::Snapshot& plan, uint8_t section, const DateTime& date) {
  char dateText[11];
  snprintf(dateText, sizeof(dateText), "%04d-%02d-%02d",
           date.year(), date.month(), date.day());
  for (uint8_t index = 0; index < plan.exceptionCount; ++index) {
    const Schedule::Exception& exception = plan.exceptions[index];
    if (exception.enabled && strcmp(exception.date, dateText) == 0 &&
        (exception.section == section ||
         exception.section == Schedule::allSections)) {
      return &exception;
    }
  }
  return nullptr;
}

const char* scheduledModeForDate(const Schedule::Snapshot& plan,
                                 uint8_t section, const DateTime& date) {
  const Schedule::SectionMode& mode = plan.modes[section];
  const bool expired =
      mode.expiresAt != 0 && date.unixtime() >= mode.expiresAt;
  const Schedule::Exception* exception =
      exceptionForDate(plan, section, date);
  if ((mode.mode == Schedule::Mode::Normal || expired) &&
      exception != nullptr) {
    return exception->silent ? "" : exception->modeId;
  }
  if (mode.mode == Schedule::Mode::Custom && !expired) return mode.modeId;
  return Schedule::modeForDay(plan, section, date.dayOfTheWeek());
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

const char* currentModeName(const Schedule::Snapshot& plan, uint8_t section,
                            const DateTime& now) {
  const Schedule::SectionMode& mode = plan.modes[section];
  const bool expired =
      mode.expiresAt != 0 && now.unixtime() >= mode.expiresAt;
  if (!expired && mode.mode == Schedule::Mode::Silence) return "SIL";
  if (!expired && mode.mode == Schedule::Mode::Manual) return "MAN";
  const char* modeId = scheduledModeForDate(plan, section, now);
  if (modeId[0] == '\0') return "FERIE";
  return strcmp(modeId, "normal") == 0 ? "AUTO"
                                       : namedMode(plan, section, modeId);
}

uint16_t currentModeColor(const Schedule::Snapshot& plan, uint8_t section,
                          const DateTime& now) {
  const Schedule::SectionMode& mode = plan.modes[section];
  const bool expired =
      mode.expiresAt != 0 && now.unixtime() >= mode.expiresAt;
  if (!expired && mode.mode == Schedule::Mode::Silence) return UiTheme::coral;
  if (!expired && mode.mode == Schedule::Mode::Manual) return UiTheme::slate;
  const char* modeId = scheduledModeForDate(plan, section, now);
  if (modeId[0] == '\0') return UiTheme::coral;
  if (strcmp(modeId, "normal") == 0) return UiTheme::green;
  return UiTheme::amber;
}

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
      (event.daysMask & weekdayMask(candidateTime.dayOfTheWeek())) == 0) {
    return false;
  }
  if (exceptionApplies && exception->silent) return false;
  if (!expired && (mode.mode == Schedule::Mode::Silence ||
                   mode.mode == Schedule::Mode::Manual)) {
    return false;
  }
  return strcmp(event.modeId, scheduledModeForDate(
                                  plan, event.section, candidateTime)) == 0;
}

const Schedule::Event* findNextEvent(const Schedule::Snapshot& plan,
                                     const DateTime& now,
                                     uint32_t& nextEpoch) {
  const Schedule::Event* next = nullptr;
  nextEpoch = UINT32_MAX;
  const DateTime today(now.year(), now.month(), now.day(), 0, 0, 0);
  for (uint8_t index = 0; index < plan.eventCount; ++index) {
    const Schedule::Event& event = plan.events[index];
    if (!event.enabled || event.section >= Schedule::sectionCount) continue;
    const uint8_t hour =
        static_cast<uint8_t>((event.time[0] - '0') * 10 + event.time[1] - '0');
    const uint8_t minute = static_cast<uint8_t>(
        (event.time[3] - '0') * 10 + event.time[4] - '0');
    for (uint8_t dayOffset = 0; dayOffset < 8; ++dayOffset) {
      const DateTime candidate =
          today + TimeSpan(dayOffset, hour, minute, 0);
      if (candidate.unixtime() <= now.unixtime() ||
          !eventMatchesMode(plan, event, candidate)) {
        continue;
      }
      if (candidate.unixtime() < nextEpoch) {
        next = &event;
        nextEpoch = candidate.unixtime();
      }
      break;
    }
  }
  return next;
}

const char* nextBellHeader(const DateTime& now, const DateTime& nextTime,
                           uint16_t& color) {
  const DateTime todayMidnight(now.year(), now.month(), now.day(), 0, 0, 0);
  const DateTime nextMidnight(nextTime.year(), nextTime.month(), nextTime.day(),
                              0, 0, 0);
  const uint32_t dayDiff =
      (nextMidnight.unixtime() - todayMidnight.unixtime()) / 86400UL;
  if (dayDiff == 0) {
    color = UiTheme::muted;
    return "PROCHAINE";
  }
  color = UiTheme::amber;
  if (dayDiff == 1) {
    return "A DEMAIN";
  }
  const uint8_t todayDow = now.dayOfTheWeek();
  const uint8_t nextDow = nextTime.dayOfTheWeek();
  if (dayDiff <= 3 && (todayDow == 5 || todayDow == 6) && nextDow == 1) {
    return "BON WEEKEND";
  }
  static const char* nextDayLabels[] = {
      "A DIMANCHE", "A LUNDI", "A MARDI", "A MERCREDI",
      "A JEUDI", "A VENDREDI", "A SAMEDI"};
  if (dayDiff <= 7 && nextDow < 7) {
    return nextDayLabels[nextDow];
  }
  return "PROCHAINE";
}

void drawNextBellMessage(const char* message, uint16_t color) {
  const size_t length = strlen(message);
  uint8_t textSize = 3;
  while (textSize > 1 && length * 6U * textSize > 140U) {
    --textSize;
  }
  const int16_t textWidth =
      static_cast<int16_t>(length * 6U * textSize - textSize);
  const int16_t textHeight = static_cast<int16_t>(8U * textSize);
  const int16_t x = static_cast<int16_t>(4 + (152 - textWidth) / 2);
  const int16_t y = static_cast<int16_t>(86 + (38 - textHeight) / 2);
  drawText(x, y, message, color, textSize);
}

void drawDashboard(const DateTime& now) {
  Adafruit_GFX* gfx = drawingSurface();
  Schedule::getSnapshot(currentPlan);
  const Schedule::Snapshot& plan = currentPlan;

  gfx->fillRoundRect(4, 21, 152, 37, 5, UiTheme::panel);
  gfx->drawRoundRect(4, 21, 152, 37, 5, UiTheme::border);
  char timeText[6];
  snprintf(timeText, sizeof(timeText), "%02d:%02d",
           now.hour(), now.minute());
  gfx->setTextSize(3);
  gfx->setTextColor(UiTheme::white);
  gfx->setTextWrap(false);
  gfx->setCursor(34, 24);
  gfx->print(timeText);

  char secondsText[4];
  snprintf(secondsText, sizeof(secondsText), ":%02d", now.second());
  drawText(124, 37, secondsText, UiTheme::cyan, 1);
  static const char* weekdays[] = {
      "DIM", "LUN", "MAR", "MER", "JEU", "VEN", "SAM"};
  char dateText[24];
  if (!RtcClock::isAvailable()) {
    copyText(dateText, sizeof(dateText), "RTC ABSENT - Planning");
    drawText(8, 48, dateText, UiTheme::coral);
  } else if (RtcClock::hasLowBattery()) {
    copyText(dateText, sizeof(dateText), "PILE RTC FAIBLE");
    drawText(8, 48, dateText, UiTheme::amber);
  } else {
    snprintf(dateText, sizeof(dateText), "%s %02d/%02d/%04d",
             weekdays[now.dayOfTheWeek()], now.day(), now.month(), now.year());
    drawText(8, 48, dateText, UiTheme::muted);
  }

  static const char initials[Schedule::sectionCount] = {'M', 'P', 'S'};
  for (uint8_t section = 0; section < Schedule::sectionCount; ++section) {
    const int16_t x = static_cast<int16_t>(4 + section * 51);
    const uint16_t color = RtcClock::isAvailable()
                               ? currentModeColor(plan, section, now)
                               : UiTheme::coral;
    gfx->fillRoundRect(x, 62, 49, 20, 4, UiTheme::panel);
    gfx->drawRoundRect(x, 62, 49, 20, 4, UiTheme::border);
    char initial[2] = {initials[section], '\0'};
    drawText(x + 4, 68, initial, color);
    const char* name = RtcClock::isAvailable()
                           ? currentModeName(plan, section, now)
                           : "RTC ERR";
    drawFittedText(x + 14, 68, 32, name, color);
  }

  gfx->fillRoundRect(4, 86, 152, 38, 5, UiTheme::panel);
  gfx->drawRoundRect(4, 86, 152, 38, 5, UiTheme::border);
  if (!RtcClock::isAvailable()) {
    drawNextBellMessage("RTC ABSENTE", UiTheme::coral);
    return;
  }
  uint32_t nextEpoch;
  const Schedule::Event* next = findNextEvent(plan, now, nextEpoch);
  if (next == nullptr) {
    drawNextBellMessage("AUCUNE SONNERIE", UiTheme::slate);
    return;
  }
  const DateTime nextTime(nextEpoch);
  uint16_t headerColor = UiTheme::muted;
  const char* header = nextBellHeader(now, nextTime, headerColor);
  drawNextBellMessage(header, headerColor);
}

void drawTextView() {
  Adafruit_GFX* gfx = drawingSurface();
  gfx->fillRoundRect(4, 25, 152, 78, 5, UiTheme::panel);
  gfx->drawRoundRect(4, 25, 152, 78, 5, UiTheme::border);
  drawFittedText(10, 31, 140, titleText, UiTheme::cyan);
  gfx->drawFastHLine(10, 44, 140, UiTheme::border);
  drawFittedText(10, 54, 140, primaryText, UiTheme::white, 2);
  drawFittedText(10, 82, 140, secondaryText, UiTheme::muted);
}

void drawListView() {
  Adafruit_GFX* gfx = drawingSurface();
  if (canvas == nullptr && clearListArea) {
    gfx->fillRect(0, 17, screenWidth, screenHeight - 17,
                  UiTheme::background);
  }
  drawFittedText(6, 22, 145, titleText, UiTheme::cyan);
  const uint8_t visibleCount = itemCount < 3 ? itemCount : 3;
  uint8_t first = selectedItem > 1 ? static_cast<uint8_t>(selectedItem - 1) : 0;
  if (first + visibleCount > itemCount && itemCount > visibleCount) {
    first = static_cast<uint8_t>(itemCount - visibleCount);
  }
  for (uint8_t row = 0; row < visibleCount; ++row) {
    const uint8_t itemIndex = static_cast<uint8_t>(first + row);
    const int16_t y = static_cast<int16_t>(38 + row * 22);
    const bool selected = itemIndex == selectedItem;
    const uint16_t color = selected ? UiTheme::cyan : UiTheme::muted;
    gfx->fillRect(4, y - 3, 146, 19, UiTheme::background);
    if (selected) {
      gfx->fillRoundRect(4, y - 3, 146, 19, 3, UiTheme::panelRaised);
      gfx->drawRoundRect(4, y - 3, 146, 19, 3, UiTheme::cyan);
      gfx->fillTriangle(8, y + 3, 8, y + 9, 12, y + 6, UiTheme::cyan);
    }
    drawFittedText(selected ? 16 : 9, y + 2, selected ? 128 : 135,
                   listItems[itemIndex], color);
  }
  if (itemCount > visibleCount) {
    const int16_t trackHeight = 62;
    const int16_t thumbHeight =
        static_cast<int16_t>((trackHeight * visibleCount) / itemCount);
    const int16_t thumbOffset = static_cast<int16_t>(
        ((trackHeight - thumbHeight) * selectedItem) / (itemCount - 1U));
    gfx->fillRect(152, 37, 7, trackHeight + 2, UiTheme::background);
    gfx->drawFastVLine(155, 38, trackHeight, UiTheme::border);
    gfx->fillRoundRect(153, static_cast<int16_t>(38 + thumbOffset),
                       5, thumbHeight, 2, UiTheme::cyan);
  }
  gfx->drawFastHLine(4, 108, 152, UiTheme::border);
  drawFittedText(5, 114, 150,
                 secondaryText[0] != '\0'
                     ? secondaryText
                     : "P/N NAV  OK GO  HOLD BACK",
                 UiTheme::muted);
}

void drawPinView() {
  Adafruit_GFX* gfx = drawingSurface();
  gfx->fillRoundRect(4, 27, 152, 72, 5, UiTheme::panel);
  gfx->drawRoundRect(4, 27, 152, 72, 5, UiTheme::border);
  drawFittedText(10, 34, 140, titleText, UiTheme::cyan);
  for (uint8_t index = 0; index < 4; ++index) {
    const int16_t x = static_cast<int16_t>(17 + index * 34);
    gfx->fillRoundRect(x, 53, 26, 28, 4, UiTheme::panel);
    gfx->drawRoundRect(x, 53, 26, 28, 4, index == pinCursor
                                               ? UiTheme::cyan
                                               : UiTheme::border);
    const char digit[2] = {
        pinLocked && index < pinCursor ? '*' : pinDigits[index], '\0'};
    drawText(x + 9, 62, digit, UiTheme::white, 2);
    if (index == pinCursor) gfx->drawFastHLine(x + 6, 85, 14, UiTheme::cyan);
  }
  drawText(8, 91, pinLocked ? "Code pour deverrouiller"
                            : "PIN initial: 1234",
           UiTheme::muted);
  gfx->drawFastHLine(4, 108, 152, UiTheme::border);
  drawText(5, 114, "P/N CHIFFRE  OK SUIVANT", UiTheme::muted);
}

void drawToast() {
  if (!toastVisible) return;
  const uint16_t color = toastSuccess ? UiTheme::green : UiTheme::coral;
  Adafruit_GFX* gfx = drawingSurface();
  gfx->fillRoundRect(8, 91, 144, 26, 4, UiTheme::panelRaised);
  gfx->drawRoundRect(8, 91, 144, 26, 4, color);
  drawFittedText(14, 100, 132, secondaryText, color);
}

void drawRingingOverlay(const BellEngine::Status& status, uint8_t second) {
  Adafruit_GFX* gfx = drawingSurface();
  const uint16_t color = second % 2U == 0 ? UiTheme::coral : UiTheme::amber;
  gfx->fillRoundRect(8, 24, 144, 52, 5, UiTheme::panelRaised);
  gfx->drawRoundRect(8, 24, 144, 52, 5, color);
  drawBellIcon(20, 39, color);
  drawText(31, 31, status.emergency ? "URGENCE" : "SONNERIE EN COURS",
           color);
  char sections[16] = {};
  const char initials[Schedule::sectionCount] = {'M', 'P', 'S'};
  for (uint8_t section = 0; section < Schedule::sectionCount; ++section) {
    if ((status.sectionMask & (1U << section)) == 0) continue;
    if (sections[0] != '\0') strlcat(sections, " / ", sizeof(sections));
    const size_t length = strlen(sections);
    sections[length] = initials[section];
    sections[length + 1U] = '\0';
  }
  drawText(12, 49, sections, UiTheme::white);
  char remaining[20];
  snprintf(remaining, sizeof(remaining), "%s  %us",
           status.simulation ? "SIMULATION" : "RELAIS ACTIFS",
           static_cast<unsigned>((status.remainingMs + 999U) / 1000U));
  drawFittedText(12, 62, 132, remaining, UiTheme::muted);
}

void renderFrame() {
  Adafruit_GFX* gfx = drawingSurface();
  if (gfx == nullptr) return;
  if (canvas != nullptr) {
    gfx->fillScreen(UiTheme::background);
  } else if (currentView != lastRenderedView) {
    gfx->fillRect(0, 17, screenWidth, screenHeight - 17,
                  UiTheme::background);
  }
  drawStatusBar();
  if (currentView == View::Home) {
    const DateTime now = RtcClock::isAvailable()
                             ? RtcClock::now()
                             : DateTime(2000, 1, 1, 0, 0, 0);
    drawDashboard(now);
    BellEngine::Status bellStatus = {};
    if (BellEngine::getStatus(bellStatus) && bellStatus.active) {
      drawRingingOverlay(bellStatus, now.second());
    }
  } else if (currentView == View::Text) {
    drawTextView();
  } else if (currentView == View::List) {
    drawListView();
  } else {
    drawPinView();
  }
  drawToast();

  if (canvas != nullptr && canvas->getBuffer() != nullptr) {
    screen->drawRGBBitmap(0, 0, canvas->getBuffer(), screenWidth, screenHeight);
  }
  clearListArea = false;
  lastRenderedView = currentView;
}

bool statusChanged() {
  const bool nextRtcAvailable = RtcClock::isAvailable();
  const bool nextLowBattery =
      nextRtcAvailable && RtcClock::hasLowBattery();
  const bool nextWifiConnected = Network::isWifiConnected();
  const bool nextApMode = Network::isAccessPointMode();
  const bool changed = nextRtcAvailable != rtcAvailable ||
                       nextLowBattery != rtcLowBattery ||
                       nextWifiConnected != wifiConnected ||
                       nextApMode != apMode;
  rtcAvailable = nextRtcAvailable;
  rtcLowBattery = nextLowBattery;
  wifiConnected = nextWifiConnected;
  apMode = nextApMode;
  return changed;
}
}  // namespace

namespace Display {
bool begin() {
  SPI.begin(Pins::spiClock, Pins::spiMiso, Pins::spiMosi, Pins::tftCs);
  pinMode(Pins::tftBacklight, OUTPUT);
  digitalWrite(Pins::tftBacklight, HIGH);
  screen = new (std::nothrow)
      Adafruit_ST7735(Pins::tftCs, Pins::tftDc, Pins::tftReset);
  if (screen == nullptr) return false;
  screen->initR(INITR_BLACKTAB);
  screen->setRotation(1);
  screen->fillScreen(UiTheme::background);
  listItems = new (std::nothrow) char[maxListItems][listItemLength];
  if (listItems == nullptr) {
    delete screen;
    screen = nullptr;
    return false;
  }
  canvas = new (std::nothrow) GFXcanvas16(screenWidth, screenHeight);
  if (canvas != nullptr && canvas->getBuffer() == nullptr) {
    delete canvas;
    canvas = nullptr;
  }
  dirty = true;
  return true;
}

void showHome() {
  currentView = View::Home;
  toastVisible = false;
  dirty = true;
}

void showMenu(const char* title, const char* line1, const char* line2) {
  currentView = View::Text;
  copyText(titleText, sizeof(titleText), title);
  copyText(primaryText, sizeof(primaryText), line1);
  copyText(secondaryText, sizeof(secondaryText), line2);
  toastVisible = false;
  dirty = true;
}

void showText(const char* title, const char* line) {
  showMenu(title, line, "");
}

void showList(const char* title, const char* const items[], uint8_t count,
              uint8_t selected, const char* footer) {
  const uint8_t nextCount = count > maxListItems ? maxListItems : count;
  clearListArea = clearListArea || currentView != View::List ||
                  itemCount != nextCount ||
                  strcmp(titleText, title != nullptr ? title : "") != 0;
  currentView = View::List;
  copyText(titleText, sizeof(titleText), title);
  itemCount = nextCount;
  selectedItem = itemCount == 0
                     ? 0
                     : (selected >= itemCount ? itemCount - 1 : selected);
  for (uint8_t index = 0; index < itemCount; ++index) {
    copyText(listItems[index], sizeof(listItems[index]),
             items != nullptr ? items[index] : "");
  }
  copyText(secondaryText, sizeof(secondaryText), footer);
  toastVisible = false;
  dirty = true;
}

void showPin(const char* digits, uint8_t cursor, bool isLocked) {
  currentView = View::Pin;
  copyText(titleText, sizeof(titleText), "CODE MENU");
  copyText(pinDigits, sizeof(pinDigits), digits);
  pinCursor = cursor > 3 ? 3 : cursor;
  pinLocked = isLocked;
  toastVisible = false;
  dirty = true;
}

void showToast(const char* message, bool success) {
  copyText(secondaryText, sizeof(secondaryText), message);
  toastSuccess = success;
  toastVisible = true;
  toastStarted = millis();
  dirty = true;
}

void setLocked(bool isLocked) {
  if (locked == isLocked) return;
  locked = isLocked;
  dirty = true;
}

void update() {
  if (screen == nullptr) return;
  const uint32_t nowMs = millis();
  if (toastVisible && nowMs - toastStarted >= toastDurationMs) {
    toastVisible = false;
    dirty = true;
  }
  const bool currentStatusChanged = statusChanged();
  const uint32_t currentSecond = RtcClock::isAvailable()
                                     ? RtcClock::now().unixtime()
                                     : nowMs / 1000U;
  if (currentView == View::Home &&
      (currentSecond != lastRenderedSecond ||
       nowMs - lastRenderMs >= redrawIntervalMs)) {
    dirty = true;
  }
  if (currentStatusChanged) dirty = true;
  if (!dirty) return;

  renderFrame();
  lastRenderedSecond = currentSecond;
  lastRenderMs = nowMs;
  dirty = false;
}
}  // namespace Display
