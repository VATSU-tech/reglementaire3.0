#pragma once

#include <stddef.h>
#include <stdint.h>

namespace Settings {
namespace Bell {
// Temps d'activation du relais pour une sonnerie courte, en millisecondes.
constexpr uint32_t shortRelayMs = 300;
// Temps d'activation continue du relais pour une sonnerie longue, en millisecondes.
constexpr uint32_t longRelayMs = 900;
// Durée de chacune des deux activations du relais pour le motif double, en millisecondes.
constexpr uint32_t doublePulseMs = 250;
// Temps d'arrêt du relais entre les deux impulsions du motif double, en millisecondes.
constexpr uint32_t doublePauseMs = 180;
// Durée totale d'activation des relais lors d'une urgence, en millisecondes.
constexpr uint32_t emergencyRelayMs = 3000;
// Délai minimal entre deux commandes de sonnerie manuelle, en millisecondes.
constexpr uint32_t manualCooldownMs = 1000;
// Durée de chaque impulsion envoyée au déclencheur d'un appareil à bascule, en millisecondes.
constexpr uint32_t toggleCommandMs = 150;
// Masque des relais en mode bascule, bit 0 à 2 pour Maternelle, Primaire, Secondaire.
constexpr uint8_t toggleRelayMask = 0;
// Relais du bouton Arrêt général; 255 signifie qu'aucun relais dédié n'est défini.
constexpr uint8_t stopRelaySection = UINT8_MAX;
}  // namespace Bell

namespace Buzzer {
// Fréquence du bip de confirmation, en hertz.
constexpr uint16_t confirmationFrequencyHz = 1800;
// Durée du bip de confirmation, en millisecondes.
constexpr uint16_t confirmationDurationMs = 90;
// Fréquence des bips qui signalent une erreur, en hertz.
constexpr uint16_t errorFrequencyHz = 500;
// Durée de chaque bip d'erreur, en millisecondes.
constexpr uint16_t errorToneMs = 140;
// Silence séparant les deux bips d'erreur, en millisecondes.
constexpr uint16_t errorPauseMs = 70;
// Fréquence du signal sonore associé à une sonnerie courte, en hertz.
constexpr uint16_t shortFrequencyHz = 1300;
// Fréquence du signal sonore associé à une sonnerie longue, en hertz.
constexpr uint16_t longFrequencyHz = 1300;
// Fréquence des deux signaux sonores du motif double, en hertz.
constexpr uint16_t doubleFrequencyHz = 1300;
// Fréquence élevée alternée dans le motif sonore d'urgence, en hertz.
constexpr uint16_t emergencyHighFrequencyHz = 1900;
// Fréquence basse alternée dans le motif sonore d'urgence, en hertz.
constexpr uint16_t emergencyLowFrequencyHz = 700;
// Fréquence du bref signal sonore périodique signalant une anomalie, en hertz.
constexpr uint16_t warningFrequencyHz = 750;
// Durée du bref signal sonore d'alerte, en millisecondes.
constexpr uint16_t warningDurationMs = 65;
// Intervalle minimal entre les signaux sonores d'alerte non urgents, en millisecondes.
constexpr uint32_t warningIntervalMs = 60000;
// Durée de chaque bip du motif sonore d'urgence, en millisecondes.
constexpr uint16_t emergencyToneMs = 180;
// Silence entre les bips du motif sonore d'urgence, en millisecondes.
constexpr uint16_t emergencyPauseMs = 80;
// Nombre de bips alternés composant le motif sonore d'urgence.
constexpr uint8_t emergencyToneCount = 4;
// Garantit que le nombre de bips permet le dimensionnement du tableau de lecture.
static_assert(emergencyToneCount > 0 && emergencyToneCount <= 128,
              "emergencyToneCount doit etre compris entre 1 et 128.");
}  // namespace Buzzer

namespace Buttons {
// Durée stable exigée avant de valider un changement d'état d'un bouton, en millisecondes.
constexpr uint32_t debounceMs = 35;
// Durée d'appui sur OK nécessaire pour émettre un événement d'appui long, en millisecondes.
constexpr uint32_t okLongPressMs = 2000;
// Nombre de cases de la file circulaire qui transporte les événements des boutons.
constexpr uint8_t eventQueueSize = 8;
// Durée d'appui simultané sur précédent et suivant qui déclenche l'urgence, en millisecondes.
constexpr uint32_t emergencyHoldMs = 3000;
}  // namespace Buttons

namespace Ui {
// Délai sans interaction avant fermeture automatique du menu, en millisecondes.
constexpr uint32_t inactivityTimeoutMs = 15000;
// Temps d'affichage d'une notification temporaire à l'écran, en millisecondes.
constexpr uint32_t toastDurationMs = 1500;
// Intervalle maximal entre deux rafraîchissements périodiques de l'écran, en millisecondes.
constexpr uint32_t displayRefreshMs = 1000;
// Nombre de jours appliqué au choix de durée « semaine » du mode temporaire.
constexpr uint8_t modeDurationDays = 7;
}  // namespace Ui

namespace Network {
// Temps d'attente de la connexion Wi-Fi initiale avant activation du point d'accès, en millisecondes.
constexpr uint32_t connectionTimeoutMs = 10000;
// Intervalle entre deux tentatives de reconnexion Wi-Fi, en millisecondes.
constexpr uint32_t reconnectIntervalMs = 30000;
}  // namespace Network

namespace Rtc {
// Intervalle minimal entre deux lectures du circuit RTC, en millisecondes.
constexpr uint32_t refreshIntervalMs = 250;
}  // namespace Rtc

namespace Led {
// Intervalle de clignotement de la LED jaune en présence d'une alerte, en millisecondes.
constexpr uint32_t blinkIntervalMs = 500;
// Intervalle de clignotement de la LED jaune pour un mode spécial, en millisecondes.
constexpr uint32_t specialModeBlinkIntervalMs = 1000;
// Intervalle de clignotement de la LED bleue en mode point d'accès, en millisecondes.
constexpr uint32_t accessPointBlinkIntervalMs = 700;
// Écart RTC maximal toléré depuis le démarrage avant de signaler une dérive, en secondes.
constexpr uint32_t rtcDriftWarningSeconds = 120;
// Période entre deux recalculs des indicateurs de santé, en millisecondes.
constexpr uint32_t healthRefreshIntervalMs = 1000;
}  // namespace Led

namespace Logger {
// Nombre maximal d'entrées conservées simultanément dans le journal circulaire.
constexpr size_t entryCount = 64;
// Taille mémoire maximale d'une entrée de journal, terminateur nul compris, en octets.
constexpr size_t entrySize = 180;
}  // namespace Logger

namespace Planning {
// Nombre maximal d'événements de sonnerie autorisés dans un planning.
constexpr uint8_t maxEvents = 96;
// Nombre maximal d'exceptions de calendrier autorisées dans un planning.
constexpr uint8_t maxExceptions = 64;
// Nombre maximal de modes horaires personnalisés, toutes institutions confondues.
constexpr uint8_t maxModes = 24;
// Capacité d'un identifiant de mode en octets, terminateur nul compris.
constexpr uint8_t modeIdLength = 20;
// Nombre maximal de caractères visibles pour un nom de mode ou de sonnerie.
constexpr uint8_t labelMaxCharacters = 24;
// Taille maximale du JSON de planning accepté et traité, en octets.
constexpr size_t jsonCapacityBytes = 32768;
// Dimensionne le tampon des libellés à deux octets par caractère plus le terminateur nul.
static_assert(labelMaxCharacters <= 127,
              "labelMaxCharacters ne peut pas depasser 127.");
}  // namespace Planning

namespace Auth {
// Longueur minimale d'un nouveau mot de passe, en octets.
constexpr uint8_t minPasswordLength = 8;
// Nombre d'échecs de vérification consécutifs avant blocage temporaire.
constexpr uint8_t maxFailedAttempts = 5;
// Durée du blocage après dépassement du nombre d'échecs, en millisecondes.
constexpr uint32_t lockoutDurationMs = 300000;
// Longueur maximale d'un mot de passe, en octets, limitée par le hash actuel.
constexpr size_t maxPasswordLength = 64;
// Le stockage actuel du hash impose cette limite supérieure.
static_assert(maxPasswordLength <= 64,
              "Le format de hash actuel limite le mot de passe a 64 octets.");
}  // namespace Auth
}  // namespace Settings
