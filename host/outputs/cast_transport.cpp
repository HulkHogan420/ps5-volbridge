// SPDX-License-Identifier: GPL-3.0-or-later
#include "outputs/cast_transport.hpp"

#include "outputs/tls_socket.hpp"

#include <cstdint>
#include <string>

namespace ps5vol::host {

namespace {

void put_varint(std::string &out, uint64_t value) {
  while (value >= 0x80) {
    out.push_back(static_cast<char>((value & 0x7f) | 0x80));
    value >>= 7;
  }
  out.push_back(static_cast<char>(value & 0x7f));
}

bool read_varint(const std::string &in, size_t &pos, uint64_t &value) {
  value = 0;
  int shift = 0;
  while (pos < in.size() && shift <= 63) {
    const unsigned char c = static_cast<unsigned char>(in[pos++]);
    value |= static_cast<uint64_t>(c & 0x7f) << shift;
    if ((c & 0x80) == 0) return true;
    shift += 7;
  }
  return false;
}

void put_tag(std::string &out, int field, int wire_type) {
  put_varint(out, static_cast<uint64_t>((field << 3) | wire_type));
}

void put_string_field(std::string &out, int field, const std::string &value) {
  put_tag(out, field, 2);
  put_varint(out, value.size());
  out += value;
}

void put_int_field(std::string &out, int field, uint64_t value) {
  put_tag(out, field, 0);
  put_varint(out, value);
}

bool skip_field(const std::string &in, size_t &pos, int wire_type) {
  uint64_t len = 0;
  switch (wire_type) {
  case 0:
    return read_varint(in, pos, len);
  case 1:
    if (pos + 8 > in.size()) return false;
    pos += 8;
    return true;
  case 2:
    if (!read_varint(in, pos, len) || len > in.size() - pos) return false;
    pos += static_cast<size_t>(len);
    return true;
  case 5:
    if (pos + 4 > in.size()) return false;
    pos += 4;
    return true;
  default:
    return false;
  }
}

bool read_length_string(const std::string &in, size_t &pos, std::string &out) {
  uint64_t len = 0;
  if (!read_varint(in, pos, len) || len > in.size() - pos) return false;
  out.assign(in.data() + pos, static_cast<size_t>(len));
  pos += static_cast<size_t>(len);
  return true;
}

} // namespace

std::string cast_encode_message(const CastMessage &message) {
  std::string out;
  put_int_field(out, 1, 0);
  put_string_field(out, 2, message.source_id);
  put_string_field(out, 3, message.destination_id);
  put_string_field(out, 4, message.namespace_id);
  put_int_field(out, 5, static_cast<uint64_t>(message.payload_type));
  if (message.payload_type == 0)
    put_string_field(out, 6, message.payload);
  else
    put_string_field(out, 7, message.payload);
  std::string framed;
  const uint32_t size = static_cast<uint32_t>(out.size());
  framed.push_back(static_cast<char>((size >> 24) & 0xff));
  framed.push_back(static_cast<char>((size >> 16) & 0xff));
  framed.push_back(static_cast<char>((size >> 8) & 0xff));
  framed.push_back(static_cast<char>(size & 0xff));
  framed += out;
  return framed;
}

bool cast_decode_message(const std::string &frame, CastMessage &message) {
  message = CastMessage{};
  if (frame.size() < 4) return false;
  const uint32_t size =
      (static_cast<uint32_t>(static_cast<unsigned char>(frame[0])) << 24) |
      (static_cast<uint32_t>(static_cast<unsigned char>(frame[1])) << 16) |
      (static_cast<uint32_t>(static_cast<unsigned char>(frame[2])) << 8) |
      static_cast<uint32_t>(static_cast<unsigned char>(frame[3]));
  if (size != frame.size() - 4) return false;
  size_t pos = 4;
  while (pos < frame.size()) {
    uint64_t tag = 0;
    if (!read_varint(frame, pos, tag)) return false;
    const int field = static_cast<int>(tag >> 3);
    const int wire = static_cast<int>(tag & 7);
    if (field == 1 || field == 5) {
      uint64_t value = 0;
      if (wire != 0 || !read_varint(frame, pos, value)) return false;
      if (field == 5) message.payload_type = static_cast<int>(value);
    } else if (field == 2) {
      if (wire != 2 || !read_length_string(frame, pos, message.source_id))
        return false;
    } else if (field == 3) {
      if (wire != 2 || !read_length_string(frame, pos, message.destination_id))
        return false;
    } else if (field == 4) {
      if (wire != 2 || !read_length_string(frame, pos, message.namespace_id))
        return false;
    } else if (field == 6) {
      if (wire != 2 || !read_length_string(frame, pos, message.payload))
        return false;
    } else if (field == 7) {
      if (wire != 2 || !read_length_string(frame, pos, message.payload))
        return false;
    } else {
      if (!skip_field(frame, pos, wire)) return false;
    }
  }
  return true;
}

namespace {

class PlatformCastTransport final : public CastTransport {
public:
  bool connect(const std::string &ip, int port, int timeout_ms,
               std::string &error) override {
    return socket_.connect(ip, port, ip, timeout_ms, error);
  }
  void close() override { socket_.close(); }
  bool send(const CastMessage &message, int timeout_ms,
            std::string &error) override {
    const std::string frame = cast_encode_message(message);
    if (!socket_.write_all(frame.data(), frame.size(), timeout_ms, error)) {
      socket_.close();
      return false;
    }
    return true;
  }
  bool receive(CastMessage &message, int timeout_ms,
               std::string &error) override {
    unsigned char header[4] = {};
    if (!socket_.read_exact(header, sizeof(header), timeout_ms, error)) {
      socket_.close();
      return false;
    }
    const uint32_t size = (static_cast<uint32_t>(header[0]) << 24) |
                          (static_cast<uint32_t>(header[1]) << 16) |
                          (static_cast<uint32_t>(header[2]) << 8) | header[3];
    if (size > 65536) {
      error = "Cast message too large";
      socket_.close();
      return false;
    }
    std::string out(4, '\0');
    out[0] = header[0];
    out[1] = header[1];
    out[2] = header[2];
    out[3] = header[3];
    const size_t old = out.size();
    out.resize(old + size);
    if (size > 0 && !socket_.read_exact(&out[old], size, timeout_ms, error)) {
      socket_.close();
      return false;
    }
    if (!cast_decode_message(out, message)) {
      error = "invalid Cast message";
      socket_.close();
      return false;
    }
    return true;
  }

private:
  TlsSocket socket_;
};

} // namespace

std::unique_ptr<CastTransport> create_platform_cast_transport() {
  return std::make_unique<PlatformCastTransport>();
}

} // namespace ps5vol::host
