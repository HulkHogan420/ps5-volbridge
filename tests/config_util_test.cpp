// SPDX-License-Identifier: GPL-3.0-or-later
#include "config_util.hpp"
#include <cassert>
#include <cstdio>
#include <string>

using namespace ps5vol::web;

static int count(const std::string &s, const std::string &needle) {
  int n = 0;
  size_t pos = 0;
  while ((pos = s.find(needle, pos)) != std::string::npos) {
    ++n;
    pos += needle.size();
  }
  return n;
}

int main() {
  ConfigValues v;
  v.wiim_ip = "192.168.1.60";
  v.volume_step = 5;
  v.wiim_scheme = "http";
  v.control_modifier = "l1+r1";
  v.control_axis = "dpad";
  v.settings_pin.clear();

  const std::string existing = "# my comment\n"
                               "custom_future_key=keep-me\n"
                               "wiim_ip=192.168.1.50\n"
                               "step=2\n"
                               "volume_step=1\n"
                               "control_modifier=r3\n"
                               "control_axis=right_y\n"
                               "settings_pin=oldpin\n"
                               "unknown line without equals\n"
                               "settings_pin=dupe\n"
                               "# trailing comment";
  const std::string out = render_config(existing, v);
  assert(out.find("# my comment\n") == 0);
  assert(out.find("custom_future_key=keep-me\n") != std::string::npos);
  assert(out.find("unknown line without equals\n") != std::string::npos);
  assert(out.find("# trailing comment\n") != std::string::npos);
  assert(out.find("wiim_ip=192.168.1.60\n") != std::string::npos);
  assert(out.find("volume_step=5\n") != std::string::npos);
  assert(out.find("step=2") == std::string::npos);
  assert(count(out, "volume_step=") == 1);
  assert(out.find("wiim_scheme=http\n") != std::string::npos);
  assert(out.find("control_modifier=l1+r1\n") != std::string::npos);
  assert(out.find("control_axis=dpad\n") != std::string::npos);
  assert(out.find("settings_pin") == std::string::npos);

  v.settings_pin = "newpin";
  const std::string empty = render_config("", v);
  assert(empty.find("# PS5 Volume Bridge configuration\n") == 0);
  assert(empty.find("wiim_ip=192.168.1.60\n") != std::string::npos);
  assert(empty.find("wiim_scheme=http\n") != std::string::npos);
  assert(empty.find("settings_pin=newpin\n") != std::string::npos);

  const std::string updated = render_config("wiim_ip=10.0.0.2\n", v);
  assert(updated.find("wiim_ip=192.168.1.60\n") != std::string::npos);
  assert(updated.find("10.0.0.2") == std::string::npos);

  printf("config util tests passed\n");
  return 0;
}
