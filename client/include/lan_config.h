#pragma once

namespace LanConfig {

// Call from the main loop after the WiFiManager provisioning portal has stopped.
void service(bool wifiReady);

}  // namespace LanConfig
