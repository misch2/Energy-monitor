#pragma once

#include <Arduino.h>

namespace NetworkSettings {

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

void loadServices();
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
