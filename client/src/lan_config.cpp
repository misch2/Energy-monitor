#include "lan_config.h"

#include <WiFi.h>
#include <device_network_config.h>
#include <esp_system.h>
#include <lwip/sockets.h>
#if __has_include(<esp_random.h>)
  #include <esp_random.h>
#endif

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <utility>

#include "lan_http.h"
#include "network_settings.h"

namespace LanConfig {
namespace {

using Form = std::map<std::string, String>;

enum class Tab { IDENTITY, SERVICES, WIFI };

struct TabLink {
  Tab tab;
  const char* path;
  const char* label;
};

constexpr TabLink tabs[] = {
    {Tab::IDENTITY, "/", "Identity"},
    {Tab::SERVICES, "/services", "MQTT and Syslog"},
    {Tab::WIFI, "/wifi", "Wi-Fi"},
};

struct Response {
  Response(const char* status = "200 OK", String body = {}, const char* contentType = "text/html; charset=utf-8", bool restart = false)
      : status(status), body(std::move(body)), contentType(contentType), restart(restart) {}

  const char* status;
  String body;
  const char* contentType;
  bool restart;
};

constexpr uint32_t REQUEST_TIMEOUT_MS = 5000;
constexpr size_t SOCKET_CHUNK = 768;

WiFiServer listener(80);
WiFiClient client;
RequestParser parser;
Response response;
String responseHeaders;
size_t sent = 0;
uint32_t acceptedAt = 0;
bool listening = false;
char token[33];

void renewToken() {
  for (size_t offset = 0; offset < 32; offset += 8) {
    snprintf(token + offset, 9, "%08lx", static_cast<unsigned long>(esp_random()));
  }
}

bool allowedHost(const Request& request) {
  String host(request.host.c_str());
  if (host.endsWith(":80")) {
    host.remove(host.length() - 3);
  }
  const String& hostname = NetworkSettings::activeIdentity().hostname;
  return host == WiFi.localIP().toString() || host.equalsIgnoreCase(hostname) || host.equalsIgnoreCase(hostname + ".local");
}

bool sameOrigin(const Request& request) {
  const String origin(request.origin.c_str());
  const String expected = String("http://") + request.host.c_str();
  return (origin.isEmpty() || origin.equalsIgnoreCase(expected)) &&
         (request.fetchSite.empty() || request.fetchSite == "same-origin" || request.fetchSite == "none");
}

Response reject(const char* status, const char* message) {
  return {status, message, "text/plain; charset=utf-8"};
}

String escapeHtml(const String& value) {
  String escaped(value);
  escaped.replace("&", "&amp;");
  escaped.replace("<", "&lt;");
  escaped.replace(">", "&gt;");
  escaped.replace("\"", "&quot;");
  escaped.replace("'", "&#39;");
  return escaped;
}

void input(String& page, const char* label, const char* name, const String& value, const char* attributes = "") {
  page += String("<label>") + label + "<input name=\"" + name + "\" value=\"" + escapeHtml(value) + "\" " + attributes + "></label>";
}

void startForm(String& page, const char* action) {
  page += String("<form method=\"post\" action=\"/config\"><input type=\"hidden\" name=\"token\" value=\"") + token +
          "\"><input type=\"hidden\" name=\"action\" value=\"" + action + "\">";
}

void renderIdentity(String& html) {
  const auto identity = NetworkSettings::savedIdentity();
  html += F("<h2>Identity</h2>");
  startForm(html, "identity");
  html += F("<div class=\"grid\">");
  input(html, "Wi-Fi and OTA hostname", "hostname", identity.hostname, "required maxlength=\"31\" autocomplete=\"off\" spellcheck=\"false\"");
  input(html, "Home Assistant ID", "homeAssistantId", identity.homeAssistantId, "required maxlength=\"64\" autocomplete=\"off\" spellcheck=\"false\"");
  input(html, "Syslog hostname", "syslogHostname", identity.syslogHostname, "required maxlength=\"255\"");
  input(html, "Syslog app name", "syslogAppName", identity.syslogAppName, "required maxlength=\"48\"");
  html += F("</div><small>Changing the Home Assistant ID creates new entities.</small><button>Save identity</button></form>");
}

void renderServices(String& html) {
  using namespace NetworkSettings;
  bool settingsSaved = false;
  const Services settings = savedServices(&settingsSaved);

  html += F("<h2>MQTT and Syslog</h2>");
  if (!mqttConfigured()) {
    html += F("<p>Save broker settings and restart to enable MQTT and Home Assistant.</p>");
  }
  startForm(html, "services");
  html += F("<div class=\"grid\">");
  input(html, "MQTT broker", "mqttHost", settings.mqttHost, "required maxlength=\"253\"");
  input(html, "MQTT port", "mqttPort", String(settings.mqttPort), "required type=\"number\" min=\"1\" max=\"65535\"");
  input(html, "Retained configuration topic", "configTopic", settings.configTopic, "required maxlength=\"256\"");
  input(html, "MQTT username", "mqttUser", "", "autocomplete=\"off\" maxlength=\"128\"");
  input(html, "MQTT password", "mqttPassword", "", "type=\"password\" autocomplete=\"new-password\" maxlength=\"128\"");
  html += F(R"HTML(<div><small>Leave credentials blank to keep their current values.</small>
<label><input type="checkbox" name="anonymous" value="1")HTML");
  if (settingsSaved && settings.mqttUser.isEmpty()) html += F(" checked");
  html += F(R"HTML(> Use anonymous MQTT</label>
<label><input type="checkbox" name="clearPassword" value="1"> Use an empty MQTT password</label></div>)HTML");
  input(html, "Syslog server", "syslogHost", settings.syslogHost, "maxlength=\"253\" placeholder=\"Leave blank to disable\"");
  input(html, "Syslog port", "syslogPort", String(settings.syslogPort), "required type=\"number\" min=\"1\" max=\"65535\"");
  html += F("</div><button>Save settings</button></form>");
}

void renderWifi(String& html) {
  using namespace NetworkSettings;
  WifiCredentials staged;
  const bool pendingWifi = readStagedWifi(staged);

  html += F("<h2>Wi-Fi</h2>");
  if (pendingWifi) {
    html += "<p>Staged network <strong>" + escapeHtml(staged.ssid) + "</strong></p>";
  }
  startForm(html, "wifi");
  html += F("<div class=\"grid\">");
  input(html, "Network name (SSID)", "ssid", pendingWifi ? staged.ssid : WiFi.SSID(), "required maxlength=\"32\"");
  input(html, "Wi-Fi password", "wifiPassword", "", "type=\"password\" autocomplete=\"new-password\" maxlength=\"64\"");
  html += F(R"HTML(</div><small>A blank password keeps the password for the same network.</small>
<label><input type="checkbox" name="openWifi" value="1"> Use an open network</label>
<button>Stage Wi-Fi change</button></form>)HTML");
  if (pendingWifi) {
    startForm(html, "cancelWifi");
    html += F("<button>Cancel Wi-Fi change</button></form>");
  }
}

Response page(Tab selectedTab, const char* status = "200 OK", const char* message = nullptr) {
  String html;
  html.reserve(5600);
  html += F(R"HTML(<!doctype html><html lang="en"><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Energy Monitor settings</title>
<style>
*{box-sizing:border-box}body{font:16px/1.5 system-ui;color:#182733;background:#eef3f5;margin:0}
main{max-width:52rem;margin:auto;padding:2rem 1rem}h1,h2,p{margin:0 0 .75rem}
nav{display:flex;flex-wrap:wrap;gap:.4rem}nav a{color:#135758;border:1px solid #71838f;border-radius:.4rem;padding:.35rem .75rem}
nav a[aria-current]{background:#135758;color:white;text-decoration:none;font-weight:600}
section,.notice{background:#fff;border:1px solid #c8d5db;border-radius:.5rem;padding:1rem;margin:1rem 0}
.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(min(100%,15rem),1fr));gap:.75rem}
label{display:block;margin-bottom:.6rem}input:not([type=checkbox]){display:block;width:100%;padding:.5rem;border:1px solid #71838f;border-radius:.25rem}
button{font:inherit;font-weight:600;border:1px solid #135758;border-radius:.25rem;background:#135758;color:white;padding:.4rem .8rem;cursor:pointer}
form+form{margin-top:.75rem}small{display:block;margin-bottom:.75rem}
</style>
<main><h1>Energy Monitor settings</h1><p>)HTML");
  html += escapeHtml(NetworkSettings::activeIdentity().hostname);
  html += " &middot; " + WiFi.localIP().toString() + "</p>";
  html += F("<nav aria-label=\"Settings\">");
  for (const auto& tab : tabs) {
    html += F("<a href=\"");
    html += tab.path;
    html += '"';
    if (tab.tab == selectedTab) html += F(" aria-current=\"page\"");
    html += '>';
    html += tab.label;
    html += F("</a>");
  }
  html += F("</nav>");
  if (message) {
    html += "<p class=\"notice\" role=\"status\">" + escapeHtml(message) + "</p>";
  }

  html += F("<section>");
  switch (selectedTab) {
    case Tab::IDENTITY:
      renderIdentity(html);
      break;
    case Tab::SERVICES:
      renderServices(html);
      break;
    case Tab::WIFI:
      renderWifi(html);
      break;
  }
  html += F("</section><section><h2>Apply changes</h2><p>Saved settings and staged Wi-Fi changes take effect after restart.</p>");
  startForm(html, "restart");
  html += F("<button>Restart device</button></form></section></main>");
  return {status, std::move(html)};
}

int hexDigit(unsigned char c) {
  if (c >= '0' && c <= '9') {
    return c - '0';
  }
  if (c >= 'a' && c <= 'f') {
    return c - 'a' + 10;
  }
  if (c >= 'A' && c <= 'F') {
    return c - 'A' + 10;
  }
  return -1;
}

bool decode(const std::string& encoded, String& value) {
  if (!encoded.empty() && !value.reserve(encoded.size())) {
    return false;
  }
  for (size_t i = 0; i < encoded.size(); ++i) {
    unsigned char c = encoded[i];
    if (c == '%') {
      if (i + 2 >= encoded.size()) {
        return false;
      }
      const int high = hexDigit(encoded[++i]);
      const int low = hexDigit(encoded[++i]);
      if (high < 0 || low < 0) {
        return false;
      }
      c = static_cast<unsigned char>(16 * high + low);
    } else if (c == '+') {
      c = ' ';
    }
    if (c < 32 || c == 127 || !value.concat(static_cast<char>(c))) {
      return false;
    }
  }
  return true;
}

bool parseForm(const std::string& body, Form& form) {
  for (size_t start = 0; start < body.size();) {
    const size_t end = body.find('&', start);
    const size_t equal = body.find('=', start);
    if (equal == std::string::npos || equal >= end || equal == start || equal - start > 16 || form.size() >= 12) {
      return false;
    }
    String value;
    const size_t length = (end == std::string::npos ? body.size() : end) - equal - 1;
    if (!decode(body.substr(equal + 1, length), value) || !form.emplace(body.substr(start, equal - start), std::move(value)).second) {
      return false;
    }
    if (end == std::string::npos) {
      return true;
    }
    start = end + 1;
  }
  return false;
}

Response saveIdentity(Form& form) {
  const NetworkSettings::Identity identity{form["hostname"], form["homeAssistantId"], form["syslogHostname"], form["syslogAppName"]};
  if (const char* error = NetworkSettings::identityError(identity)) {
    return page(Tab::IDENTITY, "400 Bad Request", error);
  }
  if (!NetworkSettings::saveIdentity(identity)) {
    return page(Tab::IDENTITY, "500 Internal Server Error", "Unable to save device identity.");
  }

  renewToken();
  return page(Tab::IDENTITY, "200 OK", "Identity saved. Restart to apply it.");
}

Response saveServices(Form& form) {
  using DeviceNetwork::CredentialEdit;
  bool settingsSaved = false;
  NetworkSettings::Services settings = NetworkSettings::savedServices(&settingsSaved);
  const String& user = form["mqttUser"];
  const String& password = form["mqttPassword"];
  const bool anonymous = form["anonymous"] == "1";
  const auto passwordEdit = DeviceNetwork::credentialEdit(password.c_str(), form["clearPassword"] == "1");
  settings.mqttHost = form["mqttHost"];
  settings.configTopic = form["configTopic"];
  settings.syslogHost = form["syslogHost"];

  if (!DeviceNetwork::validServer(settings.mqttHost.c_str()) || !DeviceNetwork::validServer(settings.syslogHost.c_str(), true) ||
      !DeviceNetwork::parsePort(form["mqttPort"].c_str(), settings.mqttPort) || !DeviceNetwork::parsePort(form["syslogPort"].c_str(), settings.syslogPort)) {
    return page(Tab::SERVICES, "400 Bad Request", "Enter valid hostnames or IPv4 addresses and ports from 1 to 65535.");
  }
  if (settings.configTopic.isEmpty() || settings.configTopic.length() > 256 || strpbrk(settings.configTopic.c_str(), "#+")) {
    return page(Tab::SERVICES, "400 Bad Request", "Enter an MQTT configuration topic without wildcards.");
  }
  if (user.length() > 128 || password.length() > 128 || passwordEdit == CredentialEdit::INVALID ||
      (anonymous && (!user.isEmpty() || !password.isEmpty()))) {
    return page(Tab::SERVICES, "400 Bad Request", "Choose anonymous MQTT or enter credentials. Select an empty password only when the password field is blank.");
  }
  if (anonymous) {
    settings.mqttUser = "";
    settings.mqttPassword = "";
  } else {
    if (!user.isEmpty()) settings.mqttUser = user;
    if (passwordEdit != CredentialEdit::KEEP) settings.mqttPassword = password;
    if (settings.mqttUser.isEmpty() || (!settingsSaved && settings.mqttPassword.isEmpty() && passwordEdit != CredentialEdit::CLEAR)) {
      return page(Tab::SERVICES, "400 Bad Request", "Enter MQTT credentials, select an empty password if intended, or choose anonymous MQTT.");
    }
  }
  if (!NetworkSettings::saveServices(settings)) {
    return page(Tab::SERVICES, "500 Internal Server Error", "Unable to save network settings.");
  }

  renewToken();
  return page(Tab::SERVICES, "200 OK", "Settings saved. Restart to apply them.");
}

Response stageWifi(Form& form) {
  using namespace NetworkSettings;
  WifiCredentials candidate{form["ssid"], form["wifiPassword"]};
  const auto passwordEdit = DeviceNetwork::credentialEdit(candidate.password.c_str(), form["openWifi"] == "1");
  if (passwordEdit == DeviceNetwork::CredentialEdit::INVALID) {
    return page(Tab::WIFI, "400 Bad Request", "Enter a password or select an open network.");
  }
  if (passwordEdit == DeviceNetwork::CredentialEdit::KEEP) {
    WifiCredentials saved;
    if ((readStagedWifi(saved) && saved.ssid == candidate.ssid) || (readCurrentWifi(saved) && saved.ssid == candidate.ssid)) {
      candidate.password = saved.password;
    } else {
      return page(Tab::WIFI, "400 Bad Request", "Enter a password for the new network or select an open network.");
    }
  }
  if (!validWifi(candidate)) {
    return page(Tab::WIFI, "400 Bad Request", "Use a network name of 1 to 32 bytes and a password of 8 to 63 bytes or a 64-digit hexadecimal key.");
  }
  if (!NetworkSettings::stageWifi(candidate)) {
    return page(Tab::WIFI, "500 Internal Server Error", "Unable to stage the Wi-Fi change.");
  }

  renewToken();
  return page(Tab::WIFI, "200 OK", "Wi-Fi change staged. Restart to apply it.");
}

Response handleRequest(const Request& request) {
  if (!allowedHost(request)) {
    return reject("403 Forbidden", "Open this page using the device IP or hostname.");
  }
  if (request.method == "GET") {
    if (request.path == "/config") return page(Tab::IDENTITY);
    for (const auto& tab : tabs) {
      if (request.path == tab.path) return page(tab.tab);
    }
  }
  if (request.method != "POST" || request.path != "/config") {
    return reject("404 Not Found", "Page not found.");
  }
  if (!sameOrigin(request)) {
    return reject("403 Forbidden", "Submit the form from the device page.");
  }
  if (request.contentType != "application/x-www-form-urlencoded") {
    return reject("415 Unsupported Media Type", "Submit the settings form from the device page.");
  }

  Form form;
  if (!parseForm(request.body, form)) {
    return reject("400 Bad Request", "Invalid settings form.");
  }
  if (form["token"] != token) {
    return page(Tab::IDENTITY, "403 Forbidden", "The page has expired. Review the settings and try again.");
  }

  const String& action = form["action"];
  if (action == "identity") {
    return saveIdentity(form);
  }
  if (action == "services") {
    return saveServices(form);
  }
  if (action == "wifi") {
    return stageWifi(form);
  }
  if (action == "cancelWifi") {
    if (!NetworkSettings::cancelStagedWifi()) {
      return page(Tab::WIFI, "500 Internal Server Error", "Unable to cancel the Wi-Fi change.");
    }
    renewToken();
    return page(Tab::WIFI, "200 OK", "Wi-Fi change cancelled.");
  }
  if (action == "restart") {
    return {
        "200 OK",
        "<!doctype html><title>Energy Monitor restarting</title>"
        "<p>Energy Monitor is restarting. Reopen the settings page once the device reconnects.</p>",
        "text/html; charset=utf-8",
        true,
    };
  }
  return reject("400 Bad Request", "Unknown settings action.");
}

Response malformedRequest(int code) {
  switch (code) {
    case 405:
      return reject("405 Method Not Allowed", "Use GET or POST.");
    case 411:
      return reject("411 Length Required", "Submit the settings form from the device page.");
    case 413:
      return reject("413 Payload Too Large", "The settings form is too large.");
    case 431:
      return reject("431 Request Header Fields Too Large", "The request headers are too large.");
    default:
      return reject("400 Bad Request", "Invalid request.");
  }
}

void closeClient() {
  client.stop();
  parser = RequestParser{};
  response = Response{};
  responseHeaders = String{};
  sent = 0;
}

void prepareResponse(Response result) {
  response = std::move(result);
  responseHeaders =
      String("HTTP/1.1 ") + response.status + "\r\nContent-Type: " + response.contentType + "\r\nContent-Length: " + response.body.length() +
      "\r\nConnection: close\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nReferrer-Policy: same-origin\r\n"
      "Content-Security-Policy: default-src 'none'; style-src 'unsafe-inline'; form-action 'self'; frame-ancestors 'none'; base-uri 'none'\r\n\r\n";
}

void readRequest() {
  char buffer[SOCKET_CHUNK];
  const int received = ::recv(client.fd(), buffer, sizeof(buffer), MSG_DONTWAIT);
  if (received <= 0) {
    if (received == 0 || (errno != EWOULDBLOCK && errno != EAGAIN)) {
      closeClient();
    }
    return;
  }

  parser.append(buffer, static_cast<size_t>(received));
  if (parser.error()) {
    prepareResponse(malformedRequest(parser.error()));
  } else if (parser.complete()) {
    prepareResponse(handleRequest(parser.value()));
  }
}

bool writeResponse() {
  const bool writingHeaders = sent < responseHeaders.length();
  const size_t offset = writingHeaders ? sent : sent - responseHeaders.length();
  const String& data = writingHeaders ? responseHeaders : response.body;
  const size_t length = std::min(SOCKET_CHUNK, static_cast<size_t>(data.length()) - offset);
  if (length) {
    const int written = ::send(client.fd(), data.c_str() + offset, length, MSG_DONTWAIT);
    if (written <= 0) {
      if (written == 0 || (errno != EWOULDBLOCK && errno != EAGAIN)) {
        closeClient();
      }
      return false;
    }
    sent += written;
  }

  if (sent == responseHeaders.length() + response.body.length()) {
    const bool restart = response.restart;
    closeClient();
    return restart;
  }
  return false;
}

}  // namespace

void service(bool wifiReady) {
  static uint32_t restartAt = 0;
  static bool restarting = false;
  const uint32_t now = millis();
  if (restarting) {
    if (uint32_t(now - restartAt) >= 250) {
      ESP.restart();
    }
    return;
  }

  if (!wifiReady) {
    if (listening) {
      closeClient();
      listener.end();
      listening = false;
    }
    return;
  }
  if (!listening) {
    listener.begin();
    if (!listener) {
      return;
    }
    listener.setNoDelay(true);
    renewToken();
    listening = true;
  }
  if (client.fd() < 0) {
    client = listener.accept();
    if (client.fd() < 0) {
      return;
    }
    acceptedAt = now;
  }
  if (uint32_t(now - acceptedAt) >= REQUEST_TIMEOUT_MS) {
    closeClient();
    return;
  }

  if (responseHeaders.isEmpty()) {
    readRequest();
  } else if (writeResponse()) {
    restartAt = now;
    restarting = true;
  }
}

}  // namespace LanConfig
