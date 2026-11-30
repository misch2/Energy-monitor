#include "network_settings.h"

#include <ArduinoJson.h>
#include <Preferences.h>
#include <device_network_config.h>
#include <esp_wifi.h>

#include <cstring>
#include <utility>

#include "device_identity.h"

namespace NetworkSettings {
namespace {

constexpr char NVS_NAMESPACE[] = "energy-network";
constexpr char IDENTITY_KEY[] = "identity";
constexpr char SERVICES_KEY[] = "services";
constexpr char WIFI_KEY[] = "wifi-next";
constexpr uint16_t DEFAULT_MQTT_PORT = 1883;
constexpr char DEFAULT_CONFIG_TOPIC[] = "energy_monitor/config";
constexpr uint16_t DEFAULT_SYSLOG_PORT = 514;

Identity runningIdentity{NETWORK_HOSTNAME, MQTT_HA_DEVICENAME, SYSLOG_MYHOSTNAME, SYSLOG_MYAPPNAME};
Services active{"", DEFAULT_MQTT_PORT, "", "", DEFAULT_CONFIG_TOPIC, "", DEFAULT_SYSLOG_PORT};
bool configured = false;

bool readRecord(const char* key, JsonDocument& record) {
  Preferences preferences;
  if (!preferences.begin(NVS_NAMESPACE, true) || !preferences.isKey(key)) {
    return false;
  }
  return deserializeJson(record, preferences.getString(key)) == DeserializationError::Ok;
}

bool writeRecord(const char* key, const JsonDocument& record) {
  String json;
  if (serializeJson(record, json) != measureJson(record)) {
    return false;
  }
  Preferences preferences;
  return preferences.begin(NVS_NAMESPACE) && preferences.putString(key, json) == json.length();
}

bool readIdentity(Identity& identity) {
  JsonDocument record;
  if (!readRecord(IDENTITY_KEY, record) || record["version"].as<int>() != 1) {
    return false;
  }
  Identity candidate{record["hostname"] | "", record["homeAssistantId"] | "", record["syslogHostname"] | "", record["syslogAppName"] | ""};
  if (identityError(candidate)) return false;
  identity = std::move(candidate);
  return true;
}

bool validSyslogField(const String& value, size_t maxLength) {
  if (value.isEmpty() || value.length() > maxLength) return false;
  for (size_t i = 0; i < value.length(); ++i) {
    if (value[i] < '!' || value[i] > '~') return false;
  }
  return true;
}

bool validServices(const Services& settings) {
  const bool anonymous = settings.mqttUser.isEmpty();
  const auto auth = anonymous ? DeviceNetwork::MqttAuth::ANONYMOUS : DeviceNetwork::MqttAuth::USER_PASSWORD;
  const DeviceNetwork::BrokerSettings broker{settings.mqttHost.c_str(), settings.mqttPort, anonymous ? nullptr : settings.mqttUser.c_str(),
                                            anonymous ? nullptr : (settings.mqttPassword.isEmpty() ? "" : settings.mqttPassword.c_str())};
  return DeviceNetwork::validBroker(broker, auth) && !settings.configTopic.isEmpty() && settings.configTopic.length() <= 256 &&
         !std::strpbrk(settings.configTopic.c_str(), "#+");
}

bool readServices(Services& settings) {
  JsonDocument record;
  if (!readRecord(SERVICES_KEY, record) || record["version"].as<int>() != 1 || !record["mqttHost"].is<const char*>() || !record["mqttPort"].is<uint16_t>() ||
      !record["mqttUser"].is<const char*>() || !record["mqttPassword"].is<const char*>() || !record["configTopic"].is<const char*>() ||
      !record["syslogHost"].is<const char*>() || !record["syslogPort"].is<uint16_t>()) {
    return false;
  }

  const Services candidate{
      record["mqttHost"].as<String>(),    record["mqttPort"].as<uint16_t>(), record["mqttUser"].as<String>(),     record["mqttPassword"].as<String>(),
      record["configTopic"].as<String>(), record["syslogHost"].as<String>(), record["syslogPort"].as<uint16_t>(),
  };
  if (!validServices(candidate)) return false;
  settings = candidate;
  return true;
}

}  // namespace

void load() {
  readIdentity(runningIdentity);
  configured = readServices(active);
}

const Identity& activeIdentity() {
  return runningIdentity;
}

Identity savedIdentity() {
  Identity identity;
  if (readIdentity(identity)) return identity;
  return runningIdentity;
}

const char* identityError(const Identity& identity) {
  const String& host = identity.hostname;
  const String& haId = identity.homeAssistantId;
  constexpr char hostnameCharacters[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-";
  if (host.isEmpty() || host.length() > 31 || host.startsWith("-") || host.endsWith("-") ||
      std::strspn(host.c_str(), hostnameCharacters) != host.length()) {
    return "Use 1 to 31 letters, digits, or hyphens for the hostname. Begin and end with a letter or digit.";
  }
  if (haId.isEmpty() || haId.length() > 64 ||
      std::strspn(haId.c_str(), "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-") != haId.length()) {
    return "Use 1 to 64 letters, digits, underscores, or hyphens for the Home Assistant ID.";
  }
  if (!validSyslogField(identity.syslogHostname, 255) || !validSyslogField(identity.syslogAppName, 48)) {
    return "Use visible ASCII characters without spaces for the syslog hostname (1 to 255) and app name (1 to 48).";
  }
  return nullptr;
}

bool saveIdentity(const Identity& identity) {
  if (identityError(identity)) return false;
  JsonDocument record;
  record["version"] = 1;
  record["hostname"] = identity.hostname;
  record["homeAssistantId"] = identity.homeAssistantId;
  record["syslogHostname"] = identity.syslogHostname;
  record["syslogAppName"] = identity.syslogAppName;
  return !record.overflowed() && writeRecord(IDENTITY_KEY, record);
}

bool mqttConfigured() {
  return configured;
}

const Services& activeServices() {
  return active;
}

Services savedServices(bool* saved) {
  Services settings;
  const bool valid = readServices(settings);
  if (saved) *saved = valid;
  return valid ? settings : active;
}

bool saveServices(const Services& settings) {
  if (!validServices(settings)) return false;
  JsonDocument record;
  record["version"] = 1;
  record["mqttHost"] = settings.mqttHost;
  record["mqttPort"] = settings.mqttPort;
  record["mqttUser"] = settings.mqttUser;
  record["mqttPassword"] = settings.mqttPassword;
  record["configTopic"] = settings.configTopic;
  record["syslogHost"] = settings.syslogHost;
  record["syslogPort"] = settings.syslogPort;
  return !record.overflowed() && writeRecord(SERVICES_KEY, record);
}

bool readCurrentWifi(WifiCredentials& credentials) {
  wifi_config_t config{};
  if (esp_wifi_get_config(WIFI_IF_STA, &config) != ESP_OK) {
    return false;
  }

  const char* ssid = reinterpret_cast<const char*>(config.sta.ssid);
  const char* password = reinterpret_cast<const char*>(config.sta.password);
  credentials.ssid = String(ssid, strnlen(ssid, sizeof(config.sta.ssid)));
  credentials.password = String(password, strnlen(password, sizeof(config.sta.password)));
  return true;
}

bool readStagedWifi(WifiCredentials& credentials) {
  JsonDocument record;
  if (!readRecord(WIFI_KEY, record) || record["version"].as<int>() != 1 || !record["ssid"].is<const char*>() || !record["password"].is<const char*>()) {
    return false;
  }

  credentials = {record["ssid"].as<String>(), record["password"].as<String>()};
  return validWifi(credentials);
}

bool validWifi(const WifiCredentials& credentials) {
  return DeviceNetwork::validWifi(credentials.ssid.c_str(), credentials.password.c_str());
}

bool stageWifi(const WifiCredentials& credentials) {
  JsonDocument record;
  record["version"] = 1;
  record["ssid"] = credentials.ssid;
  record["password"] = credentials.password;
  return validWifi(credentials) && !record.overflowed() && writeRecord(WIFI_KEY, record);
}

bool cancelStagedWifi() {
  Preferences preferences;
  return preferences.begin(NVS_NAMESPACE) && (!preferences.isKey(WIFI_KEY) || preferences.remove(WIFI_KEY));
}

void applyStagedWifi() {
  WifiCredentials staged;
  if (!readStagedWifi(staged)) {
    return;
  }

  wifi_config_t config{};
  if (esp_wifi_get_config(WIFI_IF_STA, &config) != ESP_OK) {
    Serial.println("Unable to read saved Wi-Fi configuration");
    return;
  }

  WifiCredentials current;
  if (!readCurrentWifi(current) || current.ssid != staged.ssid || current.password != staged.password) {
    memset(config.sta.ssid, 0, sizeof(config.sta.ssid));
    memset(config.sta.password, 0, sizeof(config.sta.password));
    memcpy(config.sta.ssid, staged.ssid.c_str(), staged.ssid.length());
    memcpy(config.sta.password, staged.password.c_str(), staged.password.length());
    config.sta.bssid_set = false;
    config.sta.channel = 0;
    config.sta.threshold.authmode = staged.password.isEmpty() ? WIFI_AUTH_OPEN : WIFI_AUTH_WPA_PSK;

    if (esp_wifi_set_storage(WIFI_STORAGE_FLASH) != ESP_OK || esp_wifi_set_config(WIFI_IF_STA, &config) != ESP_OK || !readCurrentWifi(current) ||
        current.ssid != staged.ssid || current.password != staged.password) {
      Serial.println("Unable to apply staged Wi-Fi credentials");
      return;
    }
  }

  if (!cancelStagedWifi()) {
    Serial.println("Unable to remove applied Wi-Fi change");
  }
}

}  // namespace NetworkSettings
