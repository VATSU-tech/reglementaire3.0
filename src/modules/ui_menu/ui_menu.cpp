#include "ui_menu.h"

#include <Arduino.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <cstring>

#include "../bell_engine/bell_engine.h"
#include "../buzzer/buzzer.h"
#include "../buttons/buttons.h"
#include "../display/display.h"
#include "../logger/logger.h"
#include "../network/network.h"
#include "../rtc_clock/rtc_clock.h"
#include "../schedule/schedule.h"
#include "../storage/storage.h"
#include "../../../config/version.h"
#include "../../../config/settings.h"

namespace {
enum class State : uint8_t {
  Home,
  Main,
  ModeScope,
  ScopeSections,
  ModeChoice,
  ModeCustom,
  ModeDuration,
  Confirm,
  Manual,
  Test,
  Infos,
  Lock
};

State state = State::Home;
State scopeReturnState = State::ModeChoice;
uint8_t menuIndex = 0;
uint8_t scopeIndex = 0;
uint8_t sectionCursor = 0;
uint8_t modeIndex = 0;
uint8_t customSection = 0;
uint8_t customModeIndex = 0;
uint8_t durationIndex = 0;
uint8_t infoIndex = 0;
uint8_t sectionSelection = 0;
uint8_t codeCursor = 0;
char codeDigits[5] = "0000";
char selectedModeIds[Schedule::sectionCount][Schedule::modeIdLength] = {};
uint32_t lastActivity = 0;
bool menuLocked = false;
Preferences lockPreferences;
Schedule::Snapshot currentPlan = {};
Schedule::Snapshot rollbackPlan = {};

constexpr uint32_t inactivityMs = Settings::Ui::inactivityTimeoutMs;
const char* mainItems[] = {
    "Mode du jour", "Sonnerie manuelle", "Arret general", "Test",
    "Infos systeme", "Verrouillage"};
const char* sectionNames[] = {"Maternelle", "Primaire", "Secondaire"};
const char* scopeNames[] = {
    "Maternelle", "Primaire", "Secondaire", "Plusieurs", "Toute l'ecole"};
const char* modeChoices[] = {
    "Auto (selon le jour)", "Mode horaire", "Silence", "Manuel"};
char durationWeekName[16] = {};
const char* durationNames[] = {
    "Aujourd'hui", durationWeekName, "Jusqu'a annulation"};

void renderCurrentState();

bool scheduleModeAt(uint8_t section, uint8_t wantedIndex, char* modeId,
                    size_t modeIdCapacity, char* modeName,
                    size_t modeNameCapacity) {
  uint8_t found = 0;
  for (uint8_t index = 0; index < currentPlan.modeCount; ++index) {
    const Schedule::ScheduleMode& mode = currentPlan.scheduleModes[index];
    if (mode.section != section) continue;
    if (found++ != wantedIndex) continue;
    strlcpy(modeId, mode.id, modeIdCapacity);
    strlcpy(modeName, mode.name, modeNameCapacity);
    return true;
  }
  return false;
}

uint8_t scheduleModeCount(uint8_t section) {
  uint8_t count = 0;
  for (uint8_t index = 0; index < currentPlan.modeCount; ++index) {
    if (currentPlan.scheduleModes[index].section == section) ++count;
  }
  return count;
}

uint8_t selectedSectionAt(uint8_t position) {
  for (uint8_t section = 0; section < Schedule::sectionCount; ++section) {
    if ((sectionSelection & (1U << section)) == 0) continue;
    if (position-- == 0) return section;
  }
  return Schedule::sectionCount;
}

uint8_t selectedSectionCount() {
  uint8_t count = 0;
  for (uint8_t section = 0; section < Schedule::sectionCount; ++section) {
    if ((sectionSelection & (1U << section)) != 0) ++count;
  }
  return count;
}

uint8_t selectedPositionOf(uint8_t wantedSection) {
  for (uint8_t position = 0; position < selectedSectionCount(); ++position) {
    if (selectedSectionAt(position) == wantedSection) return position;
  }
  return 0;
}

void scopeSummary(char* output, size_t capacity) {
  output[0] = '\0';
  for (uint8_t section = 0; section < Schedule::sectionCount; ++section) {
    if ((sectionSelection & (1U << section)) == 0) continue;
    if (output[0] != '\0') strlcat(output, ", ", capacity);
    strlcat(output, sectionNames[section], capacity);
  }
}

void renderScope() {
  Display::showList("PORTEE", scopeNames, 5, scopeIndex,
                    "P/N NAV  OK CHOISIR");
}

void renderSectionSelection() {
  char labels[Schedule::sectionCount + 1][20] = {};
  const char* items[Schedule::sectionCount + 1] = {};
  for (uint8_t section = 0; section < Schedule::sectionCount; ++section) {
    snprintf(labels[section], sizeof(labels[section]), "[%c] %s",
             (sectionSelection & (1U << section)) != 0 ? 'x' : ' ',
             sectionNames[section]);
    items[section] = labels[section];
  }
  strlcpy(labels[Schedule::sectionCount], "Continuer",
          sizeof(labels[Schedule::sectionCount]));
  items[Schedule::sectionCount] = labels[Schedule::sectionCount];
  Display::showList("PLUSIEURS", items,
                    Schedule::sectionCount + 1, sectionCursor,
                    "P/N NAV  OK COCHER");
}

void renderLock() {
  Display::showPin(codeDigits, codeCursor, menuLocked);
}

void renderInfo() {
  char lines[5][Schedule::labelLength] = {};
  const char* items[5] = {};
  char ip[16] = {};
  Network::copyIpAddress(ip, sizeof(ip));
  snprintf(lines[0], sizeof(lines[0]), "Firmware %s", FIRMWARE_VERSION);
  snprintf(lines[1], sizeof(lines[1]), "IP %s", ip);
  if (!RtcClock::isAvailable()) {
    strlcpy(lines[2], "RTC absent", sizeof(lines[2]));
  } else {
    strlcpy(lines[2], RtcClock::hasLowBattery() ? "RTC pile faible"
                                                : "RTC operationnel",
            sizeof(lines[2]));
  }
  snprintf(lines[3], sizeof(lines[3]), "RAM libre %u KB",
           static_cast<unsigned>(ESP.getFreeHeap() / 1024U));
  snprintf(lines[4], sizeof(lines[4]), "LittleFS %u/%u KB",
           static_cast<unsigned>(LittleFS.usedBytes() / 1024U),
           static_cast<unsigned>(LittleFS.totalBytes() / 1024U));
  for (uint8_t index = 0; index < 5; ++index) items[index] = lines[index];
  Display::showList("INFOS SYSTEME", items, 5, infoIndex,
                    "P/N DEFILER  OK RETOUR");
}

void openMenu() {
  state = State::Main;
  menuIndex = 0;
  lastActivity = millis();
  Display::setLocked(menuLocked);
  Display::showList("MENU", mainItems, 6, menuIndex,
                    "P/N NAV  OK OUVRIR");
}

void closeMenu(bool cancelled) {
  state = State::Home;
  lastActivity = 0;
  if (cancelled) Buzzer::play(Buzzer::Pattern::Error);
  else Buzzer::play(Buzzer::Pattern::Confirm);
  Display::showHome();
  Display::showToast(cancelled ? "Annule" : "Confirme", !cancelled);
}

void beginScope(State nextState) {
  scopeReturnState = nextState;
  state = State::ModeScope;
  scopeIndex = 0;
  sectionSelection = 1;
  renderScope();
}

void continueAfterScope() {
  if (scopeReturnState == State::Manual) {
    state = State::Manual;
    renderCurrentState();
    return;
  }
  state = State::ModeChoice;
  modeIndex = 0;
  Display::showList("MODE", modeChoices, 4, modeIndex,
                    "P/N NAV  OK CHOISIR");
}

uint32_t expirationForDuration() {
  if (!RtcClock::isAvailable() || durationIndex == 2) return 0;
  const DateTime now = RtcClock::now();
  DateTime endOfDay(now.year(), now.month(), now.day(), 23, 59, 59);
  if (durationIndex == 1) {
    const DateTime target =
        now + TimeSpan(Settings::Ui::modeDurationDays, 0, 0, 0);
    endOfDay = DateTime(target.year(), target.month(), target.day(),
                        23, 59, 59);
  }
  return endOfDay.unixtime() + 1U;
}

const char* modeLabelForLog(Schedule::Mode mode) {
  if (mode == Schedule::Mode::Custom) {
    const uint8_t section = selectedSectionAt(0);
    if (section < Schedule::sectionCount) {
      for (uint8_t index = 0; index < currentPlan.modeCount; ++index) {
        const Schedule::ScheduleMode& scheduleMode =
            currentPlan.scheduleModes[index];
        if (scheduleMode.section == section &&
            strcmp(scheduleMode.id, selectedModeIds[section]) == 0) {
          return scheduleMode.name;
        }
      }
    }
    return "mode horaire";
  }
  return Schedule::modeName(mode);
}

void applySelectedMode() {
  if (durationIndex < 2 && !RtcClock::isAvailable()) {
    Buzzer::play(Buzzer::Pattern::Error);
    Display::showMenu("RTC ABSENT", "Duree non disponible",
                      "Choisir annulation manuelle");
    state = State::ModeDuration;
    return;
  }
  Schedule::getSnapshot(currentPlan);
  rollbackPlan = currentPlan;
  Schedule::Snapshot& plan = currentPlan;
  Schedule::Mode selectedMode = Schedule::Mode::Normal;
  switch (modeIndex) {
    case 1: selectedMode = Schedule::Mode::Custom; break;
    case 2: selectedMode = Schedule::Mode::Silence; break;
    case 3: selectedMode = Schedule::Mode::Manual; break;
    default: break;
  }
  const uint32_t expiresAt = expirationForDuration();
  for (uint8_t section = 0; section < Schedule::sectionCount; ++section) {
    if ((sectionSelection & (1U << section)) == 0) continue;
    plan.modes[section].mode = selectedMode;
    plan.modes[section].expiresAt = expiresAt;
    const char* modeId = selectedMode == Schedule::Mode::Normal
        ? Schedule::modeForDay(
              plan, section,
              RtcClock::isAvailable() ? RtcClock::now().dayOfTheWeek() : 1)
        : selectedModeIds[section];
    strlcpy(plan.modes[section].modeId, modeId,
            sizeof(plan.modes[section].modeId));
  }
  Schedule::Validation validation;
  if (!Schedule::replaceSchedule(plan, validation) || !Storage::save(plan)) {
    Schedule::replaceSchedule(rollbackPlan, validation);
    Buzzer::play(Buzzer::Pattern::Error);
    Display::showMenu("ERREUR", "Mode non enregistre", "");
    state = State::Main;
    return;
  }
  Logger::modeChange(modeLabelForLog(selectedMode), "bouton", sectionSelection);
  closeMenu(false);
}

void finishCodeEntry() {
  char storedPin[5] = "1234";
  if (lockPreferences.isKey("pin")) {
    lockPreferences.getString("pin", storedPin, sizeof(storedPin));
  }
  if (strcmp(codeDigits, storedPin) != 0) {
    Buzzer::play(Buzzer::Pattern::Error);
    state = menuLocked ? State::Lock : State::Main;
    memset(codeDigits, '0', 4);
    codeDigits[4] = '\0';
    codeCursor = 0;
    if (state == State::Lock) renderLock();
    else Display::showMenu("CODE INCORRECT", "Reessayez", "");
    return;
  }
  menuLocked = !menuLocked;
  lockPreferences.putBool("locked", menuLocked);
  Display::setLocked(menuLocked);
  Buzzer::play(Buzzer::Pattern::Confirm);
  if (menuLocked) {
    closeMenu(false);
    return;
  }
  memset(codeDigits, '0', 4);
  codeDigits[4] = '\0';
  codeCursor = 0;
  if (state == State::Lock) openMenu();
  else {
    state = State::Main;
    Display::showMenu("DEVERROUILLE", "Menu accessible", "");
  }
}

void renderCurrentState() {
  switch (state) {
    case State::Main:
      Display::showList("MENU", mainItems, 6, menuIndex,
                        "P/N NAV  OK OUVRIR");
      break;
    case State::ModeScope: renderScope(); break;
    case State::ScopeSections: renderSectionSelection(); break;
    case State::ModeChoice:
      Display::showList("MODE", modeChoices, 4, modeIndex,
                        "P/N NAV  OK CHOISIR");
      break;
    case State::ModeCustom: {
      const uint8_t count = scheduleModeCount(customSection);
      char labels[Schedule::maxModes][Schedule::labelLength] = {};
      const char* items[Schedule::maxModes] = {};
      char modeId[Schedule::modeIdLength] = {};
      for (uint8_t index = 0; index < count; ++index) {
        scheduleModeAt(customSection, index, modeId, sizeof(modeId),
                       labels[index], sizeof(labels[index]));
        items[index] = labels[index];
      }
      char title[24];
      snprintf(title, sizeof(title), "MODE %s", sectionNames[customSection]);
      if (count == 0) {
        Display::showMenu(title, "Aucun mode configure",
                          "Creer sur la page web");
      } else {
        customModeIndex %= count;
        char footer[24];
        snprintf(footer, sizeof(footer), "%u/%u  OK SUIVANT",
                 static_cast<unsigned>(selectedPositionOf(customSection) + 1),
                 static_cast<unsigned>(selectedSectionCount()));
        Display::showList(title, items, count, customModeIndex,
                          footer);
      }
      break;
    }
    case State::ModeDuration:
      Display::showList("DUREE", durationNames, 3, durationIndex,
                        "P/N NAV  OK CHOISIR");
      break;
    case State::Confirm: {
      char detail[26] = {};
      if (modeIndex == 1) {
        const char sectionInitials[] = {'M', 'P', 'S'};
        if (selectedSectionCount() == 1) {
          const uint8_t section = selectedSectionAt(0);
          for (uint8_t index = 0; index < currentPlan.modeCount; ++index) {
            const Schedule::ScheduleMode& mode =
                currentPlan.scheduleModes[index];
            if (mode.section == section &&
                strcmp(mode.id, selectedModeIds[section]) == 0) {
              strlcpy(detail, mode.name, sizeof(detail));
              break;
            }
          }
        } else {
          for (uint8_t section = 0; section < Schedule::sectionCount;
               ++section) {
            if ((sectionSelection & (1U << section)) == 0) continue;
            const char* modeName = "Inconnu";
            for (uint8_t index = 0; index < currentPlan.modeCount; ++index) {
              const Schedule::ScheduleMode& mode =
                  currentPlan.scheduleModes[index];
              if (mode.section == section &&
                  strcmp(mode.id, selectedModeIds[section]) == 0) {
                modeName = mode.name;
                break;
              }
            }
            char item[10];
            snprintf(item, sizeof(item), "%s%c:%.5s",
                     detail[0] == '\0' ? "" : " ", sectionInitials[section],
                     modeName);
            strlcat(detail, item, sizeof(detail));
          }
        }
      } else {
        strlcpy(detail, modeChoices[modeIndex], sizeof(detail));
      }
      Display::showMenu("CONFIRMATION", detail,
                        "OK appliquer / retour");
      break;
    }
    case State::Manual:
    {
      char summary[32];
      scopeSummary(summary, sizeof(summary));
      Display::showMenu("SONNERIE MANUELLE", summary, "OK pour sonner");
      break;
    }
    case State::Test:
      Display::showMenu("TEST", "Test lance", "simulation relais");
      break;
    case State::Infos: renderInfo(); break;
    case State::Lock: renderLock(); break;
    case State::Home: break;
  }
}
}  // namespace

