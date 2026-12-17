// SPDX-License-Identifier: GPL-3.0-or-later
/* Built-in local Home Assistant REST meta-output (media_player entity). */
#pragma once

#include "outputs/http_output_base.hpp"

namespace ps5vol::host {

class HomeAssistantOutputBackend final : public HttpOutputBase {
public:
  explicit HomeAssistantOutputBackend(std::unique_ptr<HttpTransport> transport)
      : HttpOutputBase(std::move(transport), "homeassistant",
                       "Home Assistant (REST)") {}

  OutputCapabilities capabilities() const override;

protected:
  int default_port() const override { return 8123; }
  bool fetch_status(int &volume_norm, int &mute, std::string &error) override;
  bool write_volume(int target_norm, std::string &error) override;
  bool write_mute(int target, std::string &error) override;

private:
  bool ha_request(const char *method, const std::string &path,
                  const std::string &body, HttpResponse &response,
                  std::string &error);
  std::string entity_id() const;
};

} // namespace ps5vol::host
