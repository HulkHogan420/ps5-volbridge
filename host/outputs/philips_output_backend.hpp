// SPDX-License-Identifier: GPL-3.0-or-later
/* Built-in Philips TV JointSpace JSON API adapter (HTTP 1925 / HTTPS 1926). */
#pragma once

#include "outputs/http_output_base.hpp"

#include <string>

namespace ps5vol::host {

class PhilipsOutputBackend final : public HttpOutputBase {
public:
  explicit PhilipsOutputBackend(std::unique_ptr<HttpTransport> transport)
      : HttpOutputBase(std::move(transport), "philips_js",
                       "Philips TV (JointSpace)") {}

  bool configure(const OutputConfig &cfg) override;
  void reset() override;

protected:
  int default_port() const override { return 1925; }
  bool fetch_status(int &volume_norm, int &mute, std::string &error) override;
  bool write_volume(int target_norm, std::string &error) override;
  bool write_mute(int target, std::string &error) override;

private:
  bool ensure_api(std::string &error);
  bool
  api_request(const char *method, const std::string &path,
              const std::vector<std::pair<std::string, std::string>> &headers,
              const std::string &body, HttpResponse &response,
              std::string &error);
  std::vector<std::pair<std::string, std::string>> auth_headers() const;

  bool api_ready_ = false;
  std::string api_prefix_ = "/6";
  std::string scheme_ = "http";
  int port_ = 1925;
  int min_volume_ = 0;
  int max_volume_ = 100;
};

} // namespace ps5vol::host
