// SPDX-License-Identifier: GPL-3.0-or-later
/* PS5 sceHttp-based HTTP(S) transport for custom output profiles. */
#pragma once

#include "outputs/http_transport.hpp"

namespace ps5vol::host {

class Ps5HttpTransport final : public HttpTransport {
public:
  ~Ps5HttpTransport() override;
  bool request(const HttpRequest &request, HttpResponse &response) override;
  void reset() override;

private:
  int http_ctx_ = -1;
};

} // namespace ps5vol::host
