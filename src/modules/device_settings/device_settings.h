#pragma once

#include <stdint.h>

namespace DeviceSettings {
struct BellTimings {
  uint32_t shortRelayMs;       // Durée d'activation du relais pour une sonnerie courte.
  uint32_t longRelayMs;        // Durée d'activation du relais pour une sonnerie longue.
  uint32_t doublePulseMs;      // Durée de chacune des deux impulsions d'une sonnerie double.
  uint32_t doublePauseMs;      // Pause entre les impulsions d'une sonnerie double.
  uint32_t emergencyRelayMs;   // Durée d'activation des relais pendant une urgence.
  uint32_t manualCooldownMs;   // Délai minimal entre deux commandes manuelles.
  uint32_t toggleCommandMs;    // Durée d'une impulsion de commande pour un relais toggle.
  uint8_t toggleRelayMask;     // Bits des relais configurés en toggle, un bit par institution.
  uint8_t stopRelaySection;    // Relais momentané du bouton Arrêt général, ou 255 si absent.
};

struct BellTimingLimits {
  uint32_t shortRelayMinMs;       // Durée courte minimale autorisée.
  uint32_t shortRelayMaxMs;       // Durée courte maximale autorisée.
  uint32_t longRelayMinMs;        // Durée longue minimale autorisée.
  uint32_t longRelayMaxMs;        // Durée longue maximale autorisée.
  uint32_t doublePulseMinMs;      // Impulsion double minimale autorisée.
  uint32_t doublePulseMaxMs;      // Impulsion double maximale autorisée.
  uint32_t doublePauseMinMs;      // Pause minimale entre les impulsions.
  uint32_t doublePauseMaxMs;      // Pause maximale entre les impulsions.
  uint32_t emergencyRelayMinMs;   // Durée d'urgence minimale autorisée.
  uint32_t emergencyRelayMaxMs;   // Durée d'urgence maximale autorisée.
  uint32_t manualCooldownMinMs;   // Délai manuel minimal autorisé.
  uint32_t manualCooldownMaxMs;   // Délai manuel maximal autorisé.
  uint32_t toggleCommandMinMs;    // Durée minimale d'une impulsion de commande toggle.
  uint32_t toggleCommandMaxMs;    // Durée maximale d'une impulsion de commande toggle.
};

void begin();
bool isReady();
bool getBellTimings(BellTimings& output);
bool setBellTimings(const BellTimings& timings);
BellTimingLimits getBellTimingLimits();
bool isValid(const BellTimings& timings);
}  // namespace DeviceSettings