namespace UiMenu {
void begin() {
  state = State::Home;
  lastActivity = 0;
  snprintf(durationWeekName, sizeof(durationWeekName), "%u jours",
           static_cast<unsigned>(Settings::Ui::modeDurationDays));
  lockPreferences.begin("menu", false);
  menuLocked = lockPreferences.getBool("locked", false);
  Display::setLocked(menuLocked);
  Display::showHome();
}

bool isOpen() { return state != State::Home; }

bool setPin(const char* pin) {
  if (pin == nullptr || strlen(pin) != 4) return false;
  for (uint8_t index = 0; index < 4; ++index) {
    if (pin[index] < '0' || pin[index] > '9') return false;
  }
  Preferences settings;
  if (!settings.begin("menu", false)) return false;
  const size_t written = settings.putString("pin", pin);
  settings.end();
  return written == 4;
}

void update() {
  const uint32_t now = millis();
  if (state != State::Home && now - lastActivity >= inactivityMs &&
      !(state == State::Lock && menuLocked)) {
    closeMenu(true);
  }
  Buttons::Event event;
  while (Buttons::popEvent(event)) {
    lastActivity = now;
    if (event.type == Buttons::EventType::Released) continue;
    if (event.type == Buttons::EventType::LongPress &&
        event.id == Buttons::Id::Ok) {
      if (!(state == State::Lock && menuLocked)) closeMenu(true);
      continue;
    }
    if (state == State::Home) {
      if (event.type == Buttons::EventType::ShortPress &&
          event.id == Buttons::Id::Ok) {
        if (menuLocked) {
          state = State::Lock;
          codeCursor = 0;
          memset(codeDigits, '0', 4);
          codeDigits[4] = '\0';
          renderLock();
        } else {
          openMenu();
        }
      }
      continue;
    }
    if (event.type != Buttons::EventType::ShortPress) continue;

    if (state == State::Lock) {
      if (event.id == Buttons::Id::Previous) {
        codeDigits[codeCursor] =
            static_cast<char>('0' + (codeDigits[codeCursor] - '0' + 9) % 10);
      } else if (event.id == Buttons::Id::Next) {
        codeDigits[codeCursor] =
            static_cast<char>('0' + (codeDigits[codeCursor] - '0' + 1) % 10);
      } else if (event.id == Buttons::Id::Ok) {
        if (++codeCursor >= 4) {
          finishCodeEntry();
          continue;
        }
      }
      renderLock();
      continue;
    }
    if (state == State::Main) {
      if (event.id == Buttons::Id::Previous) {
        menuIndex = static_cast<uint8_t>((menuIndex + 5) % 6);
      } else if (event.id == Buttons::Id::Next) {
        menuIndex = static_cast<uint8_t>((menuIndex + 1) % 6);
      } else if (event.id == Buttons::Id::Ok) {
        if (menuIndex == 0) beginScope(State::ModeChoice);
        else if (menuIndex == 1) beginScope(State::Manual);
        else if (menuIndex == 2) {
          if (BellEngine::requestStop("bouton")) closeMenu(false);
          else Buzzer::play(Buzzer::Pattern::Error);
        } else if (menuIndex == 3) {
          if (BellEngine::requestManual(7, Schedule::BellPattern::Short,
                                        "bouton", true)) {
            Buzzer::play(Buzzer::Pattern::BellDouble);
            state = State::Test;
          } else {
            Buzzer::play(Buzzer::Pattern::Error);
          }
        } else if (menuIndex == 4) {
          state = State::Infos;
          infoIndex = 0;
        } else {
          state = State::Lock;
          codeCursor = 0;
          memset(codeDigits, '0', 4);
          codeDigits[4] = '\0';
        }
      }
      renderCurrentState();
      continue;
    }
    if (state == State::ModeScope) {
      if (event.id == Buttons::Id::Previous) {
        scopeIndex = static_cast<uint8_t>((scopeIndex + 4) % 5);
      } else if (event.id == Buttons::Id::Next) {
        scopeIndex = static_cast<uint8_t>((scopeIndex + 1) % 5);
      } else if (event.id == Buttons::Id::Ok) {
        if (scopeIndex < 3) {
          sectionSelection = static_cast<uint8_t>(1U << scopeIndex);
          continueAfterScope();
        } else if (scopeIndex == 3) {
          sectionSelection = 0;
          sectionCursor = 0;
          state = State::ScopeSections;
        } else {
          sectionSelection = 7;
          continueAfterScope();
        }
      }
      renderCurrentState();
      continue;
    }
    if (state == State::ScopeSections) {
      if (event.id == Buttons::Id::Previous) {
        sectionCursor = static_cast<uint8_t>((sectionCursor + 3) % 4);
      } else if (event.id == Buttons::Id::Next) {
        sectionCursor = static_cast<uint8_t>((sectionCursor + 1) % 4);
      } else if (event.id == Buttons::Id::Ok) {
        if (sectionCursor < Schedule::sectionCount) {
          sectionSelection ^= static_cast<uint8_t>(1U << sectionCursor);
        } else if (sectionSelection != 0) {
          continueAfterScope();
        } else {
          Buzzer::play(Buzzer::Pattern::Error);
        }
      }
      renderCurrentState();
      continue;
    }
    if (state == State::ModeChoice) {
      if (event.id == Buttons::Id::Previous) {
        modeIndex = static_cast<uint8_t>((modeIndex + 3) % 4);
      } else if (event.id == Buttons::Id::Next) {
        modeIndex = static_cast<uint8_t>((modeIndex + 1) % 4);
      } else if (event.id == Buttons::Id::Ok) {
        if (modeIndex == 1) {
          Schedule::getSnapshot(currentPlan);
          customSection = selectedSectionAt(0);
          customModeIndex = 0;
          if (customSection >= Schedule::sectionCount ||
              scheduleModeCount(customSection) == 0) {
            Buzzer::play(Buzzer::Pattern::Error);
            Display::showMenu("MODE HORAIRE", "Aucun mode configure",
                              "Creer sur la page web");
            continue;
          }
          state = State::ModeCustom;
        } else {
          state = State::ModeDuration;
          durationIndex = 0;
        }
      }
      renderCurrentState();
      continue;
    }
    if (state == State::ModeCustom) {
      const uint8_t count = scheduleModeCount(customSection);
      if (event.id == Buttons::Id::Previous && count > 0) {
        customModeIndex = static_cast<uint8_t>(
            (customModeIndex + count - 1) % count);
      } else if (event.id == Buttons::Id::Next && count > 0) {
        customModeIndex = static_cast<uint8_t>((customModeIndex + 1) % count);
      } else if (event.id == Buttons::Id::Ok && count > 0) {
        char name[Schedule::labelLength];
        scheduleModeAt(customSection, customModeIndex,
                       selectedModeIds[customSection],
                       sizeof(selectedModeIds[customSection]), name,
                       sizeof(name));
        uint8_t nextPosition = 1;
        while (selectedSectionAt(nextPosition) < Schedule::sectionCount &&
               selectedSectionAt(nextPosition) <= customSection) {
          ++nextPosition;
        }
        const uint8_t nextSection = selectedSectionAt(nextPosition);
        if (nextSection < Schedule::sectionCount) {
          customSection = nextSection;
          customModeIndex = 0;
          if (scheduleModeCount(customSection) == 0) {
            Buzzer::play(Buzzer::Pattern::Error);
            Display::showMenu("MODE HORAIRE", "Aucun mode configure",
                              "Creer sur la page web");
            continue;
          }
        } else {
          state = State::ModeDuration;
          durationIndex = 0;
        }
      }
      renderCurrentState();
      continue;
    }
    if (state == State::ModeDuration) {
      if (event.id == Buttons::Id::Previous) {
        durationIndex = static_cast<uint8_t>((durationIndex + 2) % 3);
      } else if (event.id == Buttons::Id::Next) {
        durationIndex = static_cast<uint8_t>((durationIndex + 1) % 3);
      } else if (event.id == Buttons::Id::Ok) {
        state = State::Confirm;
      }
      renderCurrentState();
      continue;
    }
    if (state == State::Confirm) {
      if (event.id == Buttons::Id::Ok) applySelectedMode();
      else if (event.id == Buttons::Id::Next ||
               event.id == Buttons::Id::Previous) {
        state = State::ModeDuration;
        renderCurrentState();
      }
      continue;
    }
    if (state == State::Manual) {
      if (event.id == Buttons::Id::Ok) {
        if (BellEngine::requestManual(sectionSelection)) closeMenu(false);
        else Buzzer::play(Buzzer::Pattern::Error);
      } else if (event.id == Buttons::Id::Next ||
                 event.id == Buttons::Id::Previous) {
        beginScope(State::Manual);
      }
      continue;
    }
    if (state == State::Infos) {
      if (event.id == Buttons::Id::Previous) {
        infoIndex = static_cast<uint8_t>((infoIndex + 4) % 5);
        renderInfo();
      } else if (event.id == Buttons::Id::Next) {
        infoIndex = static_cast<uint8_t>((infoIndex + 1) % 5);
        renderInfo();
      } else if (event.id == Buttons::Id::Ok) {
        closeMenu(false);
      }
      continue;
    }
    if (state == State::Test) {
      if (event.id == Buttons::Id::Ok) closeMenu(false);
      continue;
    }
  }
  if (Buttons::emergencyHeld(now, Settings::Buttons::emergencyHoldMs)) {
    BellEngine::requestEmergency();
  }
}
}  // namespace UiMenu
