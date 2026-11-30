#include "mqtt.h"

#include <algorithm>
#include <utility>

#include "network_settings.h"

void MQTTClientWrapper::init(std::function<void(char*, byte*, unsigned int)> callback) {
  if (!NetworkSettings::mqttConfigured()) return;
  client.setCallback(std::move(callback));
  client.setSocketTimeout(5);
  client.setKeepAlive(15);
  if (!client.setBufferSize(MQTT_MAX_PACKET_SIZE)) {
    Serial.println("MQTT packet buffer allocation failed");
    return;
  }
  const auto& identity = NetworkSettings::activeIdentity();
  const String availability = String("energy_monitor/") + identity.homeAssistantId + "/availability";
  const auto& services = NetworkSettings::activeServices();
  const char* user = services.mqttUser.isEmpty() ? nullptr : services.mqttUser.c_str();
  const char* password = user ? (services.mqttPassword.isEmpty() ? "" : services.mqttPassword.c_str()) : nullptr;
  workerReady = worker.begin({services.mqttHost.c_str(), services.mqttPort, user, password}, identity.hostname.c_str(), availability.c_str());
  if (!workerReady) Serial.println("MQTT connection worker unavailable");
  setMeterTopics({});
}

void MQTTClientWrapper::loop(bool wifiReady, bool wifiRecovered) {
  if (!workerReady) return;
  retryRequested = retryRequested || wifiRecovered;
  const uint32_t now = millis();
  if (connection.workerOwnsClient()) {
    DeviceNetwork::ConnectResult result;
    if (!worker.poll(result)) return;
    connection.completed(now, wifiReady && result.connected);
    if (!ready()) {
      if (result.connected) socket.stop();
      Serial.printf("MQTT connect failed (DNS=%d, state=%d, %lu ms)\n", result.brokerResolved, result.mqttState,
                    static_cast<unsigned long>(result.elapsed));
      return;
    }
    retryRequested = false;
    subscribedTopics.clear();
    subscriptionsDirty = true;
    syncSubscriptions(now);
  }

  if (ready()) {
    if (wifiReady && client.loop()) {
      if (subscriptionsDirty && uint32_t(now - lastSubscriptionAttempt) >= 5000) syncSubscriptions(now);
      return;
    }
    connection.disconnected();
    socket.stop();
    if (!wifiRecovered) connection.completed(now, false);
  }

  if (!connection.mayStart(now, wifiReady, NetworkSettings::mqttConfigured(), retryRequested)) return;
  retryRequested = false;
  connection.started(now);
  if (!worker.start(false)) connection.completed(now, false);
}

void MQTTClientWrapper::setMeterTopics(std::vector<String> topics) {
  desiredTopics = {NetworkSettings::activeServices().configTopic};
  for (auto& topic : topics) {
    if (topic.length() && std::find(desiredTopics.begin(), desiredTopics.end(), topic) == desiredTopics.end()) {
      desiredTopics.push_back(std::move(topic));
    }
  }
  subscriptionsDirty = true;
  lastSubscriptionAttempt = millis() - 5000;
}

void MQTTClientWrapper::syncSubscriptions(uint32_t now) {
  subscriptionsDirty = false;
  lastSubscriptionAttempt = now;
  for (auto topic = subscribedTopics.begin(); topic != subscribedTopics.end();) {
    if (std::find(desiredTopics.begin(), desiredTopics.end(), *topic) != desiredTopics.end()) {
      ++topic;
    } else if (client.unsubscribe(topic->c_str())) {
      topic = subscribedTopics.erase(topic);
    } else {
      subscriptionsDirty = true;
      ++topic;
    }
  }
  for (const auto& topic : desiredTopics) {
    if (std::find(subscribedTopics.begin(), subscribedTopics.end(), topic) != subscribedTopics.end()) continue;
    if (client.subscribe(topic.c_str())) {
      subscribedTopics.push_back(topic);
    } else {
      subscriptionsDirty = true;
    }
  }
}
