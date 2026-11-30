#include "network_settings.h"

#include <ArduinoJson.h>
#include <Preferences.h>
#include <esp_wifi.h>

#include <cstring>

#include "secrets.h"

namespace NetworkSettings {
namespace {

constexpr char NVS_NAMESPACE[] = "energy-network";
constexpr char SERVICES_KEY[] = "services";
constexpr char WIFI_KEY[] = "wifi-next";

Services active{MQTT_SERVER, MQTT_PORT, MQTT_USER, MQTT_PASSWORD, MQTT_CONFIGURATION_TOPIC, SYSLOG_SERVER, SYSLOG_PORT};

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

}  // namespace

void loadServices() {
  active = savedServices();
}

const Services& activeServices() {
  return active;
}

Services savedServices() {
  JsonDocument record;
  if (!readRecord(SERVICES_KEY, record) || record["version"] != 1 || !record["mqttHost"].is<const char*>() || !record["mqttPort"].is<uint16_t>() ||
      !record["mqttUser"].is<const char*>() || !record["mqttPassword"].is<const char*>() || !record["configTopic"].is<const char*>() ||
      !record["syslogHost"].is<const char*>() || !record["syslogPort"].is<uint16_t>()) {
    return active;
  }

  return {
      record["mqttHost"].as<String>(),    record["mqttPort"].as<uint16_t>(), record["mqttUser"].as<String>(),     record["mqttPassword"].as<String>(),
      record["configTopic"].as<String>(), record["syslogHost"].as<String>(), record["syslogPort"].as<uint16_t>(),
  };
}

bool saveServices(const Services& settings) {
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
  if (!readRecord(WIFI_KEY, record) || record["version"] != 1 || !record["ssid"].is<const char*>() || !record["password"].is<const char*>()) {
    return false;
  }

  credentials = {record["ssid"].as<String>(), record["password"].as<String>()};
  return validWifi(credentials);
}

bool validWifi(const WifiCredentials& credentials) {
  const size_t passwordLength = credentials.password.length();
  if (!credentials.ssid.length() || credentials.ssid.length() > 32) {
    return false;
  }
  if (passwordLength == 64) {
    return strspn(credentials.password.c_str(), "0123456789abcdefABCDEF") == 64;
  }
  return passwordLength == 0 || (passwordLength >= 8 && passwordLength <= 63);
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
