// SPDX-License-Identifier: GPL-3.0-or-later
#include "settings_util.hpp"
#include <cassert>
#include <cstdio>
#include <string>

using namespace ps5vol::web;

static bool same_origin(const std::string &headers) {
  return same_origin_post(headers.data(), headers.size());
}

int main() {
  std::string s = "  hello \t\r\n";
  trim_string(s);
  assert(s == "hello");

  assert(url_decode("a+b%20c%2Bd") == "a b c+d");
  assert(url_decode("%zz") == "%zz");

  std::string v;
  assert(form_get("wiim_ip=192.168.1.50&volume_step=2&new_pin=a%2Bb", "wiim_ip",
                  v) &&
         v == "192.168.1.50");
  assert(form_get("wiim_ip=192.168.1.50&volume_step=2&new_pin=a%2Bb", "new_pin",
                  v) &&
         v == "a+b");
  assert(!form_get("volume_step=2", "wiim_ip", v));

  assert(valid_unicast_ipv4("192.168.1.50"));
  assert(valid_unicast_ipv4("10.0.0.20"));
  assert(!valid_unicast_ipv4("0.0.0.0"));
  assert(!valid_unicast_ipv4("0.1.2.3"));
  assert(!valid_unicast_ipv4("127.0.0.1"));
  assert(!valid_unicast_ipv4("169.254.1.1"));
  assert(!valid_unicast_ipv4("224.0.0.1"));
  assert(!valid_unicast_ipv4("240.0.0.1"));
  assert(!valid_unicast_ipv4("255.255.255.255"));
  assert(!valid_unicast_ipv4("not-an-ip"));
  std::string nul_ip = "192.168.1.50";
  nul_ip.push_back('\0');
  nul_ip.push_back('x');
  assert(!valid_unicast_ipv4(nul_ip));
  assert(!valid_lan_ipv4("169.254.1.1"));
  assert(!valid_lan_ipv4("0.1.2.3"));
  assert(!valid_lan_ipv4("240.0.0.1"));
  assert(valid_lan_ipv4("192.168.1.50"));

  assert(valid_pin("1234"));
  assert(valid_pin("a-b_c!~"));
  assert(!valid_pin("123"));
  assert(!valid_pin("12 34"));
  assert(!valid_pin("12\t34"));
  assert(!valid_pin(std::string(65, 'x')));

  assert(normalize_axis(" right ") == "right_y");
  assert(normalize_axis("left") == "left_y");
  assert(normalize_axis("d-pad") == "dpad");
  assert(normalize_axis("bogus").empty());

  const std::string headers = "Host: 192.168.1.50:8085\r\n"
                              "Origin: http://192.168.1.50:8085\r\n"
                              "Content-Length: 12\r\n\r\n";
  assert(header_value(headers.data(), headers.size(), "host", v) &&
         v == "192.168.1.50:8085");
  assert(header_value(headers.data(), headers.size(), "CONTENT-LENGTH", v) &&
         v == "12");
  assert(!header_value(headers.data(), headers.size(), "Referer", v));
  assert(header_count(headers.data(), headers.size(), "Host") == 1);
  const std::string dup =
      "Host: 192.168.1.50:8085\r\nHost: evil.example\r\n\r\n";
  assert(header_count(dup.data(), dup.size(), "Host") == 2);
  assert(!same_origin_post(dup.data(), dup.size()));
  const std::string no_final_crlf = "Host: x";
  assert(header_value(no_final_crlf.data(), no_final_crlf.size(), "Host", v) &&
         v == "x");
  assert(header_count(no_final_crlf.data(), no_final_crlf.size(), "Host") == 1);
  const std::string empty_final = "Host:";
  assert(header_value(empty_final.data(), empty_final.size(), "Host", v) &&
         v.empty());

  size_t len = 0;
  assert(parse_content_length("0", &len) && len == 0);
  assert(parse_content_length("123", &len) && len == 123);
  assert(!parse_content_length("", &len));
  assert(!parse_content_length("12abc", &len));
  assert(!parse_content_length("-1", &len));
  assert(!parse_content_length("999999999999999999999999999", &len));

  assert(constant_time_equal("secret1", "secret1"));
  assert(!constant_time_equal("secret1", "secret2"));
  assert(!constant_time_equal("secret1", "secret10"));
  assert(!constant_time_equal("", "x"));
  assert(constant_time_equal("", ""));

  assert(host_allowed("192.168.1.50:8085"));
  assert(host_allowed("127.0.0.1:8085"));
  assert(host_allowed("localhost"));
  assert(host_allowed("LOCALHOST:8085"));
  assert(!host_allowed("evil.example"));
  assert(!host_allowed("evil.example:8085"));
  assert(!host_allowed("192.168.1.50:0"));
  assert(!host_allowed("192.168.1.50:99999"));
  assert(!host_allowed("192.168.1.50:abc"));
  assert(!host_allowed(""));
  assert(!host_allowed("[::1]:8085"));

  assert(same_origin("Host: 192.168.1.50:8085\r\n\r\n"));
  assert(same_origin("Host: 192.168.1.50:8085\r\n"
                     "Origin: http://192.168.1.50:8085\r\n\r\n"));
  assert(same_origin("Host: 192.168.1.50:8085\r\n"
                     "Referer: http://192.168.1.50:8085/index.html\r\n\r\n"));
  assert(!same_origin("Host: 192.168.1.50:8085\r\n"
                      "Origin: http://evil.example\r\n\r\n"));
  assert(!same_origin("Host: 192.168.1.50:8085\r\n"
                      "Referer: http://evil.example/x\r\n\r\n"));
  assert(!same_origin("Host: 192.168.1.50:8085\r\n"
                      "Origin: https://192.168.1.50:8085\r\n\r\n"));
  assert(!same_origin("Host: 192.168.1.50:8085\r\n"
                      "Origin: http://192.168.1.50:8085\r\n"
                      "Sec-Fetch-Site: cross-site\r\n\r\n"));
  assert(!same_origin("Host: evil.example:8085\r\n"
                      "Origin: http://evil.example:8085\r\n\r\n"));
  assert(!same_origin("Origin: http://192.168.1.50:8085\r\n\r\n"));
  assert(!same_origin("Host: 192.168.1.50:8085\r\n"
                      "Origin: http://192.168.1.50:8085\r\n"
                      "Origin: http://evil.example\r\n\r\n"));
  assert(!same_origin("Host: 192.168.1.50:8085\r\n"
                      "Sec-Fetch-Site: same-origin\r\n"
                      "Sec-Fetch-Site: cross-site\r\n\r\n"));

  printf("settings util tests passed\n");
  return 0;
}
