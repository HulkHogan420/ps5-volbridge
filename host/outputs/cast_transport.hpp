// SPDX-License-Identifier: GPL-3.0-or-later
/* Minimal Google Cast v2 protobuf framing and TLS transport. */
#pragma once

#include <cstdint>
#include <memory>
#include <string>

namespace ps5vol::host {

struct CastMessage {
  std::string source_id;
  std::string destination_id;
  std::string namespace_id;
  int payload_type = 0; /* 0 = UTF-8, 1 = binary */
  std::string payload;
};

std::string cast_encode_message(const CastMessage &message);
bool cast_decode_message(const std::string &frame, CastMessage &message);

class CastTransport {
public:
  virtual ~CastTransport() = default;
  virtual bool connect(const std::string &ip, int port, int timeout_ms,
                       std::string &error) = 0;
  virtual void close() = 0;
  virtual bool send(const CastMessage &message, int timeout_ms,
                    std::string &error) = 0;
  virtual bool receive(CastMessage &message, int timeout_ms,
                       std::string &error) = 0;
};

std::unique_ptr<CastTransport> create_platform_cast_transport();

} // namespace ps5vol::host
