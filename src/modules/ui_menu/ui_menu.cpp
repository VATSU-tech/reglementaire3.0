#include "ui_menu.h"

#include <Arduino.h>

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
  Home, Main, ModeScope, ModeChoice, ModeProfile, ModeDuration, Confirm,
  Manual, Test, Infos, Lock
};
State state = State::Home;
uint8_t menuIndex = 0;
uint8_t scopeIndex = 0;
uint8_t modeIndex = 0;
uint8_t profileIndex = 0;
uint8_t durationIndex = 0;
uint8_t sectionSelection = 7;
char selectedProfile[Schedule::profileLength] = "normal";
uint32_t lastActivity = 0;
Schedule::Snapshot currentPlan = {};

constexpr uint32_t inactivityMs = 15000;
const char* mainItems[] = {
  "Mode du jour", "Sonnerie manuelle", "Test", "Infos systeme", "Verrouillage"};

bool commonProfileAt(uint8_t wantedIndex, char* profileId,
                     size_t profileIdCapacity, char* profileName,
                     size_t profileNameCapacity) {
  Schedule::getSnapshot(currentPlan);
  const Schedule::Snapshot& plan = currentPlan;
  uint8_t firstSection = 0;
  while (firstSection < Schedule::sectionCount &&
         (sectionSelection & (1U << firstSection)) == 0) {
    ++firstSection;
  }
  if (firstSection >= Schedule::sectionCount) return false;

  uint8_t commonIndex = 0;
  for (uint8_t index = 0; index < plan.profileCount; ++index) {
    const Schedule::Profile& candidate = plan.profiles[index];
    if (candidate.section != firstSection) continue;
    bool common = true;
    for (uint8_t section = 0; section < Schedule::sectionCount; ++section) {
      if ((sectionSelection & (1U << section)) != 0 &&
          !Schedule::profileExists(plan, section, candidate.id)) {
        common = false;
        break;
      }
    }
    if (!common) continue;
    if (commonIndex++ != wantedIndex) continue;
    strlcpy(profileId, candidate.id, profileIdCapacity);
    strlcpy(profileName, candidate.name, profileNameCapacity);
    return true;
  }
  return false;
}

uint8_t commonProfileCount() {
  char profileId[Schedule::profileLength];
  char profileName[Schedule::labelLength];
  uint8_t count = 0;
  while (commonProfileAt(count, profileId, sizeof(profileId), profileName,
                         sizeof(profileName))) {
    ++count;
  }
  return count;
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

void applySelectedMode() {
  Schedule::getSnapshot(currentPlan);
  Schedule::Snapshot& plan = currentPlan;
  Schedule::Mode mode;
  switch (modeIndex) {
    case 0: mode = Schedule::Mode::Normal; break;
    case 1: mode = Schedule::Mode::Special; break;
    case 2: mode = Schedule::Mode::Silence; break;
    default: mode = Schedule::Mode::Manual; break;
  }
  uint32_t expiresAt = 0;
  if (durationIndex == 0) expiresAt = RtcClock::now().unixtime() + 86400;
  else if (durationIndex == 1) expiresAt = RtcClock::now().unixtime() + 7 * 86400;

  for (uint8_t section = 0; section < Schedule::sectionCount; ++section) {
    if ((sectionSelection & (1U << section)) == 0) continue;
    plan.modes[section].mode = mode;
    strlcpy(plan.modes[section].profile,
            mode == Schedule::Mode::Special ? selectedProfile : "normal",
            sizeof(plan.modes[section].profile));
    plan.modes[section].expiresAt = expiresAt;
  }
  Schedule::Validation validation;
  if (!Storage::save(plan) || !Schedule::replaceSchedule(plan, validation)) {
    Buzzer::play(Buzzer::Pattern::Error);
    Display::showMenu("ERREUR", "Mode non enregistre", "");
    state = State::Main;
    return;
  }
  Logger::modeChange(Schedule::modeName(mode), "bouton", sectionSelection);
  closeMenu(false);
}
}  // namespace

