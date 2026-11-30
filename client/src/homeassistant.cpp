#include "homeassistant.h"

#include <ArduinoJson.h>
#include <device_ha_mqtt.h>
#include <cstring>

#include "main.h"
#include "network_settings.h"

namespace {
const String& topicPrefix() {
  static const String prefix = String("energy_monitor/") + NetworkSettings::activeIdentity().homeAssistantId;
  return prefix;
}
}  // namespace

bool HomeAssistant::publishEntity(bool discovery, const char* component, const char* key, const char* value,
                                  const char* deviceClass, const char* icon) {
  const String& prefix = topicPrefix();
  const String stateTopic = prefix + "/state/" + key;
  if (discovery) {
    const String& deviceId = NetworkSettings::activeIdentity().homeAssistantId;
    JsonDocument doc;
    doc["state_topic"] = stateTopic;
    doc["device"]["manufacturer"] = "Michal";
    doc["device"]["model"] = "Energy Monitor";
    doc["device"]["hw_version"] = "1.0";
    doc["device"]["sw_version"] = VERSION;
    doc["device"]["identifiers"].to<JsonArray>().add(deviceId);
    doc["device"]["name"] = deviceId;
    doc["enabled_by_default"] = true;
    doc["entity_category"] = "diagnostic";
    doc["device_class"] = deviceClass;
    if (std::strcmp(component, "sensor") == 0) {
      doc["state_class"] = "measurement";
      doc["unit_of_measurement"] = "s";
    }
    doc["icon"] = icon;
    doc["name"] = key;
    doc["unique_id"] = deviceId + "_" + key;

    auto availability = doc["availability"].to<JsonArray>();
    availability.add<JsonObject>()["topic"] = prefix + "/availability";
    if (std::strcmp(key, "warning") == 0) {
      availability.add<JsonObject>()["topic"] = prefix + "/warning/availability";
      doc["availability_mode"] = "all";
    }

    String serialized;
    serializeJson(doc, serialized);
    const String configTopic = DeviceNetwork::discoveryTopic(component, deviceId, key);
    if (!mqtt.publish(configTopic.c_str(), serialized.c_str(), true)) return false;
  }
  return !value || mqtt.publish(stateTopic.c_str(), value, true);
}

void HomeAssistant::loop(bool connected, bool backlightOn, bool warningValid, bool warning) {
  const uint32_t now = millis();
  if (!connected) {
    snapshotPending = true;
    snapshotAttempt = now - 5000;
    return;
  }

  const auto binary = [](bool value) { return value ? "ON" : "OFF"; };
  const String& prefix = topicPrefix();
  const uint32_t uptime = now / 1000;
  if (snapshotPending) {
    if (uint32_t(now - snapshotAttempt) < 5000) return;
    snapshotAttempt = now;
    if (!publishEntity(true, "binary_sensor", "backlight", binary(backlightOn), "light", "mdi:lightbulb") ||
        !publishEntity(true, "binary_sensor", "warning", warningValid ? binary(warning) : nullptr, "power", "mdi:power-socket-eu") ||
        !publishEntity(true, "sensor", "uptime", String(uptime).c_str(), "duration", "mdi:chart-box-outline") ||
        !DeviceNetwork::publishAvailability(mqtt, prefix + "/warning/availability", warningValid) ||
        !DeviceNetwork::publishAvailability(mqtt, prefix + "/availability", true)) return;
    snapshotPending = false;
    lastBacklight = backlightOn;
    lastWarning = warning;
    lastWarningAvailable = warningValid;
    lastUptime = uptime;
    return;
  }

  if (lastBacklight != backlightOn && publishEntity(false, "binary_sensor", "backlight", binary(backlightOn), nullptr, nullptr)) {
    lastBacklight = backlightOn;
  }
  if (warningValid && (lastWarning != warning || lastWarningAvailable != 1)) {
    if (!publishEntity(false, "binary_sensor", "warning", binary(warning), nullptr, nullptr)) return;
    lastWarning = warning;
  }
  if (lastWarningAvailable != warningValid && DeviceNetwork::publishAvailability(mqtt, prefix + "/warning/availability", warningValid)) {
    lastWarningAvailable = warningValid;
  }
  if ((uptime < lastUptime || uptime - lastUptime >= 30) &&
      publishEntity(false, "sensor", "uptime", String(uptime).c_str(), nullptr, nullptr)) lastUptime = uptime;
}
