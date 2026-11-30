#ifndef MQTT_H
#define MQTT_H

#include <device_connection_state.h>
#include <device_mqtt_worker.h>

#include <functional>
#include <vector>

class MQTTClientWrapper {
 public:
  explicit MQTTClientWrapper(PubSubClient& client, WiFiClient& socket) : client(client), socket(socket), worker(client, socket) {}
  void init(std::function<void(char*, byte*, unsigned int)> callback);
  void loop(bool wifiReady, bool wifiRecovered);
  bool ready() const { return connection.mainOwnsConnectedClient(); }
  void setMeterTopics(std::vector<String> topics);

 private:
  void syncSubscriptions(uint32_t now);

  PubSubClient& client;
  WiFiClient& socket;
  DeviceNetwork::ConnectionWorker worker;
  DeviceNetwork::ConnectionState connection{5000};
  std::vector<String> desiredTopics;
  std::vector<String> subscribedTopics;
  bool workerReady = false;
  bool retryRequested = false;
  bool subscriptionsDirty = true;
  uint32_t lastSubscriptionAttempt = 0;
};

#endif  // MQTT_H
