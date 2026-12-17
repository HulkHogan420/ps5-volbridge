// SPDX-License-Identifier: GPL-3.0-or-later
/* Generic UPnP MediaRenderer RenderingControl SOAP adapter. */
#pragma once

#include "outputs/http_output_base.hpp"

#include <string>
#include <vector>

namespace ps5vol::host {

class UpnpRenderingOutputBackend final : public HttpOutputBase {
public:
  explicit UpnpRenderingOutputBackend(std::unique_ptr<HttpTransport> transport)
      : HttpOutputBase(std::move(transport), "upnp", "UPnP / DLNA Renderer") {}

  bool configure(const OutputConfig &cfg) override;
  void reset() override;

protected:
  int default_port() const override { return 1400; }
  bool fetch_status(int &volume_norm, int &mute, std::string &error) override;
  bool write_volume(int target_norm, std::string &error) override;
  bool write_mute(int target, std::string &error) override;

private:
  bool discover_control_url(std::string &error);
  bool soap(const char *action, const std::string &params,
            const char *soap_action, std::string &body, std::string &error);
  std::string control_url_;

  std::string mime_;
};

} // namespace ps5vol::host
