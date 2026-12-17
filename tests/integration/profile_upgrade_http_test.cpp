// SPDX-License-Identifier: GPL-3.0-or-later
/* Tests for scaled float status, ratio placeholders and relative profiles. */
#include "mock_http_server.hpp"

#include "json_value.hpp"
#include "outputs/http_profile_output.hpp"
#include "outputs/posix_http_transport.hpp"
#include "outputs/profile.hpp"

#include <cassert>
#include <cstdio>
#include <memory>
#include <mutex>
#include <string>

using namespace ps5vol::host;
using testutil::MockHttpServer;
using testutil::MockRequest;
using testutil::MockResponse;

int main() {
  std::mutex mu;
  double level = 0.42;
  int relative_volume = 10;
  int step_count = 0;
  std::string last_ratio_body;
  MockHttpServer server([&](const MockRequest &req) -> MockResponse {
    std::lock_guard<std::mutex> lock(mu);
    if (req.path == "/state") {
      return {200, "{\"level\":" + std::to_string(level) + ",\"muted\":false}"};
    }
    if (req.path == "/set") {
      last_ratio_body = req.body;
      const size_t p = req.body.find("\"level\":");
      if (p != std::string::npos) level = std::atof(req.body.c_str() + p + 8);
      return {200, "{}"};
    }
    if (req.path == "/ratio") {
      last_ratio_body = req.body;
      return {200, "{}"};
    }
    if (req.path == "/rel-state") {
      return {200, "{\"volume\":" + std::to_string(relative_volume) +
                       ",\"muted\":false}"};
    }
    if (req.path == "/step") {
      ++step_count;
      if (req.body.find("up") != std::string::npos)
        ++relative_volume;
      else
        --relative_volume;
      return {200, "{}"};
    }
    if (req.path == "/mute") {
      return {200, "{}"};
    }
    return {404, "{}"};
  });

  const std::string scaled_profile =
      "{\"schema\":1,\"id\":\"scaled\",\"name\":\"Scaled\","
      "\"status\":{\"path\":\"/state\",\"volume\":{\"type\":\"json\","
      "\"path\":\"level\",\"scale\":100},\"mute\":{\"type\":\"json\","
      "\"path\":\"muted\"}},"
      "\"volume\":{\"min\":0,\"max\":100},"
      "\"commands\":{\"volume_up\":[{\"method\":\"POST\",\"path\":\"/set\","
      "\"body\":\"{\\\"level\\\":{target_ratio}}\"}],"
      "\"volume_down\":[{\"method\":\"POST\",\"path\":\"/set\","
      "\"body\":\"{\\\"level\\\":{target_ratio}}\"}]}}";
  OutputProfile profile;
  std::string error;
  assert(parse_output_profile_json(scaled_profile, profile, error));
  HttpProfileOutput backend(profile, std::make_unique<PosixHttpTransport>());
  OutputConfig cfg;
  cfg.id = "custom:scaled";
  cfg.ip = "127.0.0.1";
  cfg.scheme = "http";
  cfg.port = server.port();
  cfg.step = 5;
  assert(backend.configure(cfg));
  assert(backend.open() && backend.sync());
  assert(backend.state().volume == 42);
  backend.volume_up(1);
  assert(backend.state().volume == 47);
  {
    std::lock_guard<std::mutex> lock(mu);
    assert(level > 0.465 && level < 0.475);
    assert(last_ratio_body.find("0.470") != std::string::npos);
  }

  const std::string relative_profile =
      "{\"schema\":1,\"id\":\"relative\",\"name\":\"Relative\","
      "\"volume\":{\"mode\":\"relative\"},"
      "\"status\":{\"path\":\"/rel-state\",\"volume\":{\"type\":\"json\","
      "\"path\":\"volume\"},\"mute\":{\"type\":\"json\",\"path\":\"muted\"}},"
      "\"commands\":{\"volume_up\":[{\"method\":\"POST\",\"path\":\"/step\","
      "\"body\":\"up\"}],\"volume_down\":[{\"method\":\"POST\","
      "\"path\":\"/step\",\"body\":\"down\"}],"
      "\"mute_toggle\":[{\"method\":\"POST\",\"path\":\"/mute\"}]}}";
  OutputProfile rel;
  assert(parse_output_profile_json(relative_profile, rel, error));
  HttpProfileOutput rel_backend(rel, std::make_unique<PosixHttpTransport>());
  cfg.id = "custom:relative";
  cfg.step = 3;
  assert(rel_backend.configure(cfg));
  assert(rel_backend.open() && rel_backend.sync());
  assert(rel_backend.state().volume == 10);
  rel_backend.volume_up(1);
  assert(rel_backend.state().volume == 13);
  {
    std::lock_guard<std::mutex> lock(mu);
    assert(step_count == 3 && relative_volume == 13);
  }
  rel_backend.toggle_mute(2);
  assert(rel_backend.state().mute == 1);
  rel_backend.toggle_mute(3);
  assert(rel_backend.state().mute == 0);

  printf("profile upgrade HTTP tests passed\n");
  return 0;
}
