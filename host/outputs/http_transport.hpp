// SPDX-License-Identifier: GPL-3.0-or-later
/* Small HTTP(S) transport abstraction for user-defined output profiles. */
#pragma once

#include <string>
#include <utility>
#include <vector>

namespace ps5vol::host {

constexpr size_t kHttpTransportMaxResponseBytes = 16384;

struct HttpRequest {
  std::string method = "GET";
  std::string url;
  std::vector<std::pair<std::string, std::string>> headers;
  std::string body;
  int timeout_ms = 2000;
};

struct HttpResponse {
  int status = 0;
  std::string body;
  std::string error;

  bool ok() const { return error.empty() && status >= 200 && status < 300; }
};

class HttpTransport {
public:
  virtual ~HttpTransport() = default;
  virtual bool request(const HttpRequest &request, HttpResponse &response) = 0;
  virtual void reset() = 0;
};

} // namespace ps5vol::host
