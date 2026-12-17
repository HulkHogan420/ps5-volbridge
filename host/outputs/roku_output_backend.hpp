// SPDX-License-Identifier: GPL-3.0-or-later
/* Built-in Roku TV ECP adapter over HTTP port 8060. */
#pragma once

#include "outputs/http_output_base.hpp"

namespace ps5vol::host {

class RokuOutputBackend final : public HttpOutputBase {
public:
  explicit RokuOutputBackend(std::unique_ptr<HttpTransport> transport)
      : HttpOutputBase(std::move(transport), "roku_tv", "Roku TV (ECP)") {}

protected:
  int default_port() const override { return 8060; }
  bool relative_volume() const override { return true; }
  bool fetch_status(int &volume_norm, int &mute, std::string &error) override;
  bool write_volume(int target_norm, std::string &error) override;
  bool write_mute(int target, std::string &error) override;
  bool write_relative_volume(int delta, std::string &error) override;
};

} // namespace ps5vol::host
