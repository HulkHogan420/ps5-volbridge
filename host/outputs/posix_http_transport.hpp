// SPDX-License-Identifier: GPL-3.0-or-later
/* Plain-HTTP POSIX transport used by host tests and development tools. */
#pragma once

#include "outputs/http_transport.hpp"

namespace ps5vol::host {

class PosixHttpTransport final : public HttpTransport {
public:
  bool request(const HttpRequest &request, HttpResponse &response) override;
  void reset() override {}
};

} // namespace ps5vol::host
