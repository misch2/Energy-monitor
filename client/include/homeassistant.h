#ifndef HOMEASSISTANT_H
#define HOMEASSISTANT_H

#include <Arduino.h>
#include <PubSubClient.h>

class HomeAssistant {
 public:
  explicit HomeAssistant(PubSubClient& mqtt) : mqtt(mqtt) {}
  void loop(bool connected, bool backlightOn, bool warningValid, bool warning);

 private:
  bool publishEntity(bool discovery, const char* component, const char* key, const char* value, const char* deviceClass,
                     const char* icon);

  PubSubClient& mqtt;
  bool snapshotPending = true;
  uint32_t snapshotAttempt = 0;
  int lastBacklight = -1;
  int lastWarning = -1;
  int lastWarningAvailable = -1;
  uint32_t lastUptime = 0;
};

#endif  // HOMEASSISTANT_H
