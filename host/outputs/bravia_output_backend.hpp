// SPDX-License-Identifier: GPL-3.0-or-later
/* Built-in Sony Bravia REST/JSON-RPC adapter with optional PSK auth. */
#pragma once

#include "json_value.hpp"
#include "outputs/http_output_base.hpp"

#include <string>

namespace ps5vol::host {

class BraviaOutputBackend final : public HttpOutputBase {
public:
  explicit BraviaOutputBackend(std::unique_ptr<HttpTransport> transport)
      : HttpOutputBase(std::move(transport), "bravia", "Sony Bravia") {}

protected:
  bool fetch_status(int &volume_norm, int &mute, std::string &error) override;
  bool write_volume(int target_norm, std::string &error) override;
  bool write_mute(int target, std::string &error) override;

private:
  bool call(const char *method, const std::string &params_json, int id,
            json::Value &result, std::string &error);
  int to_device(int norm) const;
  int to_norm(int device) const;

  int min_volume_ = 0;
  int max_volume_ = 100;
};

} // namespace ps5vol::host
