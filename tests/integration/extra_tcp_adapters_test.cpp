// SPDX-License-Identifier: GPL-3.0-or-later
/* Socket-level tests for TCP and WebSocket built-in adapters. */
#include "mock_tcp_server.hpp"

#include "json_value.hpp"
#include "outputs/denon_output_backend.hpp"
#include "outputs/heos_output_backend.hpp"
#include "outputs/lg_output_backend.hpp"
#include "outputs/onkyo_output_backend.hpp"
#include "outputs/samsung_output_backend.hpp"
#include "outputs/websocket_client.hpp"

#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <vector>

using namespace ps5vol::host;
namespace json = ps5vol::json;
using testutil::MockTcpServer;

namespace {

bool send_all_fd(int fd, const void *data, size_t len) {
  const char *p = static_cast<const char *>(data);
  size_t sent = 0;
  while (sent < len) {
    const ssize_t n = send(fd, p + sent, len - sent, MSG_NOSIGNAL);
    if (n <= 0) return false;
    sent += static_cast<size_t>(n);
  }
  return true;
}

bool recv_exact_fd(int fd, void *out, size_t len) {
  char *p = static_cast<char *>(out);
  size_t got = 0;
  while (got < len) {
    const ssize_t n = recv(fd, p + got, len - got, 0);
    if (n <= 0) return false;
    got += static_cast<size_t>(n);
  }
  return true;
}

std::string read_line_crlf(int fd, char terminator = '\n') {
  std::string out;
  for (;;) {
    char c = 0;
    if (recv(fd, &c, 1, 0) <= 0) return "";
    if (c == terminator) break;
    if (c != '\r') out.push_back(c);
  }
  return out;
}

std::string read_headers(int fd) {
  std::string out;
  while (out.find("\r\n\r\n") == std::string::npos) {
    char c = 0;
    if (recv(fd, &c, 1, 0) <= 0) return "";
    out.push_back(c);
  }
  return out;
}

void ws_send_frame_server(int fd, bool fin, unsigned char opcode,
                          const std::string &text) {
  std::string frame;
  frame.push_back(static_cast<char>((fin ? 0x80 : 0x00) | (opcode & 0x0f)));
  if (text.size() <= 125) {
    frame.push_back(static_cast<char>(text.size()));
  } else {
    frame.push_back(static_cast<char>(126));
    frame.push_back(static_cast<char>((text.size() >> 8) & 0xff));
    frame.push_back(static_cast<char>(text.size() & 0xff));
  }
  frame += text;
  send_all_fd(fd, frame.data(), frame.size());
}

void ws_send_server(int fd, const std::string &text) {
  ws_send_frame_server(fd, true, 0x1, text);
}

bool ws_recv_client(int fd, std::string &text) {
  text.clear();
  unsigned char head[2] = {};
  if (!recv_exact_fd(fd, head, 2)) return false;
  uint64_t len = head[1] & 0x7f;
  if (len == 126) {
    unsigned char ext[2] = {};
    if (!recv_exact_fd(fd, ext, 2)) return false;
    len = (static_cast<uint64_t>(ext[0]) << 8) | ext[1];
  }
  unsigned char mask[4] = {};
  if ((head[1] & 0x80) && !recv_exact_fd(fd, mask, 4)) return false;
  std::string payload(static_cast<size_t>(len), '\0');
  if (len && !recv_exact_fd(fd, &payload[0], payload.size())) return false;
  if (head[1] & 0x80)
    for (size_t i = 0; i < payload.size(); ++i)
      payload[i] = static_cast<char>(static_cast<unsigned char>(payload[i]) ^
                                     mask[i % 4]);
  text = payload;
  return true;
}

void ws_handshake(int fd) {
  (void)read_headers(fd);
  const std::string resp =
      "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n"
      "Connection: Upgrade\r\nSec-WebSocket-Accept: dummy\r\n\r\n";
  send_all_fd(fd, resp.data(), resp.size());
}

std::string json_id(const json::Value &root) {
  const json::Value *id = root.find("id");
  return id && id->is_string() ? id->string_value : "";
}

void test_denon() {
  struct State {
    std::mutex mu;
    int volume = 49;
    bool mute = false;
  } state;
  MockTcpServer server([&](int fd) {
    for (;;) {
      const std::string line = read_line_crlf(fd, '\r');
      if (line.empty()) return;
      std::lock_guard<std::mutex> lock(state.mu);
      std::string reply;
      if (line == "MV?") {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "MV%02d\r\n", state.volume);
        reply = buf;
      } else if (line == "MU?") {
        reply = state.mute ? "MUON\r\n" : "MUOFF\r\n";
      } else if (line.rfind("MV", 0) == 0 && line.size() >= 4) {
        state.volume = std::atoi(line.c_str() + 2);
        reply = line + "\r\n";
      } else if (line == "MUON" || line == "MUOFF") {
        state.mute = line == "MUON";
        reply = line + "\r\n";
      }
      if (!reply.empty()) send_all_fd(fd, reply.data(), reply.size());
    }
  });
  DenonOutputBackend denon;
  OutputConfig cfg;
  cfg.id = "denon";
  cfg.ip = "127.0.0.1";
  cfg.port = server.port();
  cfg.step = 5;
  assert(denon.configure(cfg));
  assert(denon.open() && denon.sync());
  assert(denon.state().volume == 50 && denon.state().mute == 0);
  denon.volume_up(1);
  assert(denon.state().volume == 55);
  denon.toggle_mute(2);
  assert(denon.state().mute == 1);
  denon.volume_down(3);
  assert(denon.state().mute == 0 && denon.state().volume == 50);
}

