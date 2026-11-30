// this must be first, even before debug.h
#include <Arduino.h>
#include <ArduinoJson.h>
#include <ArduinoOTA.h>
#include <Timemark.h>
#include <WiFi.h>
#include <WiFiManager.h>
#include <device_wifi_setup.h>

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <utility>

// clang-format off
#include "lv_conf.h"
#include <lvgl.h>
// clang-format on

// then everything else can be included
#include "main.h"
#include "ui/ui.h"

// Include modular headers
#include "appliance.h"
#include "backlight.h"
#include "demo_mode.h"
#include "display.h"
#include "homeassistant.h"
#include "lan_config.h"
#include "led.h"
#include "logger.h"
#include "mqtt.h"
#include "network_settings.h"
#include "power.h"
#include "system.h"
#include "ui_colors.h"

#define SECONDS_TO_MILLIS 1000
#define MILLIS 1

WiFiManager wifiManager;
WiFiClient wifiClient;
WiFiUDP udpClient;
LED leds;
Syslog syslog(udpClient);
Logger logger(udpClient, syslog);
Backlight backlight(logger);
PubSubClient mqttClient(wifiClient);
HomeAssistant homeassistant(mqttClient);
MQTTClientWrapper mqttWrapper(mqttClient, wifiClient);
SystemLayer systemLayer(logger);
ApplianceList appliances;
UIColors uiColors;
Display display(leds, backlight, logger, systemLayer, uiColors);
Timemark displayRecalculate(1 * SECONDS_TO_MILLIS);
ElectricityMeter mainMeter;

String mqttTopicMainElectricityMeterPower = "";
DemoMode demo(logger, appliances, mainMeter);

constexpr uint32_t WIFI_RETRY_MS = 30 * SECONDS_TO_MILLIS;
constexpr uint32_t WIFI_RECOVERY_MS = 120 * SECONDS_TO_MILLIS;
constexpr uint32_t METER_STALE_MS = 60 * SECONDS_TO_MILLIS;
DeviceNetwork::WifiSetup wifiSetup(WIFI_RETRY_MS, WIFI_RECOVERY_MS);
uint32_t recoveryBootSince = 0;
uint32_t lastMeterReading = 0;
bool otaReady = false;
bool recoveryBoot = false;
bool hasConfiguration = false;
bool hasMeterReading = false;
bool warningValid = false;
bool warning = false;
const char* loadingStatus = nullptr;

void showLoadingStatus(const char* text) {
  if (loadingStatus == text) return;
  loadingStatus = text;
  lv_disp_load_scr(ui_LoadingScreen);
  display.setLoadingScreenText(text);
}

void invalidateMeter() {
  hasMeterReading = false;
  warningValid = false;
  mainMeter.powerReading.clear();
  for (auto& appliance : appliances) appliance.powerReading.clear();
}

uint32_t _htmlToHexColor(const char* htmlColor) {
  if (htmlColor == nullptr) {
    logger.debug("HTML color is null");
    return 0xF000F0;
  }
  if (htmlColor[0] != '#' || strlen(htmlColor) != 7) {
    logger.debug("Invalid HTML color: %s", htmlColor);
    return 0xF000F0;
  }
  uint32_t color = (uint32_t)strtol(htmlColor + 1, nullptr, 16);
  return color;
}

