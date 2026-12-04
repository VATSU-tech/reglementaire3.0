#include "ui_menu.h"

#include <Arduino.h>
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
uint8_t sectionSelection = 0;
uint8_t codeCursor = 0;
char codeDigits[5] = "0000";
char selectedModeIds[Schedule::sectionCount][Schedule::modeIdLength] = {};
uint32_t lastActivity = 0;
bool menuLocked = false;
Preferences lockPreferences;
Schedule::Snapshot currentPlan = {};
Schedule::Snapshot rollbackPlan = {};

constexpr uint32_t inactivityMs = 15000;
const char* mainItems[] = {
    "Mode du jour", "Sonnerie manuelle", "Test", "Infos systeme", "Verrouillage"};
const char* sectionNames[] = {"Maternelle", "Primaire", "Secondaire"};
const char* scopeNames[] = {
    "Maternelle", "Primaire", "Secondaire", "Plusieurs", "Toute l'ecole"};
const char* modeChoices[] = {
    "Auto (selon le jour)", "Mode horaire", "Silence", "Manuel"};
const char* durationNames[] = {
    "Aujourd'hui", "7 jours", "Jusqu'a annulation"};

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
  Display::showMenu("PORTEE", scopeNames[scopeIndex], "OK pour choisir");
}

void renderSectionSelection() {
  if (sectionCursor >= Schedule::sectionCount) {
    Display::showMenu("PLUSIEURS", "OK pour continuer",
                      selectedSectionCount() == 0 ? "Choisir au moins une"
                                                  : "Sections selectionnees");
    return;
  }
  char line[24];
  snprintf(line, sizeof(line), "%s: %s", sectionNames[sectionCursor],
           (sectionSelection & (1U << sectionCursor)) != 0 ? "Oui" : "Non");
  Display::showMenu("PLUSIEURS", line, "OK coche, Suivant");
}

void renderLock() {
  char line[20];
  snprintf(line, sizeof(line), "%u***  position %u",
           static_cast<unsigned>(codeDigits[codeCursor] - '0'),
           static_cast<unsigned>(codeCursor + 1));
  Display::showMenu("CODE MENU", line,
                    menuLocked ? "Code pour deverrouiller"
                               : "PIN initial: 1234");
}

void openMenu() {
  state = State::Main;
  menuIndex = 0;
  lastActivity = millis();
  Display::showMenu("MENU", mainItems[0], "");
}

void closeMenu(bool cancelled) {
  state = State::Home;
  lastActivity = 0;
  if (cancelled) Buzzer::play(Buzzer::Pattern::Error);
  else Buzzer::play(Buzzer::Pattern::Confirm);
  Display::showHome();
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
  Display::showMenu("MODE", modeChoices[modeIndex], "");
}

uint32_t expirationForDuration() {
  if (!RtcClock::isAvailable() || durationIndex == 2) return 0;
  const DateTime now = RtcClock::now();
  DateTime endOfDay(now.year(), now.month(), now.day(), 23, 59, 59);
  if (durationIndex == 1) {
    const DateTime target = now + TimeSpan(7, 0, 0, 0);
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
      Display::showMenu("MENU", mainItems[menuIndex], "");
      break;
    case State::ModeScope: renderScope(); break;
    case State::ScopeSections: renderSectionSelection(); break;
    case State::ModeChoice:
      Display::showMenu("MODE", modeChoices[modeIndex], "");
      break;
    case State::ModeCustom: {
      const uint8_t count = scheduleModeCount(customSection);
      char modeId[Schedule::modeIdLength] = {};
      char name[Schedule::labelLength] = "Aucun mode";
      if (count > 0) {
        customModeIndex %= count;
        scheduleModeAt(customSection, customModeIndex, modeId, sizeof(modeId),
                       name, sizeof(name));
      }
      char title[24];
      snprintf(title, sizeof(title), "MODE %s", sectionNames[customSection]);
      char instruction[24];
      snprintf(instruction, sizeof(instruction), "%u/%u OK suivant",
               static_cast<unsigned>(selectedPositionOf(customSection) + 1),
               static_cast<unsigned>(selectedSectionCount()));
      Display::showMenu(title, name, instruction);
      break;
    }
    case State::ModeDuration:
      Display::showMenu("DUREE", durationNames[durationIndex], "");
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
    case State::Infos: {
      char line[32];
      snprintf(line, sizeof(line), "IP %s", Network::ipAddress());
      Display::showMenu("INFOS", line, "v" FIRMWARE_VERSION);
      break;
    }
    case State::Lock: renderLock(); break;
    case State::Home: break;
  }
}
}  // namespace

namespace UiMenu {
void begin() {
  state = State::Home;
  lastActivity = 0;
  lockPreferences.begin("menu", false);
  menuLocked = lockPreferences.getBool("locked", false);
  Display::showHome();
}

bool isOpen() { return state != State::Home; }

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
        menuIndex = static_cast<uint8_t>((menuIndex + 4) % 5);
      } else if (event.id == Buttons::Id::Next) {
        menuIndex = static_cast<uint8_t>((menuIndex + 1) % 5);
      } else if (event.id == Buttons::Id::Ok) {
        if (menuIndex == 0) beginScope(State::ModeChoice);
        else if (menuIndex == 1) beginScope(State::Manual);
        else if (menuIndex == 2) {
          BellEngine::setSimulation(true);
          BellEngine::requestManual(7);
          BellEngine::setSimulation(false);
          Buzzer::play(Buzzer::Pattern::BellDouble);
          state = State::Test;
        } else if (menuIndex == 3) {
          state = State::Infos;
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
    if (state == State::Test || state == State::Infos) {
      if (event.id == Buttons::Id::Ok) closeMenu(false);
      continue;
    }
  }
  if (Buttons::emergencyHeld(now, 3000)) BellEngine::requestEmergency();
}
}  // namespace UiMenu
