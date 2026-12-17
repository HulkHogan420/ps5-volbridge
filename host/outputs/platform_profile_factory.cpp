// SPDX-License-Identifier: GPL-3.0-or-later
#include "outputs/profile_factory.hpp"

#include "outputs/http_profile_output.hpp"
#include "outputs/ps5_http_transport.hpp"

#include <memory>

namespace ps5vol::host {

std::unique_ptr<HttpTransport> create_platform_http_transport() {
  return std::make_unique<Ps5HttpTransport>();
}

std::unique_ptr<OutputBackend>
create_platform_http_profile_output(const OutputProfile &profile) {
  return std::make_unique<HttpProfileOutput>(profile,
                                             create_platform_http_transport());
}

} // namespace ps5vol::host
