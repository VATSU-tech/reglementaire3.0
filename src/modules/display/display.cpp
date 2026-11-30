#include "display.h"

#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>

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
  const Schedule::Snapshot plan = Schedule::getSnapshot();
  screen->setTextColor(ST77XX_WHITE);
  screen->setCursor(4, 68);
  screen->print("M:");
  screen->print(Schedule::modeName(plan.modes[0].mode));
  screen->setCursor(58, 68);
  screen->print("P:");
  screen->print(Schedule::modeName(plan.modes[1].mode));
  screen->setCursor(112, 68);
  screen->print("S:");
  screen->print(Schedule::modeName(plan.modes[2].mode));
  screen->setTextColor(RtcClock::isAvailable() ? ST77XX_GREEN : ST77XX_RED);
  screen->setCursor(4, 86);
  screen->print(RtcClock::isAvailable() ? "RTC OK" : "RTC ABSENT");
  screen->setTextColor(ST77XX_CYAN);
  screen->setCursor(4, 102);
  screen->print("OK = menu");
}
}  // namespace Display