void parseUIColors(JsonObject colorsJson) {
  logger.debug("Parsing UI colors from JSON config");
  uiColors.okState.panelTop.bg = _htmlToHexColor(colorsJson["okState"]["panelTop"]["bg"]);
  uiColors.okState.panelTop.border = _htmlToHexColor(colorsJson["okState"]["panelTop"]["border"]);
  uiColors.okState.labels.text = _htmlToHexColor(colorsJson["okState"]["labels"]["text"]);
  uiColors.okState.arcWatts.main = _htmlToHexColor(colorsJson["okState"]["arcWatts"]["main"]);
  uiColors.okState.arcWatts.worstCaseIndicator = _htmlToHexColor(colorsJson["okState"]["arcWatts"]["worstCaseIndicator"]);
  uiColors.okState.arcWatts.normalIndicator = _htmlToHexColor(colorsJson["okState"]["arcWatts"]["normalIndicator"]);
  uiColors.warningState.panelTop.bg = _htmlToHexColor(colorsJson["warningState"]["panelTop"]["bg"]);
  uiColors.warningState.panelTop.border = _htmlToHexColor(colorsJson["warningState"]["panelTop"]["border"]);
  uiColors.warningState.labels.text = _htmlToHexColor(colorsJson["warningState"]["labels"]["text"]);
  uiColors.warningState.labelsApplianceNormal.text = _htmlToHexColor(colorsJson["warningState"]["labelsApplianceNormal"]["text"]);
  uiColors.warningState.labelsApplianceNormal.bg = _htmlToHexColor(colorsJson["warningState"]["labelsApplianceNormal"]["bg"]);
  uiColors.warningState.labelsApplianceNormal.border = _htmlToHexColor(colorsJson["warningState"]["labelsApplianceNormal"]["border"]);
  uiColors.warningState.labelsApplianceDimmed.text = _htmlToHexColor(colorsJson["warningState"]["labelsApplianceDimmed"]["text"]);
  uiColors.warningState.labelsApplianceDimmed.bg = _htmlToHexColor(colorsJson["warningState"]["labelsApplianceDimmed"]["bg"]);
  uiColors.warningState.labelsApplianceDimmed.border = _htmlToHexColor(colorsJson["warningState"]["labelsApplianceDimmed"]["border"]);
  uiColors.warningState.arcWatts.main = _htmlToHexColor(colorsJson["warningState"]["arcWatts"]["main"]);
  uiColors.warningState.arcWatts.worstCaseIndicator = _htmlToHexColor(colorsJson["warningState"]["arcWatts"]["worstCaseIndicator"]);
  uiColors.warningState.arcWatts.normalIndicator = _htmlToHexColor(colorsJson["warningState"]["arcWatts"]["normalIndicator"]);
}

void parseJsonConfig(String payloadString) {
  JsonDocument jsonConfig;
  logger.debug("Parsing config...");
  DeserializationError error = deserializeJson(jsonConfig, payloadString);
  if (error || !jsonConfig.is<JsonObject>()) {
    logger.debug("Parsing input failed: %s", error ? error.c_str() : "expected an object");
    return;
  }

  // logger.debug("Parsed configuration:");
  // String tmp = "";
  // serializeJsonPretty(jsonConfig, tmp);
  // logger.debug(tmp.c_str());

  const bool demoMode = jsonConfig["settings"]["demo_mode"] | false;
  if (demoMode != demo.isActive()) {
    invalidateMeter();
    demo.setActive(demoMode);
  }
  bool worstCaseEnabled = jsonConfig["settings"]["worst_case_enabled"] | true;
  display.setWorstCaseEnabled(worstCaseEnabled);
  logger.debug("Worst-case power behavior %s", worstCaseEnabled ? "enabled" : "disabled");

  if (jsonConfig["settings"]["colors"].is<JsonObject>()) {
    parseUIColors(jsonConfig["settings"]["colors"]);
    display.applyUIColors();
  }

  mainMeter.setNominalVoltage((int)jsonConfig["electricity"]["meter"]["voltage"]);
  mainMeter.setMaxCurrent((int)jsonConfig["electricity"]["meter"]["current"]);
  display.handleElectricityMeterConfigChange(mainMeter.getMaxAllowedWatts());

  const String mainTopic = jsonConfig["topics"]["current_power"] | "";
  if (mainTopic != mqttTopicMainElectricityMeterPower) invalidateMeter();
  mqttTopicMainElectricityMeterPower = mainTopic;
  std::vector<String> meterTopics{mainTopic};

  auto appliancesJsonArray = jsonConfig["electricity"]["appliances"].as<JsonArray>();
  logger.debug("Found %d appliances in config:", appliancesJsonArray.size());

  appliances.clear();
  for (JsonObject applianceJson : appliancesJsonArray) {
    Appliance appliance = Appliance(logger);
    appliance.updateFromJson(applianceJson);
    appliances.push_back(appliance);
    logger.debug("  Appliance: %s (max power %.2f W)", appliance.nameNominative.c_str(), appliance.maxPower);

    if (appliance.jsonTopicName.length()) meterTopics.push_back(appliance.jsonTopicName);
  }
  mqttWrapper.setMeterTopics(std::move(meterTopics));
  hasConfiguration = true;

  logger.debug("Configured %d appliances", appliances.size());
  if (appliances.size() > MAX_APPLIANCES) {
    // The total number of appliances is not an issue. It would be a problem only if all of them should be displayed at the same time.
    logger.debug("Too many appliances in config, only %d are supported on screen", MAX_APPLIANCES);
  }
}