void test_heos() {
  struct State {
    std::mutex mu;
    int level = 40;
    bool mute = false;
    int commands = 0;
  } state;
  MockTcpServer server([&](int fd) {
    for (;;) {
      const std::string line = read_line_crlf(fd, '\n');
      if (line.empty()) return;
      std::lock_guard<std::mutex> lock(state.mu);
      ++state.commands;
      std::string command;
      std::string message;
      std::string payload = "{}";
      if (line == "heos://player/get_players") {
        command = "player/get_players";
        payload = "[{\"pid\":42,\"ip\":\"127.0.0.1\"}]";
      } else if (line.rfind("heos://player/get_volume", 0) == 0) {
        command = "player/get_volume";
        message = "pid=42&level=" + std::to_string(state.level);
      } else if (line.rfind("heos://player/set_volume", 0) == 0) {
        command = "player/set_volume";
        const size_t p = line.find("level=");
        if (p != std::string::npos)
          state.level = std::atoi(line.c_str() + p + 6);
      } else if (line.rfind("heos://player/get_mute", 0) == 0) {
        command = "player/get_mute";
        message = std::string("pid=42&state=") + (state.mute ? "on" : "off");
      } else if (line.rfind("heos://player/set_mute", 0) == 0) {
        command = "player/set_mute";
        state.mute = line.find("state=on") != std::string::npos;
      }
      std::string out =
          "{\"heos\":{\"command\":\"" + command + "\",\"result\":\"success\"";
      if (!message.empty()) out += ",\"message\":\"" + message + "\"";
      out += "},\"payload\":" + payload + "}\r\n";
      send_all_fd(fd, out.data(), out.size());
    }
  });
  HeosOutputBackend heos;
  OutputConfig cfg;
  cfg.id = "heos";
  cfg.ip = "127.0.0.1";
  cfg.port = server.port();
  cfg.step = 5;
  assert(heos.configure(cfg));
  assert(heos.open() && heos.sync());
  assert(heos.state().volume == 40 && heos.state().mute == 0);
  heos.volume_up(1);
  assert(heos.state().volume == 45);
  heos.toggle_mute(2);
  assert(heos.state().mute == 1);
}

