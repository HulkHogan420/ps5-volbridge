// SPDX-License-Identifier: GPL-3.0-or-later
/* Built-in Vizio SmartCast HTTPS API adapter (relative keys + pairing). */
#pragma once

#include "outputs/http_output_base.hpp"

#include <map>
#include <string>

namespace ps5vol::host {

class VizioOutputBackend final : public HttpOutputBase {
public:
  explicit VizioOutputBackend(std::unique_ptr<HttpTransport> transport);
  ~VizioOutputBackend() override = default;

  bool pairing_supported() const override { return true; }
  bool pair_needs_pin() const override { return true; }
  bool pair(const std::string &pin,
            std::map<std::string, std::string> &credentials,
            std::string &error) override;

protected:
  std::string default_scheme() const override { return "https"; }
  int default_port() const override { return 7345; }
  bool relative_volume() const override { return true; }
  bool fetch_status(int &volume_norm, int &mute, std::string &error) override;
  bool write_volume(int target_norm, std::string &error) override;
  bool write_mute(int target, std::string &error) override;
  bool write_relative_volume(int delta, std::string &error) override;

private:
  bool api_request(const char *method, const std::string &path,
                   const std::string &body, HttpResponse &response,
                   std::string &error);
  std::string auth_header_value() const;
};

} // namespace ps5vol::host
