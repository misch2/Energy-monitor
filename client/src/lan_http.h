#pragma once

#include <cstddef>
#include <string>

namespace LanConfig {

struct Request {
  std::string method, path, host, origin, contentType, fetchSite, body;
};

class RequestParser {
 public:
  void append(const char* data, size_t length);
  bool complete() const;
  int error() const;
  const Request& value() const;

 private:
  void parseHeaders();

  Request request;
  std::string headers;
  size_t contentLength = 0;
  bool headersDone = false;
  int errorCode = 0;
};

}  // namespace LanConfig
