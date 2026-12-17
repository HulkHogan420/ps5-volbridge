// SPDX-License-Identifier: GPL-3.0-or-later
#include "json_value.hpp"
#include "outputs/profile.hpp"
#include "outputs/profile_store.hpp"

#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

using namespace ps5vol::host;
namespace json = ps5vol::json;

namespace {

bool parse_profile(const char *json, OutputProfile &profile,
                   std::string &error) {
  return parse_output_profile_json(json, profile, error);
}

void expect_invalid(const char *json, const char *label) {
  OutputProfile profile;
  std::string error;
  if (parse_profile(json, profile, error)) {
    std::fprintf(stderr, "expected invalid profile: %s\n", label);
    assert(false);
  }
  assert(!error.empty());
}

} // namespace

int main() {
  std::string error;
  json::Value value;
  assert(json::parse("{\"a\":[1,true,\"x\\u263a\"],\"b\":{\"c\":-2},"
                     "\"m\":\"false\"}",
                     value, &error));
  int n = 0;
  const json::Value *v = json::get_path(value, "a.0");
  assert(v && json::to_int(*v, n) && n == 1);
  v = json::get_path(value, "a.1");
  assert(v && v->is_bool() && v->bool_value);
  v = json::get_path(value, "a.2");
  assert(v && v->string_value == "x\xe2\x98\xba");
  v = json::get_path(value, "b.c");
  assert(v && json::to_int(*v, n) && n == -2);
  assert(!json::get_path(value, "a.9"));
  v = json::get_path(value, "m");
  assert(v && json::to_mute(*v, n) && n == 0);
  assert(!json::parse("{\"a\":1} trailing", value, &error));
  assert(!json::parse("[1,]", value, &error));
  assert(!json::parse("\"unterminated", value, &error));
  assert(json::parse("\"x\\n\\t\\\"\\\\\"", value, &error));
  assert(value.string_value == "x\n\t\"\\");

  std::vector<ProfileLoadError> load_errors;
  const std::vector<OutputProfile> examples =
      load_output_profiles("profiles/examples", load_errors);
  assert(load_errors.empty());
  assert(examples.size() == 7);
  bool saw_generic = false, saw_regex = false, saw_scaled = false;
  bool saw_kodi = false, saw_vlc = false, saw_ha = false, saw_roku = false;
  for (const OutputProfile &profile : examples) {
    if (profile.id == "generic-http-amp") {
      saw_generic = true;
      assert(profile.name == "Generic HTTP Amp");
      assert(profile.default_scheme == "http");
      assert(profile.volume_parser.kind == ProfileValueParser::Kind::Json);
      assert(profile.volume_parser.expr == "volume");
      assert(profile.volume_up.size() == 1);
      assert(profile.volume_up[0].method == "POST");
      assert(profile.has_mute_commands());
    } else if (profile.id == "regex-status-amp") {
      saw_regex = true;
      assert(profile.volume_parser.kind == ProfileValueParser::Kind::Regex);
      assert(profile.default_port == 8080);
    } else if (profile.id == "multi-step-scaled-amp") {
      saw_scaled = true;
      assert(profile.volume_max == 200);
      assert(profile.volume_up.size() == 2);
      assert(profile.volume_up[1].body == "{target}");
      assert(profile.status.headers.size() == 1);
    } else if (profile.id == "kodi-jsonrpc") {
      saw_kodi = true;
      assert(profile.status.method == "POST");
      assert(profile.volume_parser.expr == "result.volume");
    } else if (profile.id == "vlc-http") {
      saw_vlc = true;
      assert(profile.volume_max == 256);
      assert(!profile.has_mute_commands());
    } else if (profile.id == "home-assistant-media-player") {
      saw_ha = true;
      assert(profile.volume_parser.scale == 100.0);
      assert(profile.volume_up[0].body.find("{target_ratio}") !=
             std::string::npos);
    } else if (profile.id == "roku-tv-ecp") {
      saw_roku = true;
      assert(profile.relative_volume);
      assert(profile.mute_toggle.size() == 1);
    }
  }
  assert(saw_generic && saw_regex && saw_scaled);
  assert(saw_kodi && saw_vlc && saw_ha && saw_roku);

  OutputProfile relative;
  assert(
      parse_profile("{\"schema\":1,\"id\":\"rel\",\"name\":\"Rel\","
                    "\"volume\":{\"mode\":\"relative\"},"
                    "\"status\":{\"path\":\"/s\",\"volume\":{\"type\":\"json\","
                    "\"path\":\"v\",\"scale\":100}},"
                    "\"commands\":{\"volume_up\":[{\"path\":\"/"
                    "u\",\"body\":\"{target_ratio}\"}],"
                    "\"volume_down\":[{\"path\":\"/d\"}]}}",
                    relative, error));
  assert(relative.relative_volume);
  assert(relative.volume_parser.scale == 100.0);
  expect_invalid("{\"schema\":1,\"id\":\"x\",\"name\":\"X\","
                 "\"volume\":{\"mode\":\"weird\"},"
                 "\"status\":{\"path\":\"/s\",\"volume\":{\"type\":\"json\","
                 "\"path\":\"v\"}},\"commands\":{\"volume_up\":[{\"path\":"
                 "\"/u\"}],\"volume_down\":[{\"path\":\"/d\"}]}}",
                 "bad volume mode");
  expect_invalid("{\"schema\":1,\"id\":\"x\",\"name\":\"X\","
                 "\"status\":{\"path\":\"/s\",\"volume\":{\"type\":\"json\","
                 "\"path\":\"v\",\"scale\":0}},"
                 "\"commands\":{\"volume_up\":[{\"path\":\"/u\"}],"
                 "\"volume_down\":[{\"path\":\"/d\"}]}}",
                 "bad scale");

  expect_invalid("{\"schema\":2,\"id\":\"x\",\"name\":\"X\","
                 "\"status\":{\"path\":\"/s\",\"volume\":{\"type\":\"json\","
                 "\"path\":\"v\"}},\"commands\":{\"volume_up\":[{\"path\":"
                 "\"/u\"}],\"volume_down\":[{\"path\":\"/d\"}]}}",
                 "schema");
  expect_invalid("{\"schema\":1,\"id\":\"bad/id\",\"name\":\"X\","
                 "\"status\":{\"path\":\"/s\",\"volume\":{\"type\":\"json\","
                 "\"path\":\"v\"}},\"commands\":{\"volume_up\":[{\"path\":"
                 "\"/u\"}],\"volume_down\":[{\"path\":\"/d\"}]}}",
                 "id");
  expect_invalid("{\"schema\":1,\"id\":\"x\",\"name\":\"X\",\"unknown\":1,"
                 "\"status\":{\"path\":\"/s\",\"volume\":{\"type\":\"json\","
                 "\"path\":\"v\"}},\"commands\":{\"volume_up\":[{\"path\":"
                 "\"/u\"}],\"volume_down\":[{\"path\":\"/d\"}]}}",
                 "unknown key");
  expect_invalid("{\"schema\":1,\"id\":\"x\",\"name\":\"X\","
                 "\"status\":{\"path\":\"s\",\"volume\":{\"type\":\"json\","
                 "\"path\":\"v\"}},\"commands\":{\"volume_up\":[{\"path\":"
                 "\"/u\"}],\"volume_down\":[{\"path\":\"/d\"}]}}",
                 "path without slash");
  expect_invalid("{\"schema\":1,\"id\":\"x\",\"name\":\"X\","
                 "\"status\":{\"path\":\"/s\",\"headers\":{\"Host\":\"x\"},"
                 "\"volume\":{\"type\":\"json\",\"path\":\"v\"}},"
                 "\"commands\":{\"volume_up\":[{\"path\":\"/u\"}],"
                 "\"volume_down\":[{\"path\":\"/d\"}]}}",
                 "reserved header");
  expect_invalid("{\"schema\":1,\"id\":\"x\",\"name\":\"X\","
                 "\"status\":{\"path\":\"/s\",\"headers\":{\"X-Test\":"
                 "\"bad\\u0000value\"},"
                 "\"volume\":{\"type\":\"json\",\"path\":\"v\"}},"
                 "\"commands\":{\"volume_up\":[{\"path\":\"/u\"}],"
                 "\"volume_down\":[{\"path\":\"/d\"}]}}",
                 "control character header");
  expect_invalid("{\"schema\":1,\"id\":\"x\",\"name\":\"X\","
                 "\"status\":{\"path\":\"/s\",\"volume\":{\"type\":\"json\","
                 "\"path\":\"v\"}},\"commands\":{\"volume_up\":[{\"path\":"
                 "\"/u\",\"body\":\"{unknown}\"}],\"volume_down\":[{\"path\":"
                 "\"/d\"}]}}",
                 "unknown placeholder");
  expect_invalid("{\"schema\":1,\"id\":\"x\",\"name\":\"X\","
                 "\"status\":{\"path\":\"/s\",\"volume\":{\"type\":\"regex\","
                 "\"pattern\":\"(\"}},\"commands\":{\"volume_up\":[{\"path\":"
                 "\"/u\"}],\"volume_down\":[{\"path\":\"/d\"}]}}",
                 "bad regex");
  expect_invalid("{\"schema\":1,\"id\":\"x\",\"name\":\"X\","
                 "\"status\":{\"path\":\"/s\",\"volume\":{\"type\":\"json\","
                 "\"path\":\"v\"}},\"commands\":{\"volume_up\":[{\"path\":"
                 "\"/u\"}],\"volume_down\":[{\"path\":\"/d\"}],"
                 "\"mute_on\":[{\"path\":\"/m\"}]}}",
                 "mute pair");
  expect_invalid("{\"schema\":1,\"id\":\"x\",\"name\":\"X\","
                 "\"status\":{\"path\":\"/s\",\"volume\":{\"type\":\"json\","
                 "\"path\":\"v\"}},\"commands\":{\"volume_up\":[{\"path\":"
                 "\"/1\"},{\"path\":\"/2\"},{\"path\":\"/3\"},{\"path\":"
                 "\"/4\"},{\"path\":\"/5\"}],\"volume_down\":[{\"path\":"
                 "\"/d\"}]}}",
                 "too many steps");

  OutputProfile discovered;
  assert(parse_profile(
      "{\"schema\":1,\"id\":\"disc\",\"name\":\"Disc\","
      "\"discovery\":{\"manufacturer\":[\"Yamaha\"],"
      "\"model\":[\"MusicCast\"],\"name\":[\"Living Room\"]},"
      "\"status\":{\"path\":\"/s\",\"volume\":{\"type\":\"json\","
      "\"path\":\"v\"}},\"commands\":{\"volume_up\":[{\"path\":\"/u\"}],"
      "\"volume_down\":[{\"path\":\"/d\"}]}}",
      discovered, error));
  assert(discovered.discovery.manufacturer.size() == 1);
  assert(discovered.discovery.manufacturer[0] == "Yamaha");
  assert(discovered.discovery.model[0] == "MusicCast");
  assert(discovered.discovery.name[0] == "Living Room");
  expect_invalid("{\"schema\":1,\"id\":\"x\",\"name\":\"X\","
                 "\"discovery\":{},"
                 "\"status\":{\"path\":\"/s\",\"volume\":{\"type\":\"json\","
                 "\"path\":\"v\"}},\"commands\":{\"volume_up\":[{\"path\":"
                 "\"/u\"}],\"volume_down\":[{\"path\":\"/d\"}]}}",
                 "empty discovery");
  expect_invalid("{\"schema\":1,\"id\":\"x\",\"name\":\"X\","
                 "\"discovery\":{\"manufacturer\":[1]},"
                 "\"status\":{\"path\":\"/s\",\"volume\":{\"type\":\"json\","
                 "\"path\":\"v\"}},\"commands\":{\"volume_up\":[{\"path\":"
                 "\"/u\"}],\"volume_down\":[{\"path\":\"/d\"}]}}",
                 "bad discovery string");

  std::printf("profile parser tests passed\n");
  return 0;
}
