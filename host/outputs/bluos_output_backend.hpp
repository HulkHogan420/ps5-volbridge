// SPDX-License-Identifier: GPL-3.0-or-later
/* Built-in BluOS (Bluesound / NAD / Bluesound-based players) HTTP adapter. */
#pragma once

#include "outputs/http_output_base.hpp"

namespace ps5vol::host {

class BluosOutputBackend final : public HttpOutputBase {
public:
  explicit BluosOutputBackend(std::unique_ptr<HttpTransport> transport)
      : HttpOutputBase(std::move(transport), "bluos",
                       "BluOS (Bluesound / NAD)") {}

protected:
  int default_port() const override { return 11000; }
  bool fetch_status(int &volume_norm, int &mute, std::string &error) override;
  bool write_volume(int target_norm, std::string &error) override;
  bool write_mute(int target, std::string &error) override;
};

} // namespace ps5vol::host
