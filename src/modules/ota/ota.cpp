#include "ota.h"

#include <ArduinoOTA.h>

#include "../../../config/features.h"

namespace Ota {
bool begin() {
#if FEATURE_OTA
  ArduinoOTA.setHostname("sonnerie");
  ArduinoOTA.begin();
  return true;
#else
  return false;
#endif
}

void update() {
#if FEATURE_OTA
  ArduinoOTA.handle();
#endif
}
}  // namespace Ota