void test_onkyo() {
  struct State {
    std::mutex mu;
    int volume = 50;
    bool mute = false;
  } state;
  auto send_packet = [](int fd, const std::string &message) {
    std::string data = "!1" + message + "\x1a\r\n";
    std::string packet = "ISCP";
    auto append32 = [&](uint32_t v) {
      packet.push_back(static_cast<char>((v >> 24) & 0xff));
      packet.push_back(static_cast<char>((v >> 16) & 0xff));
      packet.push_back(static_cast<char>((v >> 8) & 0xff));
      packet.push_back(static_cast<char>(v & 0xff));
    };
    append32(16);
    append32(static_cast<uint32_t>(data.size()));
    packet.push_back(1);
    packet += std::string(3, '\0');
    packet += data;
    send_all_fd(fd, packet.data(), packet.size());
  };
  MockTcpServer server([&](int fd) {
    for (;;) {
      unsigned char header[16] = {};
      if (!recv_exact_fd(fd, header, sizeof(header))) return;
      const uint32_t data_size = (static_cast<uint32_t>(header[8]) << 24) |
                                 (static_cast<uint32_t>(header[9]) << 16) |
                                 (static_cast<uint32_t>(header[10]) << 8) |
                                 header[11];
      if (data_size == 0 || data_size > 4096) return;
      std::string data(data_size, '\0');
      if (!recv_exact_fd(fd, &data[0], data.size())) return;
      std::string command = data.substr(2);
      while (!command.empty() &&
             (command.back() == '\r' || command.back() == '\n' ||
              command.back() == '\0'))
        command.pop_back();
      std::lock_guard<std::mutex> lock(state.mu);
      if (command == "MVLQSTN") {
        char buf[16];
        std::snprintf(buf, sizeof(buf), "MVL%02X", state.volume);
        send_packet(fd, buf);
      } else if (command == "AMTQSTN") {
        send_packet(fd, state.mute ? "AMT01" : "AMT00");
      } else if (command.rfind("MVL", 0) == 0) {
        state.volume =
            static_cast<int>(std::strtol(command.c_str() + 3, nullptr, 16));
        send_packet(fd, command);
      } else if (command == "AMT01" || command == "AMT00") {
        state.mute = command == "AMT01";
        send_packet(fd, command);
      }
    }
  });
  OnkyoOutputBackend onkyo;
  OutputConfig cfg;
  cfg.id = "onkyo";
  cfg.ip = "127.0.0.1";
  cfg.port = server.port();
  cfg.step = 5;
  assert(onkyo.configure(cfg));
  assert(onkyo.open() && onkyo.sync());
  assert(onkyo.state().volume == 50 && onkyo.state().mute == 0);
  onkyo.volume_up(1);
  assert(onkyo.state().volume == 55);
  onkyo.toggle_mute(2);
  assert(onkyo.state().mute == 1);
}

void test_lg() {
  struct State {
    std::mutex mu;
    int volume = 30;
    bool mute = false;
    std::string client_key = "client-key-123";
  } state;
  MockTcpServer server([&](int fd) {
    ws_handshake(fd);
    for (;;) {
      std::string text;
      if (!ws_recv_client(fd, text)) return;
      json::Value root;
      if (!json::parse(text, root, nullptr) || !root.is_object()) continue;
      std::lock_guard<std::mutex> lock(state.mu);
      const std::string id = json_id(root);
      const json::Value *type = root.find("type");
      if (type && type->is_string() && type->string_value == "register") {
        ws_send_server(fd, "{\"id\":\"" + id +
                               "\",\"type\":\"response\",\"payload\":{"
                               "\"client-key\":\"" +
                               state.client_key + "\",\"returnValue\":true}}");
        continue;
      }
      const json::Value *uri = root.find("uri");
      if (!uri || !uri->is_string()) continue;
      if (uri->string_value == "ssap://audio/getVolume") {
        ws_send_server(fd,
                       "{\"id\":\"" + id +
                           "\",\"type\":\"response\",\"payload\":{\"volume\":" +
                           std::to_string(state.volume) +
                           ",\"muted\":" + (state.mute ? "true" : "false") +
                           ",\"returnValue\":true}}");
      } else if (uri->string_value == "ssap://audio/setVolume") {
        const json::Value *payload = root.find("payload");
        if (payload && payload->is_object()) {
          if (const json::Value *v = payload->find("volume"))
            state.volume = static_cast<int>(v->number);
        }
        ws_send_server(fd, "{\"id\":\"" + id +
                               "\",\"type\":\"response\",\"payload\":{"
                               "\"returnValue\":true}}");
      } else if (uri->string_value == "ssap://audio/setMute") {
        const json::Value *payload = root.find("payload");
        if (payload && payload->is_object()) {
          int m = 0;
          if (const json::Value *v = payload->find("mute")) {
            if (json::to_mute(*v, m)) state.mute = m != 0;
          }
        }
        ws_send_server(fd, "{\"id\":\"" + id +
                               "\",\"type\":\"response\",\"payload\":{"
                               "\"returnValue\":true}}");
      }
    }
  });
  LgWebosOutputBackend lg;
  OutputConfig cfg;
  cfg.id = "lg_webos";
  cfg.ip = "127.0.0.1";
  cfg.scheme = "http";
  cfg.port = server.port();
  cfg.step = 5;
  assert(lg.configure(cfg));
  std::map<std::string, std::string> creds;
  std::string error;
  assert(lg.pair("", creds, error));
  assert(creds["client_key"] == "client-key-123");
  cfg.options["client_key"] = creds["client_key"];
  (void)lg.configure(cfg);
  assert(lg.open() && lg.sync());
  assert(lg.state().volume == 30 && lg.state().mute == 0);
  lg.volume_up(1);
  assert(lg.state().volume == 35);
  lg.toggle_mute(2);
  assert(lg.state().mute == 1);
}

