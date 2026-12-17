// SPDX-License-Identifier: GPL-3.0-or-later
/* Built-in Onkyo/Pioneer/Integra eISCP adapter over TCP port 60128. */
#pragma once

#include "outputs/tcp_output_base.hpp"

#include <string>

namespace ps5vol::host {

class OnkyoOutputBackend final : public TcpOutputBase {
public:
  OnkyoOutputBackend()
      : TcpOutputBase("onkyo", "Onkyo / Pioneer / Integra (eISCP)", 60128) {}

protected:
  bool setup_connection(std::string &error) override;
  bool fetch_status(int &volume_norm, int &mute, std::string &error) override;
  bool write_volume(int target_norm, std::string &error) override;
  bool write_mute(int target, std::string &error) override;

private:
  bool send_message(const std::string &command, const std::string &prefix,
                    std::string &payload, std::string &error);
};

} // namespace ps5vol::host
