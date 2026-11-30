#pragma once

#include <Arduino.h>

namespace NetworkSettings {

struct Identity {
  String hostname;
  String homeAssistantId;
  String syslogHostname;
  String syslogAppName;
};

struct Services {
  String mqttHost;
  uint16_t mqttPort;
  String mqttUser;
  String mqttPassword;
  String configTopic;
  String syslogHost;
  uint16_t syslogPort;
};

struct WifiCredentials {
  String ssid;
  String password;
};

void load();
const Identity& activeIdentity();
Identity savedIdentity();
const char* identityError(const Identity& identity);
bool saveIdentity(const Identity& identity);

bool mqttConfigured();
const Services& activeServices();
Services savedServices(bool* saved = nullptr);
bool saveServices(const Services& settings);

bool readCurrentWifi(WifiCredentials& credentials);
bool readStagedWifi(WifiCredentials& credentials);
bool validWifi(const WifiCredentials& credentials);
bool stageWifi(const WifiCredentials& credentials);
bool cancelStagedWifi();
void applyStagedWifi();

}  // namespace NetworkSettings
