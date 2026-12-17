// SPDX-License-Identifier: GPL-3.0-or-later
/* Platform factory for HTTP profile output backends. */
#pragma once

#include "outputs/http_transport.hpp"
#include "outputs/output_backend.hpp"
#include "outputs/profile.hpp"

#include <memory>

namespace ps5vol::host {

std::unique_ptr<HttpTransport> create_platform_http_transport();
std::unique_ptr<OutputBackend>
create_platform_http_profile_output(const OutputProfile &profile);

} // namespace ps5vol::host
