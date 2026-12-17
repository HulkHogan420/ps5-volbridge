// SPDX-License-Identifier: GPL-3.0-or-later
/* Socket-level tests for the additional HTTP/TCP/WebSocket/Cast adapters. */
#include "mock_http_server.hpp"

#include "json_value.hpp"
#include "outputs/bluos_output_backend.hpp"
#include "outputs/bravia_output_backend.hpp"
#include "outputs/cast_output_backend.hpp"
#include "outputs/cast_transport.hpp"
#include "outputs/homeassistant_output_backend.hpp"
#include "outputs/panasonic_output_backend.hpp"
#include "outputs/philips_output_backend.hpp"
#include "outputs/posix_http_transport.hpp"
#include "outputs/roku_output_backend.hpp"
#include "outputs/upnp_output_backend.hpp"
#include "outputs/vizio_output_backend.hpp"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>

using namespace ps5vol::host;
using testutil::MockHttpServer;
using testutil::MockRequest;
using testutil::MockResponse;

namespace {

class LocalHttpTransport final : public HttpTransport {
public:
  bool request(const HttpRequest &request, HttpResponse &response) override {
    HttpRequest local = request;
    if (local.url.rfind("https://127.0.0.1", 0) == 0)
      local.url.replace(0, 8, "http://");
    return inner_.request(local, response);
  }
  void reset() override { inner_.reset(); }

private:
  PosixHttpTransport inner_;
};

std::unique_ptr<HttpTransport> make_transport() {
  return std::make_unique<LocalHttpTransport>();
}

OutputConfig make_cfg(const std::string &id, int port,
                      std::map<std::string, std::string> options = {}) {
  OutputConfig cfg;
  cfg.id = id;
  cfg.ip = "127.0.0.1";
  cfg.scheme = "http";
  cfg.port = port;
  cfg.step = 2;
  cfg.options = std::move(options);
  return cfg;
}

void test_http_adapters() {
  struct State {
    std::mutex mu;
    int bluos_volume = 40;
    int bluos_mute = 0;
    int roku_volume = 30;
    bool roku_mute = false;
    int bravia_volume = 25;
    bool bravia_mute = false;
    std::string bravia_psk;
    int philips_volume = 12;
    bool philips_mute = false;
    int panasonic_volume = 20;
    bool panasonic_mute = false;
    int upnp_volume = 15;
    bool upnp_mute = false;
    double ha_level = 0.42;
    bool ha_muted = false;
    int vizio_volume = 35;
    bool vizio_mute = false;
    int pair_token = 1234;
    std::string auth_seen;
    std::string pair_pin;
  } state;

  MockHttpServer server([&](const MockRequest &req) -> MockResponse {
    std::lock_guard<std::mutex> lock(state.mu);
    if (req.path == "/Status" && req.method == "GET") {
      return {200, "<status volume=\"" + std::to_string(state.bluos_volume) +
                       "\" db=\"-20\" mute=\"" +
                       std::to_string(state.bluos_mute) + "\"/>"};
    }
    if (req.path.rfind("/Volume?level=", 0) == 0) {
      const size_t eq = req.path.find("level=") + 6;
      const size_t comma = req.path.find('&', eq);
      state.bluos_volume = std::atoi(req.path
                                         .substr(eq, comma == std::string::npos
                                                         ? std::string::npos
                                                         : comma - eq)
                                         .c_str());
      return {200,
              "<volume level=\"" + std::to_string(state.bluos_volume) + "\"/>"};
    }
    if (req.path.rfind("/Volume?mute=", 0) == 0) {
      state.bluos_mute = req.path.find("mute=1") != std::string::npos ? 1 : 0;
      return {200, "<volume/>"};
    }
    if (req.path == "/query/audio-device") {
      return {200,
              "<audio-device><global><muted>" +
                  std::string(state.roku_mute ? "true" : "false") +
                  "</muted><volume>" + std::to_string(state.roku_volume) +
                  "</volume></global></audio-device>",
              "text/xml"};
    }
    if (req.path == "/keypress/VolumeUp") {
      state.roku_volume = std::min(100, state.roku_volume + 1);
      return {200, "", "text/plain"};
    }
    if (req.path == "/keypress/VolumeDown") {
      state.roku_volume = std::max(0, state.roku_volume - 1);
      return {200, "", "text/plain"};
    }
    if (req.path == "/keypress/VolumeMute") {
      state.roku_mute = !state.roku_mute;
      return {200, "", "text/plain"};
    }
    if (req.path == "/sony/audio" && req.method == "POST") {
      const auto psk = req.headers.find("x-auth-psk");
      if (psk != req.headers.end()) state.bravia_psk = psk->second;
      if (req.body.find("getVolumeInformation") != std::string::npos) {
        return {200, "{\"result\":[[{\"target\":\"speaker\",\"volume\":" +
                         std::to_string(state.bravia_volume) +
                         ",\"mute\":" + (state.bravia_mute ? "true" : "false") +
                         ",\"minVolume\":0,\"maxVolume\":100}]],\"id\":1}"};
      }
      if (req.body.find("setAudioVolume") != std::string::npos) {
        const size_t p = req.body.find("\"volume\":\"");
        if (p != std::string::npos)
          state.bravia_volume = std::atoi(req.body.c_str() + p + 10);
        return {200, "{\"result\":[0],\"id\":2}"};
      }
      if (req.body.find("setAudioMute") != std::string::npos) {
        state.bravia_mute =
            req.body.find("\"status\":true") != std::string::npos;
        return {200, "{\"result\":[0],\"id\":3}"};
      }
    }
    if (req.path == "/6/system" && req.method == "GET") {
      return {200, "{\"api_version\":{\"Major\":6,\"Minor\":0}}"};
    }
    if (req.path == "/6/audio/volume" && req.method == "GET") {
      return {200, "{\"current\":" + std::to_string(state.philips_volume) +
                       ",\"min\":0,\"max\":60,\"muted\":" +
                       (state.philips_mute ? "true" : "false") + "}"};
    }
    if (req.path == "/6/audio/volume" && req.method == "POST") {
      const size_t p = req.body.find("\"volume\":");
      if (p != std::string::npos)
        state.philips_volume = std::atoi(req.body.c_str() + p + 9);
      return {200, "{}"};
    }
    if (req.path == "/6/audio/mute" && req.method == "POST") {
      state.philips_mute = req.body.find("\"muted\":true") != std::string::npos;
      return {200, "{}"};
    }
    if (req.path == "/dmr/control_0" && req.method == "POST") {
      if (req.body.find("GetVolume") != std::string::npos) {
        return {200,
                "<e><CurrentVolume>" + std::to_string(state.panasonic_volume) +
                    "</CurrentVolume></e>",
                "text/xml"};
      }
      if (req.body.find("SetVolume") != std::string::npos) {
        const size_t p = req.body.find("<DesiredVolume>");
        if (p != std::string::npos)
          state.panasonic_volume = std::atoi(req.body.c_str() + p + 15);
        return {200, "<e/>", "text/xml"};
      }
      if (req.body.find("GetMute") != std::string::npos) {
        return {200,
                "<e><CurrentMute>" +
                    std::string(state.panasonic_mute ? "1" : "0") +
                    "</CurrentMute></e>",
                "text/xml"};
      }
      if (req.body.find("SetMute") != std::string::npos) {
        state.panasonic_mute =
            req.body.find("<DesiredMute>1") != std::string::npos;
        return {200, "<e/>", "text/xml"};
      }
    }
    if (req.path == "/description.xml" && req.method == "GET") {
      return {200,
              "<root><device><serviceList><service>"
              "<serviceType>urn:schemas-upnp-org:service:RenderingControl:1"
              "</serviceType><controlURL>/upnp/control/rendering</controlURL>"
              "</service></serviceList></device></root>",
              "text/xml"};
    }
    if (req.path == "/upnp/control/rendering" && req.method == "POST") {
      if (req.body.find("GetVolume") != std::string::npos)
        return {200,
                "<e><CurrentVolume>" + std::to_string(state.upnp_volume) +
                    "</CurrentVolume></e>",
                "text/xml"};
      if (req.body.find("SetVolume") != std::string::npos) {
        const size_t p = req.body.find("<DesiredVolume>");
        if (p != std::string::npos)
          state.upnp_volume = std::atoi(req.body.c_str() + p + 15);
        return {200, "<e/>", "text/xml"};
      }
      if (req.body.find("GetMute") != std::string::npos)
        return {200,
                "<e><CurrentMute>" + std::string(state.upnp_mute ? "1" : "0") +
                    "</CurrentMute></e>",
                "text/xml"};
      if (req.body.find("SetMute") != std::string::npos) {
        state.upnp_mute = req.body.find("<DesiredMute>1") != std::string::npos;
        return {200, "<e/>", "text/xml"};
      }
    }
    if (req.path == "/api/states/media_player.living_room") {
      const auto auth = req.headers.find("authorization");
      if (auth == req.headers.end() || auth->second != "Bearer ha-token")
        return {401, "{\"message\":\"unauthorized\"}"};
      return {200, "{\"attributes\":{\"volume_level\":" +
                       std::to_string(state.ha_level) +
                       ",\"is_volume_muted\":" +
                       (state.ha_muted ? "true" : "false") + "}}"};
    }
    if (req.path == "/api/services/media_player/volume_set") {
      const size_t p = req.body.find("\"volume_level\":");
      if (p != std::string::npos)
        state.ha_level = std::atof(req.body.c_str() + p + 15);
      return {200, "[]"};
    }
    if (req.path == "/api/services/media_player/volume_mute") {
      state.ha_muted =
          req.body.find("\"is_volume_muted\":true") != std::string::npos;
      return {200, "[]"};
    }
    if (req.path == "/pairing/start" && req.method == "PUT") {
      return {200,
              "{\"ITEM\":{\"PAIRING_REQ_TOKEN\":555,\"CHALLENGE_TYPE\":1}}"};
    }
    if (req.path == "/pairing/pair" && req.method == "PUT") {
      ps5vol::json::Value root;
      state.pair_pin.clear();
      if (ps5vol::json::parse(req.body, root, nullptr) && root.is_object()) {
        const ps5vol::json::Value *pin = root.find("RESPONSE_VALUE");
        if (pin && pin->is_string()) state.pair_pin = pin->string_value;
      }
      if (state.pair_pin != "12\"4")
        return {200, "{\"STATUS\":{\"RESULT\":\"PAIRING_DENIED\"}}"};
      return {200, "{\"STATUS\":{\"RESULT\":\"SUCCESS\"},\"ITEM\":{"
                   "\"AUTH_TOKEN\":\"vizio-token\"}}"};
    }
    if (req.path.rfind("/menu_native/dynamic/tv_settings/audio/volume", 0) ==
        0) {
      const auto auth = req.headers.find("auth");
      if (auth == req.headers.end() || auth->second != "vizio-token")
        return {200, "{\"STATUS\":{\"RESULT\":\"requires_pairing\"}}"};
      return {200,
              "{\"STATUS\":{\"RESULT\":\"success\"},\"ITEMS\":[{\"VALUE\":" +
                  std::to_string(state.vizio_volume) + "}]}"};
    }
    if (req.path.find("/menu_native/dynamic/tv_settings/audio/mute") == 0) {
      return {200,
              "{\"STATUS\":{\"RESULT\":\"success\"},\"ITEMS\":[{\"VALUE\":" +
                  std::string(state.vizio_mute ? "true" : "false") + "}]}"};
    }
    if (req.path == "/key_command/" && req.method == "PUT") {
      if (req.body.find("\"CODE\":1") != std::string::npos)
        state.vizio_volume = std::min(100, state.vizio_volume + 1);
      if (req.body.find("\"CODE\":0") != std::string::npos)
        state.vizio_volume = std::max(0, state.vizio_volume - 1);
      if (req.body.find("\"CODE\":3") != std::string::npos)
        state.vizio_mute = true;
      if (req.body.find("\"CODE\":2") != std::string::npos)
        state.vizio_mute = false;
      return {200, "{\"STATUS\":{\"RESULT\":\"success\"}}"};
    }
    return {404, "{\"error\":\"not found\"}"};
  });

  // BluOS
  {
    BluosOutputBackend b(make_transport());
    assert(b.configure(make_cfg("bluos", server.port())));
    assert(b.open() && b.sync());
    assert(b.state().volume == 40 && b.state().mute == 0);
    b.volume_up(1);
    assert(b.state().volume == 42);
    b.toggle_mute(2);
    assert(b.state().mute == 1);
    b.volume_down(3);
    assert(b.state().mute == 0 && b.state().volume == 40);
  }
  // Roku TV (relative keys)
  {
    RokuOutputBackend r(make_transport());
    assert(r.configure(make_cfg("roku_tv", server.port())));
    assert(r.open() && r.sync());
    assert(r.state().volume == 30 && r.state().mute == 0);
    r.volume_up(1);
    assert(r.state().volume == 32);
    r.toggle_mute(2);
    assert(r.state().mute == 1);
    assert(r.sync() && r.state().mute == 1);
  }
  // Sony Bravia
  {
    BraviaOutputBackend b(make_transport());
    assert(
        b.configure(make_cfg("bravia", server.port(), {{"psk", "sony-key"}})));
    assert(b.open() && b.sync());
    assert(b.state().volume == 25 && b.state().mute == 0);
    b.volume_up(1);
    assert(b.state().volume == 27);
    b.toggle_mute(2);
    assert(b.state().mute == 1);
    std::lock_guard<std::mutex> lock(state.mu);
    assert(state.bravia_psk == "sony-key");
    assert(state.bravia_volume == 27);
  }
  // Philips JointSpace
  {
    PhilipsOutputBackend p(make_transport());
    assert(p.configure(make_cfg("philips_js", server.port())));
    assert(p.open() && p.sync());
    assert(p.state().volume == 20); /* 12 of 60 */
    p.volume_up(1);
    assert(p.state().volume == 22);
    p.toggle_mute(2);
    assert(p.state().mute == 1);
    {
      std::lock_guard<std::mutex> lock(state.mu);
      assert(state.philips_volume == 13);
    }
    /* Reconfiguring to a new port must re-probe JointSpace instead of
     * reusing the previous endpoint's readiness/prefix state. */
    MockHttpServer server2([](const MockRequest &req) -> MockResponse {
      if (req.path == "/6/system") return {200, "{}"};
      if (req.path == "/6/audio/volume" && req.method == "GET")
        return {200, "{\"current\":30,\"min\":0,\"max\":100,"
                     "\"muted\":false}"};
      return {404, "{\"error\":\"not found\"}"};
    });
    assert(p.configure(make_cfg("philips_js", server2.port())));
    assert(p.open() && p.sync());
    assert(p.state().volume == 30 && p.state().mute == 0);
  }
  // Panasonic VIERA
  {
    PanasonicOutputBackend p(make_transport());
    assert(p.configure(make_cfg("panasonic", server.port())));
    assert(p.open() && p.sync());
    assert(p.state().volume == 20 && p.state().mute == 0);
    p.volume_up(1);
    assert(p.state().volume == 22);
    p.toggle_mute(2);
    assert(p.state().mute == 1);
  }
  // Generic UPnP RenderingControl
  {
    UpnpRenderingOutputBackend u(make_transport());
    assert(u.configure(make_cfg("upnp", server.port())));
    assert(u.open() && u.sync());
    assert(u.state().volume == 15 && u.state().mute == 0);
    u.volume_up(1);
    assert(u.state().volume == 17);
    u.toggle_mute(2);
    assert(u.state().mute == 1);
    /* A new endpoint must re-discover RenderingControl instead of keeping
     * the old control_url_. */
    MockHttpServer server2([](const MockRequest &req) -> MockResponse {
      if (req.path == "/description.xml")
        return {200,
                "<root><device><serviceList><service>"
                "<serviceType>urn:schemas-upnp-org:service:RenderingControl:1"
                "</serviceType><controlURL>/upnp/control/rendering2"
                "</controlURL></service></serviceList></device></root>",
                "text/xml"};
      if (req.path == "/upnp/control/rendering2" && req.method == "POST") {
        if (req.body.find("GetVolume") != std::string::npos)
          return {200, "<e><CurrentVolume>78</CurrentVolume></e>", "text/xml"};
        if (req.body.find("GetMute") != std::string::npos)
          return {200, "<e><CurrentMute>0</CurrentMute></e>", "text/xml"};
      }
      return {404, "not found", "text/plain"};
    });
    assert(u.configure(make_cfg("upnp", server2.port())));
    assert(u.open() && u.sync());
    assert(u.state().volume == 78 && u.state().mute == 0);
  }
  // Omitting the port must stay unresolved in config so fallback endpoints
  // (1925/1926 and 1400/49152/80) remain reachable.
  {
    PhilipsOutputBackend p(make_transport());
    OutputConfig cfg;
    cfg.id = "philips_js";
    cfg.ip = "127.0.0.1";
    cfg.port = 0;
    assert(p.configure(cfg));
    assert(p.config().port == 0);
  }
  {
    UpnpRenderingOutputBackend u(make_transport());
    OutputConfig cfg;
    cfg.id = "upnp";
    cfg.ip = "127.0.0.1";
    cfg.port = 0;
    assert(u.configure(cfg));
    assert(u.config().port == 0);
  }
  // Vizio SmartCast + pairing
  {
    VizioOutputBackend v(make_transport());
    assert(v.configure(make_cfg("vizio", server.port())));
    std::map<std::string, std::string> creds;
    std::string error;
    assert(!v.pair("", creds, error));
    assert(error.find("pairing started") != std::string::npos);
    assert(!v.pair("0000", creds, error));
    assert(v.pair("12\"4", creds, error));
    assert(creds["auth_token"] == "vizio-token");
    OutputConfig cfg =
        make_cfg("vizio", server.port(), {{"auth_token", creds["auth_token"]}});
    assert(v.configure(cfg));
    assert(v.open() && v.sync());
    assert(v.state().volume == 35);
    v.volume_up(1);
    assert(v.state().volume == 37);
    v.toggle_mute(2);
    assert(v.state().mute == 1);
    /* Relative volume keys must unmute first on devices that stay muted. */
    v.volume_up(3);
    assert(v.state().mute == 0);
    assert(v.state().volume == 39);
    {
      std::lock_guard<std::mutex> lock(state.mu);
      assert(state.vizio_volume == 39);
    }
    {
      std::lock_guard<std::mutex> lock(state.mu);
      assert(!state.vizio_mute);
    }
  }
  // Home Assistant REST meta-output
  {
    HomeAssistantOutputBackend h(make_transport());
    assert(h.configure(make_cfg(
        "homeassistant", server.port(),
        {{"entity_id", "media_player.living_room"}, {"token", "ha-token"}})));
    assert(h.open() && h.sync());
    assert(h.state().volume == 42 && h.state().mute == 0);
    h.volume_up(1);
    assert(h.state().volume == 44);
    h.toggle_mute(2);
    assert(h.state().mute == 1);
    std::lock_guard<std::mutex> lock(state.mu);
    assert(state.ha_level > 0.43 && state.ha_level < 0.45);
    assert(state.ha_muted);
  }
}

class FakeCastTransport final : public CastTransport {
public:
  bool connect(const std::string &, int, int, std::string &) override {
    return true;
  }
  void close() override {}
  bool send(const CastMessage &message, int, std::string &error) override {
    sent.push_back(message);
    if (message.namespace_id != "urn:x-cast:com.google.cast.receiver")
      return true;
    if (message.payload.find("\"GET_STATUS\"") != std::string::npos) {
      int request_id = -1;
      const size_t p = message.payload.find("\"requestId\":");
      if (p != std::string::npos)
        request_id = std::atoi(message.payload.c_str() + p + 12);
      CastMessage stale;
      stale.source_id = "receiver-0";
      stale.destination_id = "sender-0";
      stale.namespace_id = "urn:x-cast:com.google.cast.receiver";
      stale.payload =
          "{\"type\":\"RECEIVER_STATUS\",\"requestId\":" +
          std::to_string(request_id + 100) +
          ",\"status\":{\"volume\":{\"level\":0.0,\"muted\":true}}}";
      replies.push_back(stale);
      CastMessage reply;
      reply.source_id = "receiver-0";
      reply.destination_id = "sender-0";
      reply.namespace_id = "urn:x-cast:com.google.cast.receiver";
      char buf[160];
      std::snprintf(buf, sizeof(buf),
                    "{\"type\":\"RECEIVER_STATUS\",\"requestId\":%d,"
                    "\"status\":{\"volume\":{\"level\":%.3f,\"muted\":%s}}}",
                    request_id, level, muted ? "true" : "false");
      reply.payload = buf;
      replies.push_back(reply);
    } else if (message.payload.find("\"SET_VOLUME\"") != std::string::npos) {
      const size_t p = message.payload.find("\"level\":");
      if (p != std::string::npos)
        level = std::atof(message.payload.c_str() + p + 8);
      if (message.payload.find("\"muted\":true") != std::string::npos)
        muted = true;
      else if (message.payload.find("\"muted\":false") != std::string::npos)
        muted = false;
    }
    (void)error;
    return true;
  }
  bool receive(CastMessage &message, int, std::string &error) override {
    if (replies.empty()) {
      error = "no reply";
      return false;
    }
    message = replies.front();
    replies.erase(replies.begin());
    return true;
  }

