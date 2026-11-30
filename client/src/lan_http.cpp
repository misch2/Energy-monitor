#include "lan_http.h"

#include <cstdlib>

namespace LanConfig {
namespace {

constexpr size_t MAX_HEADERS = 2048;
constexpr size_t MAX_BODY = 4096;

std::string lower(std::string value) {
  for (auto& c : value) {
    if (c >= 'A' && c <= 'Z') {
      c += 'a' - 'A';
    }
  }
  return value;
}

std::string trim(const std::string& value) {
  const auto begin = value.find_first_not_of(" \t");
  return begin == std::string::npos ? "" : value.substr(begin, value.find_last_not_of(" \t") - begin + 1);
}

}  // namespace

bool RequestParser::complete() const {
  return headersDone && request.body.size() == contentLength && !errorCode;
}

int RequestParser::error() const {
  return errorCode;
}

const Request& RequestParser::value() const {
  return request;
}

void RequestParser::append(const char* data, size_t length) {
  size_t position = 0;
  while (!headersDone && !errorCode && position < length) {
    const unsigned char c = data[position++];
    if ((c < 32 && c != '\r' && c != '\n' && c != '\t') || c == 127) {
      errorCode = 400;
      return;
    }
    headers += static_cast<char>(c);
    if (headers.size() > MAX_HEADERS) {
      errorCode = 431;
      return;
    }
    if (headers.size() >= 4 && headers.compare(headers.size() - 4, 4, "\r\n\r\n") == 0) {
      parseHeaders();
    }
  }
  if (!headersDone || errorCode) {
    return;
  }
  if (length - position > contentLength - request.body.size()) {
    errorCode = 400;
    return;
  }
  request.body.append(data + position, length - position);
}

void RequestParser::parseHeaders() {
  size_t end = headers.find("\r\n");
  const auto line = headers.substr(0, end);
  const auto first = line.find(' ');
  const auto second = line.find(' ', first == std::string::npos ? first : first + 1);
  if (second == std::string::npos || (line.substr(second + 1) != "HTTP/1.1" && line.substr(second + 1) != "HTTP/1.0")) {
    errorCode = 400;
    return;
  }
  request.method = line.substr(0, first);
  request.path = line.substr(first + 1, second - first - 1);
  if (request.path.empty() || request.path[0] != '/' || request.path.size() > 64 || request.path.find_first_of("?# ") != std::string::npos) {
    errorCode = 400;
    return;
  }
  if (request.method != "GET" && request.method != "POST") {
    errorCode = 405;
    return;
  }

  bool haveLength = false;
  size_t start = end + 2;
  while ((end = headers.find("\r\n", start)) != std::string::npos && end != start) {
    const auto colon = headers.find(':', start);
    if (colon == std::string::npos || colon >= end) {
      errorCode = 400;
      return;
    }
    const auto name = lower(headers.substr(start, colon - start));
    if (name.empty() || name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-!#$%&'*+.^_`|~") != std::string::npos) {
      errorCode = 400;
      return;
    }
    const auto value = trim(headers.substr(colon + 1, end - colon - 1));
    auto assign = [&](std::string& field) {
      if (!field.empty() || value.empty()) {
        errorCode = 400;
      }
      field = value;
    };
    if (name == "host") {
      assign(request.host);
    } else if (name == "origin") {
      assign(request.origin);
    } else if (name == "sec-fetch-site") {
      assign(request.fetchSite);
    } else if (name == "content-type") {
      assign(request.contentType);
    } else if (name == "content-length") {
      if (haveLength || value.empty() || value.size() > 8 || value.find_first_not_of("0123456789") != std::string::npos) {
        errorCode = 400;
        return;
      }
      haveLength = true;
      contentLength = std::strtoul(value.c_str(), nullptr, 10);
      if (contentLength > MAX_BODY) {
        errorCode = 413;
        return;
      }
    } else if (name == "transfer-encoding" || name == "expect") {
      errorCode = 400;
    }
    if (errorCode) {
      return;
    }
    start = end + 2;
  }

  if (request.host.empty() || (request.method == "GET" && contentLength)) {
    errorCode = 400;
  } else if (request.method == "POST" && !haveLength) {
    errorCode = 411;
  } else {
    headersDone = true;
    headers.clear();
  }
}

}  // namespace LanConfig