void test_websocket_fragmented() {
  MockTcpServer server([&](int fd) {
    ws_handshake(fd);
    ws_send_frame_server(fd, false, 0x1, "{\"ok\":");
    ws_send_frame_server(fd, false, 0x9, "pi"); /* interleaved ping */
    ws_send_frame_server(fd, true, 0x0, "true}");
    usleep(50 * 1000);
  });
  WebSocketClient ws;
  std::string error;
  assert(ws.connect("127.0.0.1", server.port(), false, "/", 1000, error));
  std::string text;
  assert(ws.recv_text(text, 1000, error));
  assert(text == "{\"ok\":true}");
}

void test_samsung() {
  struct State {
    std::mutex mu;
    std::vector<std::string> keys;
    std::string token = "samsung-token";
  } state;
  MockTcpServer server([&](int fd) {
    ws_handshake(fd);
    ws_send_server(fd,
                   "{\"event\":\"ms.channel.connect\",\"data\":{\"token\":\"" +
                       std::string("samsung-token") + "\"}}");
    for (;;) {
      std::string text;
      if (!ws_recv_client(fd, text)) return;
      json::Value root;
      if (!json::parse(text, root, nullptr) || !root.is_object()) continue;
      const json::Value *params = root.find("params");
      if (!params || !params->is_object()) continue;
      const json::Value *cmd = params->find("DataOfCmd");
      if (cmd && cmd->is_string()) {
        std::lock_guard<std::mutex> lock(state.mu);
        state.keys.push_back(cmd->string_value);
      }
    }
  });
  SamsungOutputBackend samsung;
  OutputConfig cfg;
  cfg.id = "samsung";
  cfg.ip = "127.0.0.1";
  cfg.scheme = "http";
  cfg.port = server.port();
  cfg.step = 2;
  assert(samsung.configure(cfg));
  std::map<std::string, std::string> creds;
  std::string error;
  assert(samsung.pair("", creds, error));
  assert(creds["token"] == "samsung-token");
  cfg.options["token"] = creds["token"];
  (void)samsung.configure(cfg);
  assert(samsung.open() && samsung.sync());
  samsung.volume_up(1);
  samsung.volume_down(2);
  samsung.toggle_mute(3);
  for (int i = 0; i < 50; ++i) {
    {
      std::lock_guard<std::mutex> lock(state.mu);
      if (state.keys.size() >= 5) break;
    }
    usleep(10 * 1000);
  }
  std::lock_guard<std::mutex> lock(state.mu);
  assert(std::count(state.keys.begin(), state.keys.end(), "KEY_VOLUMEUP") == 2);
  assert(std::count(state.keys.begin(), state.keys.end(), "KEY_VOLUMEDOWN") ==
         2);
  assert(std::count(state.keys.begin(), state.keys.end(), "KEY_MUTE") == 1);
}

} // namespace

int main() {
  test_denon();
  test_heos();
  test_onkyo();
  test_lg();
  test_websocket_fragmented();
  test_samsung();
  printf("extra TCP/WebSocket adapters tests passed\n");
  return 0;
}
