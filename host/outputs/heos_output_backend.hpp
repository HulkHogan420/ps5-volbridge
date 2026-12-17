// SPDX-License-Identifier: GPL-3.0-or-later
/* Built-in Denon/Marantz HEOS CLI adapter over TCP port 1255. */
#pragma once

#include "json_value.hpp"
#include "outputs/tcp_output_base.hpp"

#include <string>

namespace ps5vol::host {

class HeosOutputBackend final : public TcpOutputBase {
public:
  HeosOutputBackend() : TcpOutputBase("heos", "HEOS (Denon / Marantz)", 1255) {}

  bool configure(const OutputConfig &cfg) override;

protected:
  bool setup_connection(std::string &error) override;
  bool fetch_status(int &volume_norm, int &mute, std::string &error) override;
  bool write_volume(int target_norm, std::string &error) override;
  bool write_mute(int target, std::string &error) override;

private:
  bool command(const std::string &url, const std::string &expected_command,
               json::Value &response, std::string &error);
  bool ensure_pid(std::string &error);
  bool fetch_volume(int &level, std::string &error);
  bool fetch_mute(int &mute, std::string &error);

  std::string pid_;
};

} // namespace ps5vol::host
