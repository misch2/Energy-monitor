#include "logger.h"

#ifndef ENERGY_MONITOR_DEBUG
#define ENERGY_MONITOR_DEBUG 1
#endif

Logger::Logger(WiFiUDP& udpClient, Syslog& syslog)
    : udpClient(udpClient), syslog(syslog), debugEnabled(ENERGY_MONITOR_DEBUG != 0), syslogEnabled(false) {}

void Logger::debug(const char* format, ...) {
  if (!debugEnabled) {
    return;
  }

  va_list args;
  va_start(args, format);
  log(format, args);
  va_end(args);
}

void Logger::info(const char* format, ...) {
  va_list args;
  va_start(args, format);
  log(format, args);
  va_end(args);
}

void Logger::log(const char* format, va_list args) {
  char buffer[256];
  vsnprintf(buffer, sizeof(buffer), format, args);

  // Print to Serial
  Serial.print(buffer);
  Serial.print('\n');
  Serial.flush();

  // Send to syslog if enabled and WiFi connected
  if (syslogEnabled && WiFi.status() == WL_CONNECTED) {
    for (int i = 0; i < 3; i++) {
      if (syslog.log(LOG_INFO, buffer)) {
        break;
      } else {
        delay(100);
      }
    }
  } else if (syslogEnabled) {
    Serial.println(" (no syslog, WiFi not connected)");
  }
}

void Logger::setEnabled(bool enable) {
  debugEnabled = enable;
}

void Logger::setSyslogEnabled(bool enable) {
  syslogEnabled = enable;
}

bool Logger::isEnabled() const {
  return debugEnabled;
}
