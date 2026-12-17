// SPDX-License-Identifier: GPL-3.0-or-later
/* Tests for scaled float status, ratio placeholders and relative profiles. */
#include "mock_http_server.hpp"

#include "json_value.hpp"
#include "outputs/http_profile_output.hpp"
#include "outputs/posix_http_transport.hpp"
#include "outputs/profile.hpp"

#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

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
    if (req.path == "/amp/ampx/state") {
      return {200, "{\"volume\":50,\"muted\":false}"};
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
  // A relative mute-toggle pressed before the first sync must still flip the
  // known mute state instead of leaving it at -1.
  OutputProfile rel_early;
  assert(parse_output_profile_json(relative_profile, rel_early, error));
  HttpProfileOutput rel_early_backend(rel_early,
                                      std::make_unique<PosixHttpTransport>());
  cfg.id = "custom:relative";
  cfg.step = 3;
  assert(rel_early_backend.configure(cfg));
  assert(rel_early_backend.open());
  assert(rel_early_backend.state().mute == -1);
  rel_early_backend.toggle_mute(1);
  assert(rel_early_backend.state().mute == 1);
  rel_early_backend.toggle_mute(2);
  assert(rel_early_backend.state().mute == 0);

  rel_backend.toggle_mute(2);
  assert(rel_backend.state().mute == 1);
  rel_backend.toggle_mute(3);
  assert(rel_backend.state().mute == 0);

  // Profiles without a status.mute parser keep their locally tracked mute
  // state across resyncs instead of resetting to unmuted.
  const std::string no_mute_profile =
      "{\"schema\":1,\"id\":\"nomute\",\"name\":\"No Mute\","
      "\"status\":{\"path\":\"/state\",\"volume\":{\"type\":\"json\","
      "\"path\":\"level\",\"scale\":100}},"
      "\"volume\":{\"min\":0,\"max\":100},"
      "\"commands\":{\"volume_up\":[{\"method\":\"POST\",\"path\":\"/mute\"}],"
      "\"volume_down\":[{\"method\":\"POST\",\"path\":\"/mute\"}],"
      "\"mute_on\":[{\"method\":\"POST\",\"path\":\"/mute\"}],"
      "\"mute_off\":[{\"method\":\"POST\",\"path\":\"/mute\"}]}}";
  OutputProfile nomute;
  assert(parse_output_profile_json(no_mute_profile, nomute, error));
  {
    std::lock_guard<std::mutex> lock(mu);
    level = 0.42;
  }
  HttpProfileOutput nomute_backend(nomute,
                                   std::make_unique<PosixHttpTransport>());
  cfg.id = "custom:nomute";
  cfg.step = 1;
  assert(nomute_backend.configure(cfg));
  assert(nomute_backend.open() && nomute_backend.sync());
  assert(nomute_backend.state().volume == 42);
  assert(nomute_backend.state().mute == -1);
  nomute_backend.toggle_mute(1);
  assert(nomute_backend.state().mute == 1);
  assert(nomute_backend.sync());
  assert(nomute_backend.state().mute == 1);
  nomute_backend.toggle_mute(2);
  assert(nomute_backend.state().mute == 0);

  // Base paths are joined with a boundary: "/amp/" + "/ampx/state" must not
  // become a double slash or skip the base because of a string prefix match.
  const std::string base_profile =
      "{\"schema\":1,\"id\":\"base\",\"name\":\"Base\","
      "\"base\":{\"scheme\":\"http\",\"path\":\"/amp/\"},"
      "\"volume\":{\"min\":0,\"max\":100},"
      "\"status\":{\"path\":\"/ampx/state\",\"volume\":{\"type\":\"json\","
      "\"path\":\"volume\"}},"
      "\"commands\":{\"volume_up\":[{\"method\":\"POST\","
      "\"path\":\"/ampx/state\"}],\"volume_down\":[{\"method\":\"POST\","
      "\"path\":\"/ampx/state\"}]}}";
  OutputProfile basep;
  assert(parse_output_profile_json(base_profile, basep, error));
  HttpProfileOutput base_backend(basep, std::make_unique<PosixHttpTransport>());
  cfg.id = "custom:base";
  cfg.step = 1;
  assert(base_backend.configure(cfg));
  assert(base_backend.open() && base_backend.sync());
  assert(base_backend.state().volume == 50);

  // {port} resolves to the scheme default (443 for https, 80 for http) when
  // neither the profile nor the runtime config sets an explicit port.
  class CaptureTransport final : public HttpTransport {
  public:
    bool request(const HttpRequest &request, HttpResponse &response) override {
      url = request.url;
      response.status = 200;
      response.body = "{\"volume\":50}";
      return true;
    }
    void reset() override {}
    std::string url;
  };
  const std::string port_profile =
      "{\"schema\":1,\"id\":\"port\",\"name\":\"Port\","
      "\"base\":{\"scheme\":\"https\"},"
      "\"status\":{\"path\":\"/info/{port}/state\","
      "\"volume\":{\"type\":\"json\",\"path\":\"volume\"}},"
      "\"commands\":{\"volume_up\":[{\"path\":\"/info/{port}/up\"}],"
      "\"volume_down\":[{\"path\":\"/info/{port}/down\"}]}}";
  OutputProfile portp;
  assert(parse_output_profile_json(port_profile, portp, error));
  auto capture = std::make_unique<CaptureTransport>();
  CaptureTransport *capture_raw = capture.get();
  HttpProfileOutput port_backend(portp, std::move(capture));
  OutputConfig port_cfg;
  port_cfg.id = "custom:port";
  port_cfg.ip = "127.0.0.1";
  port_cfg.scheme.clear();
  port_cfg.port = 0;
  port_cfg.step = 1;
  assert(port_backend.configure(port_cfg));
  assert(port_backend.open() && port_backend.sync());
  assert(capture_raw->url == "https://127.0.0.1:443/info/443/state");

  // The POSIX transport must honor timeouts longer than its internal 1s poll
  // slice rather than timing out after the first slice.
  MockHttpServer slow_server([](const MockRequest &) -> MockResponse {
    std::this_thread::sleep_for(std::chrono::milliseconds(1200));
    return {200, "slow-ok", "text/plain"};
  });
  PosixHttpTransport slow_transport;
  HttpRequest slow_request;
  slow_request.method = "GET";
  slow_request.url =
      "http://127.0.0.1:" + std::to_string(slow_server.port()) + "/slow";
  slow_request.timeout_ms = 2000;
  HttpResponse slow_response;
  assert(slow_transport.request(slow_request, slow_response));
  assert(slow_response.status == 200 && slow_response.body == "slow-ok");

  printf("profile upgrade HTTP tests passed\n");
  return 0;
}
