/* SSDP + UPnP description discovery for WiiM/Linkplay devices.
 *
 * Uses plain POSIX UDP/TCP sockets so it can run from the settings server's
 * connection thread without touching the WiiM HTTP worker's TLS context.
 */
#include "discover.hpp"

#include "discovery_util.hpp"
#include "json_util.hpp"
#include "settings_util.hpp"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace ps5vol::discover;

int64_t now_ms() {
  struct timespec ts {};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int remaining_ms(int64_t deadline) {
  const int64_t left = deadline - now_ms();
  return left > 0 ? (int)left : 0;
}

void set_nonblocking(int fd) {
  const int flags = fcntl(fd, F_GETFL, 0);
  if (flags >= 0) (void)fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

int wait_fd(int fd, short events, int64_t deadline) {
  for (;;) {
    const int left = remaining_ms(deadline);
    if (left <= 0) return 0;
    struct pollfd pfd {};
    pfd.fd = fd;
    pfd.events = events;
    const int rc = poll(&pfd, 1, left);
    if (rc < 0 && errno == EINTR) continue;
    if (rc <= 0) return 0;
    return pfd.revents;
  }
}

int tcp_connect(const std::string &ip, int port, int64_t deadline) {
  const int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) return -1;
  set_nonblocking(fd);
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons((uint16_t)port);
  if (inet_pton(AF_INET, ip.c_str(), &addr.sin_addr) != 1) {
    close(fd);
    return -1;
  }
  int rc = connect(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr));
  if (rc < 0) {
    if (errno != EINPROGRESS) {
      close(fd);
      return -1;
    }
    if (!(wait_fd(fd, POLLOUT, deadline) & POLLOUT)) {
      close(fd);
      return -1;
    }
    int err = 0;
    socklen_t len = sizeof(err);
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) != 0 || err != 0) {
      close(fd);
      return -1;
    }
  }
  return fd;
}

bool send_all(int fd, const std::string &data, int64_t deadline) {
  size_t sent = 0;
  while (sent < data.size()) {
    const ssize_t n =
        send(fd, data.data() + sent, data.size() - sent, MSG_NOSIGNAL);
    if (n > 0) {
      sent += (size_t)n;
      continue;
    }
    if (n < 0 && errno == EINTR) continue;
    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
      if (!(wait_fd(fd, POLLOUT, deadline) & POLLOUT)) return false;
      continue;
    }
    return false;
  }
  return true;
}

/* Minimal HTTP/1.0 GET; returns the body of a 200 response. */
bool http_get_body(const std::string &ip, int port, const std::string &path,
                   int64_t deadline, size_t max_bytes, std::string &body) {
  const int fd = tcp_connect(ip, port, deadline);
  if (fd < 0) return false;
  std::string host = ip;
  if (port != 80) host += ":" + std::to_string(port);
  const std::string request = "GET " + path + " HTTP/1.0\r\nHost: " + host +
                              "\r\nConnection: close\r\n\r\n";
  bool ok = send_all(fd, request, deadline);
  std::string raw;
  char buf[4096];
  ps5vol::discover::HttpResponseHead head;
  bool head_parsed = false;
  while (ok) {
    if (!head_parsed) {
      const ps5vol::discover::HttpParseStatus hs =
          ps5vol::discover::parse_http_response_head(raw, head);
      if (hs == ps5vol::discover::HttpParseStatus::Invalid) {
        ok = false;
        break;
      }
      if (hs == ps5vol::discover::HttpParseStatus::Ok) head_parsed = true;
    }
    if (head_parsed && !head.needs_eof) {
      if (head.chunked) {
        const ps5vol::discover::ChunkedStatus cs =
            ps5vol::discover::parse_chunked_body(
                std::string_view(raw).substr(head.body_offset));
        if (cs == ps5vol::discover::ChunkedStatus::Complete) break;
        if (cs == ps5vol::discover::ChunkedStatus::Invalid) {
          ok = false;
          break;
        }
      } else if (raw.size() - head.body_offset >= head.content_length) {
        break;
      }
    }
    if (raw.size() > max_bytes + 8192) {
      ok = false;
      break;
    }
    const ssize_t n = recv(fd, buf, sizeof(buf), 0);
    if (n > 0) {
      raw.append(buf, (size_t)n);
      continue;
    }
    if (n == 0) break;
    if (errno == EINTR) continue;
    if (errno == EAGAIN || errno == EWOULDBLOCK) {
      const int revents = wait_fd(fd, POLLIN, deadline);
      /* A poll timeout is not EOF: close-delimited responses must fail
       * instead of returning a truncated body as complete. */
      if (revents == 0) {
        ok = false;
        break;
      }
      if (revents & POLLIN) continue;
      if (revents & POLLHUP) continue; /* next recv returns 0 (EOF) */
      ok = false;
      break;
    }
    ok = false;
  }
  close(fd);
  if (!ok || raw.empty()) return false;
  std::string decoded;
  if (ps5vol::discover::evaluate_http_response(raw, &decoded) !=
      ps5vol::discover::HttpParseStatus::Ok)
    return false;
  body = std::move(decoded);
  if (body.size() > max_bytes) body.resize(max_bytes);
  return true;
}

