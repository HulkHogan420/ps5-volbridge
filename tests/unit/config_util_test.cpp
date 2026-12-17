// SPDX-License-Identifier: GPL-3.0-or-later
#include "config_util.hpp"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unistd.h>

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

  uint8_t salt[16] = {};
  for (size_t i = 0; i < sizeof(salt); ++i)
    salt[i] = static_cast<uint8_t>(i);
  v.settings_pin_hash = encode_pin_hash("newpin", salt, 64);
  const std::string empty = render_config("", v);
  assert(empty.find("# PS5 Volume Bridge configuration\n") == 0);
  assert(empty.find("wiim_ip=192.168.1.60\n") != std::string::npos);
  assert(empty.find("wiim_scheme=http\n") != std::string::npos);
  assert(empty.find("settings_pin_hash=" + v.settings_pin_hash + "\n") !=
         std::string::npos);
  assert(empty.find("settings_pin=") == std::string::npos);
  const ConfigValues empty_parsed = parse_config_text(empty);
  assert(empty_parsed.settings_pin_hash == v.settings_pin_hash);
  assert(empty_parsed.settings_pin.empty());
  assert(verify_config_pin(empty_parsed, "newpin"));
  assert(!verify_config_pin(empty_parsed, "wrong"));

  const std::string updated = render_config("wiim_ip=10.0.0.2\n", v);
  assert(updated.find("wiim_ip=192.168.1.60\n") != std::string::npos);
  assert(updated.find("10.0.0.2") == std::string::npos);

  // Parsing works even when managed keys come after >2 KiB of comments/unknown
  // keys (the old net_bridge/watcher buffers truncated here).
  std::string big = "# comment\n";
  while (big.size() < 3000)
    big += "unknown_setting=some fairly long value for padding\n";
  big += "wiim_ip=192.168.1.70\n"
         "wiim_scheme=http\n"
         "step=7\n"
         "control_modifier=l1_r1\n"
         "control_axis=left\n"
         "settings_pin=abcd\n"
         "settings_pin=zzzz\n";
  const ConfigValues parsed = parse_config_text(big);
  assert(parsed.wiim_ip == "192.168.1.70");
  assert(parsed.wiim_scheme == "http");
  assert(parsed.volume_step == 7);
  assert(parsed.control_modifier == "l1+r1");
  assert(parsed.control_axis == "left_y");
  assert(parsed.settings_pin == "abcd");

  const ConfigValues parsed2 = parse_config_text(
      "wiim_ip=192.168.1.80\nvolume_step=99\nwiim_scheme=ftp\n"
      "control_modifier=bogus\ncontrol_axis=bogus\nsettings_pin=x\n");
  assert(parsed2.wiim_ip == "192.168.1.80");
  assert(parsed2.wiim_scheme == "https");
  assert(parsed2.volume_step == 1);
  assert(parsed2.control_modifier == "r3");
  assert(parsed2.control_axis == "right_y");
  assert(parsed2.settings_pin.empty());

  // Scanner whitespace/CRLF/duplicate/prefix edge cases.
  const ConfigValues parsed3 = parse_config_text("  # indented comment\r\n"
                                                 " step = 3 \r\n"
                                                 "volume_step=4\n"
                                                 "wiim_ip_extra=192.168.1.99\n"
                                                 "wiim_ip = 192.168.1.88 \r\n"
                                                 "wiim_ip=192.168.1.89\n"
                                                 "control_modifier = l1 + r1\n"
                                                 "control_axis\t=\td-pad\n"
                                                 "settings_pin= abcd \n"
                                                 "no_equals_here\n");
  assert(parsed3.volume_step == 4);
  assert(parsed3.wiim_ip == "192.168.1.89");
  assert(parsed3.control_modifier == "l1+r1");
  assert(parsed3.control_axis == "dpad");
  assert(parsed3.settings_pin == "abcd");

  // read_config_file statuses.
  char path[] = "/tmp/ps5vol-config-util-XXXXXX";
  const int fd = mkstemp(path);
  assert(fd >= 0);
  close(fd);
  const std::string p = path;
  std::string read_out = "junk";
  assert(read_config_file(p, read_out) == ConfigReadStatus::Ok);
  assert(read_out.empty());
  {
    FILE *f = fopen(p.c_str(), "wb");
    assert(f);
    fputs("wiim_ip=192.168.1.90\n", f);
    fclose(f);
  }
  assert(read_config_file(p, read_out) == ConfigReadStatus::Ok);
  assert(read_out.find("wiim_ip=192.168.1.90") != std::string::npos);
  {
    FILE *f = fopen(p.c_str(), "wb");
    assert(f);
    const std::string huge(kConfigMaxBytes + 1, 'x');
    assert(fwrite(huge.data(), 1, huge.size(), f) == huge.size());
    fclose(f);
  }
  assert(read_config_file(p, read_out) == ConfigReadStatus::TooLarge);
  assert(read_config_file(p + ".missing", read_out) ==
         ConfigReadStatus::Missing);
  unlink(p.c_str());

  // Optional output backend selection is preserved with comments/unknown keys.
  assert(valid_output_id("wiim"));
  assert(valid_output_id("custom:living-room.v2"));
  assert(!valid_output_id(""));
  assert(!valid_output_id("bad/output"));
  assert(!valid_output_id("bad id"));
  ConfigValues with_output;
  with_output.output = "custom:living-room";
  with_output.wiim_ip = "192.168.1.60";
  const std::string output_cfg =
      render_config("# keep\noutput=wiim\nunknown=x\n", with_output);
  assert(output_cfg.find("# keep\n") == 0);
  assert(output_cfg.find("output=custom:living-room\n") != std::string::npos);
  assert(count(output_cfg, "output=") == 1);
  assert(output_cfg.find("unknown=x\n") != std::string::npos);
  assert(parse_config_text(output_cfg).output == "custom:living-room");
  const ConfigValues invalid_output = parse_config_text("output=bad/id\n");
  assert(invalid_output.output.empty());
  assert(render_config("output=wiim\n", ConfigValues{}).find("output=") ==
         std::string::npos);

  printf("config util tests passed\n");
  return 0;
}
