#pragma once

// Fallback names for devices without a saved identity.
#if __has_include("device_identity.local.h")
#include "device_identity.local.h"
#endif

#ifndef NETWORK_HOSTNAME
#define NETWORK_HOSTNAME "energy-monitor"
#endif

#ifndef MQTT_HA_DEVICENAME
#define MQTT_HA_DEVICENAME "energy_monitor"
#endif

#ifndef SYSLOG_MYHOSTNAME
#define SYSLOG_MYHOSTNAME "esp01"
#endif

#ifndef SYSLOG_MYAPPNAME
#define SYSLOG_MYAPPNAME "energymonitor"
#endif