std::string quote_json(const std::string &s) {
  return "\"" + ps5vol::json_escape(s) + "\"";
}

constexpr int64_t kDiscoverCacheTtlMs = 4000;

std::string discover_json_uncached(
    int timeout_ms,
    const std::vector<ps5vol::host::DiscoverableOutput> &outputs) {
  if (timeout_ms < 500) timeout_ms = 500;
  const int64_t start_ms = now_ms();
  const int64_t deadline = start_ms + timeout_ms;
  /* Keep the description-fetch phase bounded as well: a LAN full of chatty
   * UPnP devices must not hold a settings-page client thread for long. */
  const int64_t fetch_deadline = start_ms + timeout_ms + 2200;

  const int fd = socket(AF_INET, SOCK_DGRAM, 0);
  if (fd < 0) return "[]";
  sockaddr_in local{};
  local.sin_family = AF_INET;
  local.sin_port = 0;
  local.sin_addr.s_addr = htonl(INADDR_ANY);
  if (bind(fd, reinterpret_cast<sockaddr *>(&local), sizeof(local)) != 0) {
    close(fd);
    return "[]";
  }
  set_nonblocking(fd);
  const int ttl = 2;
  (void)setsockopt(fd, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof(ttl));

  sockaddr_in mcast{};
  mcast.sin_family = AF_INET;
  mcast.sin_port = htons(1900);
  (void)inet_pton(AF_INET, "239.255.255.250", &mcast.sin_addr);
  static const char kMsearch[] =
      "M-SEARCH * HTTP/1.1\r\n"
      "HOST: 239.255.255.250:1900\r\n"
      "MAN: \"ssdp:discover\"\r\n"
      "MX: 1\r\n"
      "ST: urn:schemas-upnp-org:device:MediaRenderer:1\r\n"
      "\r\n";

  constexpr size_t kMaxLocations = 64;
  std::vector<std::string> locations;
  int sends = 0;
  int64_t next_send = now_ms();
  while (now_ms() < deadline) {
    const int64_t now = now_ms();
    if (sends < 2 && now >= next_send) {
      (void)sendto(fd, kMsearch, sizeof(kMsearch) - 1, 0,
                   reinterpret_cast<sockaddr *>(&mcast), sizeof(mcast));
      ++sends;
      next_send = now + 300;
    }
    int wait_ms = remaining_ms(deadline);
    if (sends < 2)
      wait_ms = std::min(wait_ms, (int)std::max<int64_t>(1, next_send - now));
    if (wait_ms <= 0) break;
    struct pollfd pfd {};
    pfd.fd = fd;
    pfd.events = POLLIN;
    const int rc = poll(&pfd, 1, wait_ms);
    if (rc < 0) {
      if (errno == EINTR) continue;
      break;
    }
    if (rc == 0) continue;
    char buf[4096];
    sockaddr_in from{};
    socklen_t from_len = sizeof(from);
    const ssize_t n = recvfrom(fd, buf, sizeof(buf), 0,
                               reinterpret_cast<sockaddr *>(&from), &from_len);
    if (n <= 0) continue;
    std::string location;
    if (!extract_header(std::string(buf, (size_t)n), "location", location))
      continue;
    if (locations.size() < kMaxLocations &&
        std::find(locations.begin(), locations.end(), location) ==
            locations.end())
      locations.push_back(location);
  }
  close(fd);

  std::string json = "[";
  bool first = true;
  std::vector<std::string> tried_ips;
  const size_t max_locations = std::min<size_t>(locations.size(), 8);
  for (size_t i = 0; i < max_locations; ++i) {
    std::string ip, path;
    int port = 80;
    if (!parse_http_url(locations[i], ip, port, path)) continue;
    /* Deduplicate every responder IP, including non-WiiM UPnP stacks that
     * advertise several locations on one address, so they cannot consume all
     * fetch slots before a WiiM responder is checked. */
    if (std::find(tried_ips.begin(), tried_ips.end(), ip) != tried_ips.end())
      continue;
    tried_ips.push_back(ip);
    const int64_t now = now_ms();
    if (now >= fetch_deadline) break;
    const int64_t body_deadline = std::min(now + 1200, fetch_deadline);
    std::string body;
    if (!http_get_body(ip, port, path, body_deadline, 32768, body)) continue;
    const std::string name = xml_tag(body, "friendlyName");
    const std::string model = xml_tag(body, "modelName");
    const std::string manufacturer = xml_tag(body, "manufacturer");
    const std::string model_number = xml_tag(body, "modelNumber");
    const std::string model_description = xml_tag(body, "modelDescription");
    const std::string serial_number = xml_tag(body, "serialNumber");
    const std::string device_type = xml_tag(body, "deviceType");
    std::string uuid = xml_tag(body, "UDN");
    if (uuid.rfind("uuid:", 0) == 0) uuid.erase(0, 5);

    std::string matches;
    bool any_match = false;
    for (const ps5vol::host::DiscoverableOutput &out : outputs) {
      bool out_matched = false;
      for (const ps5vol::discover::DiscoveryRule &rule : out.rules) {
        if (ps5vol::discover::discovery_rule_matches(rule, manufacturer, model,
                                                     name)) {
          out_matched = true;
          break;
        }
      }
      if (!out_matched) continue;
      if (any_match) matches += ",";
      any_match = true;
      matches += "{\"id\":" + quote_json(out.id) +
                 ",\"name\":" + quote_json(out.display_name) +
                 ",\"builtin\":" + (out.builtin ? "true" : "false") + "}";
    }
    if (!any_match) continue;
    if (!first) json += ",";
    first = false;
    json += "{\"ip\":" + quote_json(ip) + ",\"name\":" + quote_json(name) +
            ",\"model\":" + quote_json(model) +
            ",\"manufacturer\":" + quote_json(manufacturer) +
            ",\"uuid\":" + quote_json(uuid) +
            ",\"model_number\":" + quote_json(model_number) +
            ",\"model_description\":" + quote_json(model_description) +
            ",\"serial_number\":" + quote_json(serial_number) +
            ",\"device_type\":" + quote_json(device_type) + ",\"matches\":[" +
            matches + "]}";
  }
  json += "]";
  return json;
}

} // namespace

namespace ps5vol::host {

DiscoveryService &discovery_service() {
  static DiscoveryService service;
  return service;
}

std::string
DiscoveryService::discover(int timeout_ms,
                           const std::vector<DiscoverableOutput> &outputs) {
  /* Serialize discovery and cache the result briefly so a few rapid clicks
   * (or several clients) cannot each burn the full scan budget. */
  pthread_mutex_lock(&cache_mu_);
  const int64_t now = now_ms();
  if (!cache_json_.empty() && now - cache_ms_ < kDiscoverCacheTtlMs) {
    const std::string cached = cache_json_;
    pthread_mutex_unlock(&cache_mu_);
    return cached;
  }
  const std::string result = discover_json_uncached(timeout_ms, outputs);
  cache_json_ = result;
  cache_ms_ = now_ms();
  pthread_mutex_unlock(&cache_mu_);
  return result;
}

void DiscoveryService::invalidate() {
  pthread_mutex_lock(&cache_mu_);
  cache_json_.clear();
  cache_ms_ = 0;
  pthread_mutex_unlock(&cache_mu_);
}

} // namespace ps5vol::host