  double level = 0.42;
  bool muted = false;
  std::vector<CastMessage> sent;
  std::vector<CastMessage> replies;
};

void test_cast_encoding_and_adapter() {
  CastMessage msg;
  msg.source_id = "sender-0";
  msg.destination_id = "receiver-0";
  msg.namespace_id = "urn:x-cast:com.google.cast.receiver";
  msg.payload = "{\"type\":\"GET_STATUS\"}";
  const std::string frame = cast_encode_message(msg);
  CastMessage decoded;
  assert(cast_decode_message(frame, decoded));
  assert(decoded.source_id == msg.source_id);
  assert(decoded.destination_id == msg.destination_id);
  assert(decoded.namespace_id == msg.namespace_id);
  assert(decoded.payload == msg.payload);

  auto fake = std::make_unique<FakeCastTransport>();
  FakeCastTransport *raw = fake.get();
  CastOutputBackend cast(std::move(fake));
  OutputConfig cfg;
  cfg.id = "cast";
  cfg.ip = "127.0.0.1";
  cfg.step = 2;
  assert(cast.configure(cfg));
  assert(cast.open() && cast.sync());
  assert(cast.state().volume == 42 && cast.state().mute == 0);
  /* Re-applying an unchanged config with the default port must not reset
   * the connection/sync state. */
  assert(!cast.configure(cfg));
  assert(cast.state().synced && cast.state().volume == 42);
  cast.volume_up(1);
  assert(cast.state().volume == 44);
  assert(raw->level > 0.43 && raw->level < 0.45);
  cast.toggle_mute(2);
  assert(cast.state().mute == 1);
  assert(raw->muted);
  /* A second status request uses a new requestId; the stale unsolicited
   * reply injected by the fake must be ignored. */
  assert(cast.sync());
  assert(cast.state().volume == 44 && cast.state().mute == 1);
}

} // namespace

int main() {
  test_http_adapters();
  test_cast_encoding_and_adapter();
  printf("extra HTTP adapters tests passed\n");
  return 0;
}
