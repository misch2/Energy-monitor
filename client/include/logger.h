#ifndef LOGGER_H
#define LOGGER_H

#include <Arduino.h>
#include <Syslog.h>
#include <WiFi.h>

#include "secrets.h"

class Logger {
 private:
  WiFiUDP& udpClient;
  Syslog& syslog;

 public:
  Logger(WiFiUDP& udpClient, Syslog& syslog);

  void debug(const char* format, ...);
  void info(const char* format, ...);

  void setEnabled(bool enable);
  void setSyslogEnabled(bool enable);
  bool isEnabled() const;

 private:
  void log(const char* format, va_list args);
  bool debugEnabled;
  bool syslogEnabled;
};

#endif  // LOGGER_H