void handleMainElectricityMeterUpdate(String payloadString) {
  if (demo.isActive()) {
    // in demo mode, ignore real power meter updates
    return;
  }
  const char* start = payloadString.c_str();
  char* end = nullptr;
  const float watts = std::strtof(start, &end);
  if (end == start || !std::isfinite(watts)) return;
  while (std::isspace(static_cast<unsigned char>(*end))) ++end;
  if (*end) return;
  mainMeter.powerReading.update(watts);
  lastMeterReading = millis();
  hasMeterReading = true;
}

void handleIndividualPowerMeterUpdate(Appliance& appliance, String payloadString) {
  if (demo.isActive()) {
    // in demo mode, ignore real power meter updates
    return;
  }

  // logger.debug("Handling individual power meter topic [%s]", topicString.c_str());

  // parse payload as JSON and get the value at json_field (e.g. { "power": 123.4 } and json_field = "power" -> 123.4)
  JsonDocument jsonIndividualMeterData;
  DeserializationError error = deserializeJson(jsonIndividualMeterData, payloadString);
  if (error) {
    logger.debug("Parsing individual power meter input failed: %s", error.c_str());
    return;
  }
  appliance.powerReading.update(jsonIndividualMeterData[appliance.jsonFieldName]);
  // logger.debug("Appliance [%s] power updated to %.2f W", appliance.nameNominative.c_str(), appliance.powerReading.getLast());
}

// handle message arrived
void MQTTcallback(char* topic, byte* payload, unsigned int length) {
  String topicString = String(topic);
  String payloadString = "";
  if (length && !payloadString.reserve(length)) return;
  for (int i = 0; i < length; i++) {
    payloadString += (char)payload[i];
  }

  // logger.debug("Message arrived on topic [" + topicString + "] Payload: [" + payloadString + "]");
  if (topicString == NetworkSettings::activeServices().configTopic) {
    parseJsonConfig(payloadString);
  } else if (topicString == mqttTopicMainElectricityMeterPower) {
    handleMainElectricityMeterUpdate(payloadString);
  } else {
    // try to find individual power meter topics
    bool found = false;
    for (int i = 0; i < appliances.size(); i++) {
      Appliance& appliance = appliances[i];
      if (topicString == appliance.jsonTopicName) {
        found = true;
        handleIndividualPowerMeterUpdate(appliance, payloadString);
      }
    }
    if (!found) {
      logger.debug("Unknown topic [%s]", topicString.c_str());
    }
  }
}

bool wifiIsReady() {
  return WiFi.status() == WL_CONNECTED && WiFi.localIP() != IPAddress(0, 0, 0, 0);
}

void applyWifiSetupAction(DeviceNetwork::WifiSetupAction action) {
  using Action = DeviceNetwork::WifiSetupAction;
  switch (action) {
    case Action::CONNECT:
      WiFi.begin();
      break;
    case Action::START_SETUP:
    case Action::START_RECOVERY:
      wifiManager.setConfigPortalTimeout(action == Action::START_SETUP ? 0 : WIFI_RECOVERY_MS / SECONDS_TO_MILLIS);
      wifiManager.startConfigPortal();
      break;
    case Action::STOP_PORTAL:
      wifiManager.stopConfigPortal();
      break;
    case Action::RETRY:
      if (!WiFi.reconnect()) WiFi.begin();
      break;
    case Action::NONE:
      break;
  }
}

void startOTA() {
  ArduinoOTA.setHostname(NetworkSettings::activeIdentity().hostname.c_str());
  ArduinoOTA.onStart([]() {
    logger.debug("OTA Start");
    backlight.setBacklight(1);
    backlight.stopTimeout();
    showLoadingStatus("OTA in progress...");
  });
  ArduinoOTA.onProgress([](unsigned int, unsigned int) { systemLayer.wdtRefresh(); });
  ArduinoOTA.onEnd([]() { logger.debug("OTA End"); });
  ArduinoOTA.begin();
  otaReady = true;
}

