# Energy monitor

<img src="https://github.com/misch2/Energy-monitor/assets/16558674/e00ca47c-de77-4387-88d9-d7293dbf7d3d" width="250">
<img src="https://github.com/misch2/Energy-monitor/assets/16558674/7e6d5f3c-2ffe-474d-a688-5506f240db03" width="250">

A simple device created from an [ESP32 with 3.5" capacitive touch LCD](https://www.aliexpress.com/item/1005004632953455.html?spm=a2g0o.order_list.order_list_main.66.858e1802IwIcM3) using [Shelly EM](https://www.shelly.com/en/products/shop/shelly-em-120a/shelly-em-50a) as a power meter. 

The device subscribes to MQTT topic where Shelly publishes the current power consumption. It then displays the total consumption together with the remaining power available. If there are appliances defined with their power consumption then the device is able to display warning whenever the current consumption is approaching the limit and some of the appliances should not be turned on.

It automatically turns the display (backlight) off after 30 seconds but can be turned on/off anytime by just touching it. In case of any warnings it turns on automatically. There is also a hysteresis implemented for the 10-seconds maximum of power consumption so that the warnings won't be flickering and constantly changing.

# Compiling

1. Create include/secrets.h (see the `client/include/secrets.example.h` for an example).
1. Check the defines in platformio.ini and update them if needed (e.g. if you are using a different board or display).
1. Build and upload the firmware to the board.
1. Publish the configuration JSON to a retained MQTT topic defined in `secrets.h` (see above). I have used MQTT Explorer to do this. An example config can be found in `client/config.example.json`.
1. Enjoy

# Some details

While Wi-Fi or the MQTT broker is unavailable, the display shows what it is
waiting for and keeps handling touch. It reconnects automatically and restores
the retained configuration subscription and the configured meter subscriptions.
ArduinoOTA is available whenever Wi-Fi has an IP, even if the broker is down.
If the main meter goes quiet for 60 seconds, the display waits for a fresh
reading and the Home Assistant warning becomes unavailable.

The WiFiManager setup portal remains available for first-time provisioning.
If a configured device cannot get online during the first two minutes after boot,
it offers the portal once for up to two minutes, then continues retrying its saved
network. Once online, it retries the saved network through subsequent outages.

Having the config in MQTT means that any change is applied immediately. This is nice because it allows easy configuration changes without a need for restart.

The configuration topic should always be published as "retained" so that the configuration is applied after a restart.

# Caveats

`MQTT_MAX_PACKET_SIZE` must be defined in platformio.ini `build_flags` to be able to receive the configuration JSON. I have used the following value: `-D MQTT_MAX_PACKET_SIZE=8192`

This value should account for a largest JSON config you're going to use. 

> ⚠️ If the device gets seemingly stuck at the "Loading config" screen then this value is probably set too small and the PubSubClient library is skipping the MQTT message silently as it's too large. 

