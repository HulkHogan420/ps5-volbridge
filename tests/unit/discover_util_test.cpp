// SPDX-License-Identifier: GPL-3.0-or-later
#include "discovery_util.hpp"
#include <cassert>
#include <cstdio>
#include <string>

using namespace ps5vol::discover;

int main() {
  std::string ip, path;
  int port = 0;
  assert(parse_http_url("http://192.168.1.50:49152/desc.xml", ip, port, path));
  assert(ip == "192.168.1.50" && port == 49152 && path == "/desc.xml");
  assert(parse_http_url("HTTP://10.0.0.2/", ip, port, path));
  assert(ip == "10.0.0.2" && port == 80 && path == "/");
  assert(parse_http_url("http://10.0.0.2", ip, port, path));
  assert(ip == "10.0.0.2" && port == 80 && path == "/");
  assert(!parse_http_url("http://127.0.0.1/x", ip, port, path));
  assert(!parse_http_url("http://169.254.1.2/x", ip, port, path));
  assert(!parse_http_url("http://0.1.2.3/x", ip, port, path));
  assert(!parse_http_url("http://240.0.0.1/x", ip, port, path));
  assert(!parse_http_url("https://192.168.1.50/x", ip, port, path));
  assert(!parse_http_url("http://192.168.1.50:0/x", ip, port, path));
  assert(!parse_http_url("http://192.168.1.50:99999/x", ip, port, path));
  assert(!parse_http_url("http://192.168.1.50:abc/x", ip, port, path));
  assert(!parse_http_url("http://evil.example/x", ip, port, path));

  std::string loc;
  assert(extract_header(
      "HTTP/1.1 200 OK\r\nLOCATION: http://10.0.0.2:1234/d\r\n\r\n", "location",
      loc));
  assert(loc == "http://10.0.0.2:1234/d");
  assert(!extract_header("HTTP/1.1 200 OK\r\n\r\n", "location", loc));

  std::string body;
  assert(decode_chunked_body("4\r\nWiki\r\n5\r\npedia\r\n0\r\n\r\n", body));
  assert(body == "Wikipedia");
  assert(decode_chunked_body("4;ext=1\r\nWiki\r\n0\r\n\r\n", body));
  assert(body == "Wiki");
  assert(decode_chunked_body("0\r\n\r\n", body) && body.empty());
  assert(decode_chunked_body("0\r\nX-Trailer: yes\r\n\r\n", body) &&
         body.empty());
  assert(!decode_chunked_body("4\r\nWik", body));
  assert(!decode_chunked_body("zz\r\n", body));
  assert(!decode_chunked_body("1\r\nA0\r\n\r\n", body));
  assert(!decode_chunked_body("0\r\n", body));
  assert(!decode_chunked_body("0\r\nTrailerNoColon\r\n\r\n", body));
  assert(parse_chunked_body("4\r\nWik") == ChunkedStatus::Incomplete);
  assert(parse_chunked_body("0\r\n") == ChunkedStatus::Incomplete);
  assert(parse_chunked_body("1\r\nA0\r\n\r\n") == ChunkedStatus::Invalid);

  // HTTP response framing, including empty/trailer chunked bodies and a fake
  // zero-chunk terminator inside chunk data.
  const std::string hdr_chunked =
      "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n";
  assert(evaluate_http_response(hdr_chunked + "0\r\n\r\n", &body) ==
             HttpParseStatus::Ok &&
         body.empty());
  assert(evaluate_http_response(hdr_chunked + "0\r\nX-Trailer: yes\r\n\r\n",
                                &body) == HttpParseStatus::Ok &&
         body.empty());
  assert(evaluate_http_response(hdr_chunked + "4\r\nWiki\r\n0\r\n", &body) ==
         HttpParseStatus::NeedMore);
  assert(evaluate_http_response(hdr_chunked + "0\r\nTrailerNoColon\r\n\r\n",
                                &body) == HttpParseStatus::Invalid);
  const std::string tricky = "aa\r\n0\r\n\r\nbb";
  const std::string tricky_head = hdr_chunked + "b\r\n" + tricky;
  assert(evaluate_http_response(tricky_head, &body) ==
         HttpParseStatus::NeedMore);
  assert(evaluate_http_response(tricky_head + "\r\n0\r\n\r\n", &body) ==
             HttpParseStatus::Ok &&
         body == tricky);
  const std::string hdr_len = "HTTP/1.0 200 OK\r\nContent-Length: 5\r\n\r\n";
  assert(evaluate_http_response(hdr_len + "abc", &body) ==
         HttpParseStatus::NeedMore);
  assert(evaluate_http_response(hdr_len + "abcdef", &body) ==
             HttpParseStatus::Ok &&
         body == "abcde");
  assert(evaluate_http_response("HTTP/1.0 200 OK\r\n\r\nhello", &body) ==
             HttpParseStatus::Ok &&
         body == "hello");
  assert(evaluate_http_response("HTTP/1.0 200 OK\r\n", &body) ==
         HttpParseStatus::NeedMore);
  assert(evaluate_http_response(
             "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n", &body) ==
         HttpParseStatus::Invalid);
  assert(evaluate_http_response(
             "HTTP/1.1 200 OK\r\nTransfer-Encoding: notchunked\r\n\r\n",
             &body) == HttpParseStatus::Invalid);
  assert(
      evaluate_http_response("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n"
                             "Transfer-Encoding: chunked\r\n\r\n0\r\n\r\n",
                             &body) == HttpParseStatus::Invalid);

  assert(http_status_is_200("HTTP/1.1 200 OK\r\n"));
  assert(http_status_is_200("HTTP/1.0 200"));
  assert(http_status_is_200("http/1.1 200"));
  assert(!http_status_is_200("HTTP/1.1 2000 OK"));
  assert(!http_status_is_200("HTTP/1.1 404 Not Found"));
  assert(!http_status_is_200("ICY 200 OK"));
  assert(!http_status_is_200(""));

  assert(
      xml_decode("a &lt; b &amp;&amp; c &gt; d &quot;x&quot; &apos;y&apos;") ==
      "a < b && c > d \"x\" 'y'");
  assert(xml_decode("&#39;&#x27;&#38;&#x1F600;") == "''&\xf0\x9f\x98\x80");
  assert(xml_decode("&unknown; &#0; &#x110000; &#xD800;") ==
         "&unknown; &#0; &#x110000; &#xD800;");
  assert(xml_decode("plain") == "plain");
  assert(xml_decode("&&&&&&&&") == "&&&&&&&&");

  assert(xml_attribute("<status note=\"a>b\" volume=\"50\" mute=\"1\"/>",
                       "status", "volume") == "50");
  assert(xml_attribute("<status note=\" volume='99'\" volume='50'/>", "status",
                       "volume") == "50");
  assert(xml_attribute("<status volume=\"50\"/>", "status", "mute").empty());
  assert(xml_tag("<friendlyName xml:lang=\"a>b\">Room</friendlyName>",
                 "friendlyName") == "Room");
  assert(xml_tag("<x>a<x>b</x>c</x>", "x") == "a<x>b</x>c");

  const std::string xml =
      "<root><friendlyName xmlns=\"x\">Living &amp; Room</friendlyName>"
      "<modelName>WiiM Amp</modelName>"
      "<empty/><friendlyNameExtra>no</friendlyNameExtra></root>";
  assert(xml_tag(xml, "friendlyName") == "Living & Room");
  assert(xml_tag(xml, "modelName") == "WiiM Amp");
  assert(xml_tag(xml, "empty").empty());
  assert(xml_tag(xml, "missing").empty());
  assert(xml_tag("<a><b>1</b></a>", "b") == "1");
  assert(xml_tag("<friendlyName>bad", "friendlyName").empty());

  // Output/profile discovery match rules: case-insensitive substrings, OR
  // within a category, AND across categories, empty rule never matches.
  DiscoveryRule empty_rule;
  assert(!discovery_rule_has_patterns(empty_rule));
  assert(!discovery_rule_matches(empty_rule, "Yamaha", "MusicCast", "Room"));
  DiscoveryRule mc_rule;
  mc_rule.manufacturer = {"yamaha"};
  assert(discovery_rule_has_patterns(mc_rule));
  assert(discovery_rule_matches(mc_rule, "Yamaha Corporation", "RX-V6A",
                                "Living Room"));
  assert(!discovery_rule_matches(mc_rule, "Sonos", "Yamaha", "Yamaha"));
  DiscoveryRule combo;
  combo.manufacturer = {"Linkplay", "WiiM"};
  combo.model = {"Amp", "Pro"};
  assert(discovery_rule_matches(combo, "Linkplay Technology Inc.",
                                "WIIM Amp Pro", "Living Room"));
  assert(!discovery_rule_matches(combo, "Linkplay", "Other model", "Room"));
  assert(!discovery_rule_matches(combo, "Other", "WiiM Amp", "Room"));
  DiscoveryRule name_rule;
  name_rule.name = {"living"};
  assert(
      discovery_rule_matches(name_rule, "Unknown", "Unknown", "Living Room"));
  assert(!discovery_rule_matches(name_rule, "Living", "Living", "Room"));

  printf("discover util tests passed\n");
  return 0;
}