namespace UiMenu {
void begin() {
  state = State::Home;
  lastActivity = 0;
  Display::showHome();
}

bool isOpen() { return state != State::Home; }

void update() {
  const uint32_t now = millis();
  if (state != State::Home && now - lastActivity >= inactivityMs) {
    closeMenu(true);
  }
  Buttons::Event event;
  while (Buttons::popEvent(event)) {
    lastActivity = now;
    if (event.type == Buttons::EventType::Released) continue;
    if (event.type == Buttons::EventType::LongPress &&
        event.id == Buttons::Id::Ok) {
      closeMenu(true);
      continue;
    }
    if (state == State::Home) {
      if (event.type == Buttons::EventType::ShortPress &&
          event.id == Buttons::Id::Ok) openMenu();
      continue;
    }
    if (event.type != Buttons::EventType::ShortPress) continue;

    if (state == State::Main) {
      if (event.id == Buttons::Id::Previous) {
        menuIndex = (menuIndex + 4) % 5;
      } else if (event.id == Buttons::Id::Next) {
        menuIndex = (menuIndex + 1) % 5;
      } else if (event.id == Buttons::Id::Ok) {
        if (menuIndex == 0) {
          state = State::ModeScope;
          scopeIndex = 0;
          sectionSelection = 1;
        } else if (menuIndex == 1) state = State::Manual;
        else if (menuIndex == 2) state = State::Test;
        else if (menuIndex == 3) state = State::Infos;
        else state = State::Lock;
      }
      if (state == State::Main) {
        Display::showMenu("MENU", mainItems[menuIndex], "");
      } else if (state == State::Infos) {
        char line[32];
        snprintf(line, sizeof(line), "IP %s", Network::ipAddress());
        Display::showMenu("INFOS", line, "v" FIRMWARE_VERSION);
      } else if (state == State::Test) {
        BellEngine::setSimulation(true);
        BellEngine::requestManual(7);
        BellEngine::setSimulation(false);
        Buzzer::play(Buzzer::Pattern::BellDouble);
        Display::showMenu("TEST", "Test lance", "simulation relais");
      } else if (state == State::Manual) {
        Display::showMenu("SONNERIE", "OK = toutes sections", "");
      } else if (state == State::Lock) {
        Display::showMenu("VERROU", "Verrouillage actif", "Code menu: 1234");
      } else {
        const char* lines[] = {
          "Maternelle", "Primaire", "Secondaire", "Plusieurs",
          "Toute l'ecole"};
        Display::showMenu("PORTEE", lines[scopeIndex], "");
      }
      continue;
    }
    if (state == State::ModeScope) {
      if (event.id == Buttons::Id::Previous) scopeIndex = (scopeIndex + 4) % 5;
      else if (event.id == Buttons::Id::Next) scopeIndex = (scopeIndex + 1) % 5;
      else if (event.id == Buttons::Id::Ok) {
        sectionSelection =
            scopeIndex == 0 ? 1 : scopeIndex == 1 ? 2 : scopeIndex == 2 ? 4 :
            scopeIndex == 3 ? 7 : 7;
        state = State::ModeChoice;
        modeIndex = 0;
      }
      const char* lines[] = {
        "Maternelle", "Primaire", "Secondaire", "Plusieurs",
        "Toute l'ecole"};
      Display::showMenu("PORTEE", lines[scopeIndex], "");
      continue;
    }
    if (state == State::ModeChoice) {
      if (event.id == Buttons::Id::Previous) modeIndex = (modeIndex + 3) % 4;
      else if (event.id == Buttons::Id::Next) modeIndex = (modeIndex + 1) % 4;
      else if (event.id == Buttons::Id::Ok) {
        if (modeIndex == 1) {
          profileIndex = 0;
          state = State::ModeProfile;
          if (commonProfileCount() > 0) {
            char profileName[Schedule::labelLength];
            commonProfileAt(profileIndex, selectedProfile, sizeof(selectedProfile),
                            profileName, sizeof(profileName));
            Display::showMenu("PROFIL ACTIF", profileName, "OK pour choisir");
          } else {
            Display::showMenu("PROFIL ACTIF", "Aucun profil commun",
                              "Creer profils web");
          }
        } else {
          state = State::ModeDuration;
          durationIndex = 0;
        }
      }
      const char* modes[] = {"Normal", "Journee speciale",
                             "Silence", "Manuel"};
      if (state == State::ModeChoice) {
        Display::showMenu("MODE", modes[modeIndex], "");
      }
      continue;
    }
    if (state == State::ModeProfile) {
      const uint8_t profileCount = commonProfileCount();
      if (event.id == Buttons::Id::Previous && profileCount > 0) {
        profileIndex = static_cast<uint8_t>((profileIndex + profileCount - 1) %
                                            profileCount);
      } else if (event.id == Buttons::Id::Next && profileCount > 0) {
        profileIndex = static_cast<uint8_t>((profileIndex + 1) % profileCount);
      } else if (event.id == Buttons::Id::Ok && profileCount > 0) {
        char profileName[Schedule::labelLength];
        commonProfileAt(profileIndex, selectedProfile, sizeof(selectedProfile),
                        profileName, sizeof(profileName));
        state = State::ModeDuration;
        durationIndex = 0;
      }
      char profileName[Schedule::labelLength] = "Aucun profil";
      if (profileCount > 0) {
        commonProfileAt(profileIndex, selectedProfile, sizeof(selectedProfile),
                        profileName, sizeof(profileName));
      }
      if (state == State::ModeDuration) {
        Display::showMenu("DUREE", "Aujourd'hui", "");
      } else {
        Display::showMenu("PROFIL ACTIF", profileName, "OK pour choisir");
      }
      continue;
    }
    if (state == State::ModeDuration) {
      if (event.id == Buttons::Id::Previous) durationIndex = (durationIndex + 2) % 3;
      else if (event.id == Buttons::Id::Next) durationIndex = (durationIndex + 1) % 3;
      else if (event.id == Buttons::Id::Ok) state = State::Confirm;
      const char* durations[] = {"Aujourd'hui", "7 jours",
                                 "Annulation manuelle"};
      Display::showMenu("DUREE", durations[durationIndex], "");
      continue;
    }
    if (state == State::Confirm) {
      if (event.id == Buttons::Id::Ok) applySelectedMode();
      else if (event.id == Buttons::Id::Next || event.id == Buttons::Id::Previous) {
        state = State::ModeDuration;
      } else {
        Display::showMenu("CONFIRMATION", "OK pour appliquer", "Retour pour annuler");
      }
      continue;
    }
    if (state == State::Manual) {
      if (event.id == Buttons::Id::Ok) {
        BellEngine::requestManual(7);
        Logger::bell(7, "bouton");
        closeMenu(false);
      }
    }
  }
  if (Buttons::emergencyHeld(now, 3000)) {
    BellEngine::requestEmergency();
    Logger::modeChange("urgence", "bouton", 7);
  }
}
}  // namespace UiMenu
