// SPDX-License-Identifier: GPL-3.0-or-later
/* Built-in Panasonic VIERA classic NRC/DMR SOAP adapter (port 55000). */
#pragma once

#include "outputs/http_output_base.hpp"

#include <string>

namespace ps5vol::host {

class PanasonicOutputBackend final : public HttpOutputBase {
public:
  explicit PanasonicOutputBackend(std::unique_ptr<HttpTransport> transport)
      : HttpOutputBase(std::move(transport), "panasonic", "Panasonic VIERA") {}

protected:
  int default_port() const override { return 55000; }
  bool fetch_status(int &volume_norm, int &mute, std::string &error) override;
  bool write_volume(int target_norm, std::string &error) override;
  bool write_mute(int target, std::string &error) override;

private:
  bool soap(const char *action, const std::string &params,
            const char *soap_action, std::string &body, std::string &error);
};

} // namespace ps5vol::host