bool serviceWiFi() {
  static bool startupLogged = false;
  wifiManager.process();
  const auto update = wifiSetup.update(millis(), wifiIsReady(), wifiManager.getConfigPortalActive());
  applyWifiSetupAction(update.action);
  if (update.change == DeviceNetwork::WifiChange::READY) {
    if (!startupLogged) {
      logger.info("Starting, firmware %s", VERSION);
      startupLogged = true;
    }
    startOTA();
    Serial.printf("WiFi ready: %s\n", WiFi.localIP().toString().c_str());
  } else if (update.change == DeviceNetwork::WifiChange::LOST) {
    if (otaReady) ArduinoOTA.end();
    otaReady = false;
    Serial.println("WiFi lost; retrying saved network");
  }

  return update.change == DeviceNetwork::WifiChange::READY;
}

void setup() {
  Serial.begin(115200);
  NetworkSettings::load();
  const auto& identity = NetworkSettings::activeIdentity();
  const auto& services = NetworkSettings::activeServices();
  syslog.server(services.syslogHost.c_str(), services.syslogPort);
  syslog.deviceHostname(identity.syslogHostname.c_str());
  syslog.appName(identity.syslogAppName.c_str());
  logger.setSyslogEnabled(!services.syslogHost.isEmpty());
  display.init();
  backlight.init();
  ui_init();
  systemLayer.logResetReason();

  wifiManager.setHostname(identity.hostname.c_str());
  wifiManager.setConfigPortalBlocking(false);
  wifiManager.setConnectTimeout(15);
  WiFi.setHostname(identity.hostname.c_str());
  WiFi.mode(WIFI_STA);
  NetworkSettings::applyStagedWifi();
  WiFi.setAutoReconnect(true);
  applyWifiSetupAction(wifiSetup.begin(millis(), wifiManager.getWiFiIsSaved()));

  recoveryBoot = systemLayer.resetReasonWasFaultySoftware();
  recoveryBootSince = millis();
  mqttWrapper.init(MQTTcallback);
  displayRecalculate.start();
  systemLayer.wdtInit();
  logger.debug("Setup done, version %s", VERSION);
}

void loop() {
  const bool wifiRecovered = serviceWiFi();
  const bool wifiReady = wifiIsReady();
  LanConfig::service(wifiReady && !wifiManager.getConfigPortalActive());
  if (otaReady && wifiReady) ArduinoOTA.handle();
  if (recoveryBoot && uint32_t(millis() - recoveryBootSince) >= 30 * SECONDS_TO_MILLIS) recoveryBoot = false;
  mqttWrapper.loop(wifiReady && !recoveryBoot, wifiRecovered);

  if (hasMeterReading && (!mqttWrapper.ready() || uint32_t(millis() - lastMeterReading) >= METER_STALE_MS)) invalidateMeter();
  demo.loop();
  backlight.loop();

  if (hasConfiguration && (demo.isActive() || hasMeterReading)) {
    if (loadingStatus || displayRecalculate.expired()) {
      loadingStatus = nullptr;
      warning = !display.updateFromPowerReading(appliances, mainMeter);
      warningValid = true;
    }
  } else {
    warningValid = false;
    if (wifiManager.getConfigPortalActive()) {
      showLoadingStatus("WiFi setup active");
    } else if (!wifiReady) {
      showLoadingStatus("WiFi unavailable\nRetrying...");
    } else if (recoveryBoot) {
      showLoadingStatus("Recovery mode\bReady for OTA");
    } else if (!NetworkSettings::mqttConfigured()) {
      showLoadingStatus("Open LAN page\nfor MQTT setup");
    } else if (!mqttWrapper.ready()) {
      showLoadingStatus("MQTT unavailable\nRetrying...");
    } else if (!hasConfiguration) {
      showLoadingStatus("Waiting for configuration");
    } else {
      showLoadingStatus("Waiting for\nfresh power data");
    }
  }

  homeassistant.loop(mqttWrapper.ready(), backlight.isBacklightOn(), warningValid, warning);
  display.loop();
  delay(5 * MILLIS);
}
