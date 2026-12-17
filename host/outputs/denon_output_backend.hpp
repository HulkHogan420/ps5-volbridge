// SPDX-License-Identifier: GPL-3.0-or-later
/* Built-in Denon/Marantz AVR control protocol over TCP port 23. */
#pragma once

#include "outputs/tcp_output_base.hpp"

namespace ps5vol::host {

class DenonOutputBackend final : public TcpOutputBase {
public:
  DenonOutputBackend() : TcpOutputBase("denon", "Denon / Marantz AVR", 23) {}

protected:
  bool setup_connection(std::string &error) override;
  bool fetch_status(int &volume_norm, int &mute, std::string &error) override;
  bool write_volume(int target_norm, std::string &error) override;
  bool write_mute(int target, std::string &error) override;

private:
  bool query_line(const std::string &command, const std::string &prefix,
                  std::string &line, std::string &error);
  bool send_command(const std::string &command, std::string &error);
};

} // namespace ps5vol::host
