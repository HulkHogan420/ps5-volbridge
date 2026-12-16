/* SSDP + UPnP description discovery for WiiM/Linkplay devices.
 *
 * Uses plain POSIX UDP/TCP sockets so it can run from the settings server's
 * connection thread without touching the WiiM HTTP worker's TLS context.
 */
#include "discover.hpp"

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
#include <vector>

namespace {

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
  if (flags >= 0)
    (void)fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

int wait_fd(int fd, short events, int64_t deadline) {
  for (;;) {
    const int left = remaining_ms(deadline);
    if (left <= 0)
      return 0;
    struct pollfd pfd {};
    pfd.fd = fd;
    pfd.events = events;
    const int rc = poll(&pfd, 1, left);
    if (rc < 0 && errno == EINTR)
      continue;
    if (rc <= 0)
      return 0;
    return pfd.revents;
  }
}

std::string trim(const std::string &s) {
  size_t a = 0;
  while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' ||
                          s[a] == '\n'))
    ++a;
  size_t b = s.size();
  while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' ||
                   s[b - 1] == '\n'))
    --b;
  return s.substr(a, b - a);
}

std::string lower(std::string s) {
  for (char &c : s) {
    if (c >= 'A' && c <= 'Z')
      c = (char)(c - 'A' + 'a');
  }
  return s;
}

bool contains_ci(const std::string &haystack, const char *needle) {
  return lower(haystack).find(lower(needle)) != std::string::npos;
}

bool extract_header(const std::string &text, const char *name, std::string &out) {
  const std::string lname = lower(name);
  size_t pos = 0;
  while (pos < text.size()) {
    size_t eol = text.find('\n', pos);
    if (eol == std::string::npos)
      eol = text.size();
    std::string line = text.substr(pos, eol - pos);
    const size_t colon = line.find(':');
    if (colon != std::string::npos &&
        lower(trim(line.substr(0, colon))) == lname) {
      out = trim(line.substr(colon + 1));
      return true;
    }
    pos = eol + 1;
  }
  return false;
}

bool parse_http_url(const std::string &url, std::string &ip, int &port,
                    std::string &path) {
  static const char kScheme[] = "http://";
  if (url.size() < sizeof(kScheme) - 1 ||
      lower(url.substr(0, sizeof(kScheme) - 1)) != kScheme)
    return false;
  const std::string rest = url.substr(sizeof(kScheme) - 1);
  const size_t slash = rest.find('/');
  const std::string authority =
      slash == std::string::npos ? rest : rest.substr(0, slash);
  path = slash == std::string::npos ? "/" : rest.substr(slash);
  const size_t colon = authority.rfind(':');
  std::string host = authority;
  port = 80;
  if (colon != std::string::npos) {
    host = authority.substr(0, colon);
    const std::string port_text = authority.substr(colon + 1);
    if (port_text.empty() || port_text.size() > 5)
      return false;
    int p = 0;
    for (char c : port_text) {
      if (c < '0' || c > '9')
        return false;
      p = p * 10 + (c - '0');
    }
    if (p < 1 || p > 65535)
      return false;
    port = p;
  }
  if (!ps5vol::web::valid_lan_ipv4(host))
    return false;
  ip = host;
  return true;
}

int tcp_connect(const std::string &ip, int port, int64_t deadline) {
  const int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0)
    return -1;
  set_nonblocking(fd);
  sockaddr_in addr {};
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
    const ssize_t n = send(fd, data.data() + sent, data.size() - sent,
                           MSG_NOSIGNAL);
    if (n > 0) {
      sent += (size_t)n;
      continue;
    }
    if (n < 0 && errno == EINTR)
      continue;
    if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
      if (!(wait_fd(fd, POLLOUT, deadline) & POLLOUT))
        return false;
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
  if (fd < 0)
    return false;
  std::string host = ip;
  if (port != 80)
    host += ":" + std::to_string(port);
  const std::string request = "GET " + path + " HTTP/1.0\r\nHost: " + host +
                              "\r\nConnection: close\r\n\r\n";
  bool ok = send_all(fd, request, deadline);
  std::string raw;
  char buf[4096];
  while (ok) {
    if (raw.size() > max_bytes + 8192)
      break;
    const ssize_t n = recv(fd, buf, sizeof(buf), 0);
    if (n > 0) {
      raw.append(buf, (size_t)n);
      continue;
    }
    if (n == 0)
      break;
    if (errno == EINTR)
      continue;
    if (errno == EAGAIN || errno == EWOULDBLOCK) {
      if (!(wait_fd(fd, POLLIN, deadline) & POLLIN))
        break;
      continue;
    }
    ok = false;
  }
  close(fd);
  if (!ok || raw.empty())
    return false;
  const size_t header_end = raw.find("\r\n\r\n");
  if (header_end == std::string::npos)
    return false;
  const size_t first_eol = raw.find('\n');
  const std::string status =
      first_eol == std::string::npos ? raw : raw.substr(0, first_eol);
  if (status.find(" 200") == std::string::npos)
    return false;
  body = raw.substr(header_end + 4);
  if (body.size() > max_bytes)
    body.resize(max_bytes);
  return true;
}

std::string xml_decode(std::string s) {
  struct Entity {
    const char *from;
    const char *to;
  };
  static const Entity entities[] = {
      {"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&#39;", "'"},
      {"&amp;", "&"},
  };
  for (const Entity &e : entities) {
    const std::string from = e.from;
    const std::string to = e.to;
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
      s.replace(pos, from.size(), to);
      pos += to.size();
    }
  }
  return s;
}

std::string xml_tag(const std::string &xml, const char *tag) {
  const std::string open = std::string("<") + tag + ">";
  const size_t start = xml.find(open);
  if (start == std::string::npos)
    return "";
  const size_t value_start = start + open.size();
  const std::string close = std::string("</") + tag + ">";
  const size_t end = xml.find(close, value_start);
  if (end == std::string::npos)
    return "";
  return xml_decode(trim(xml.substr(value_start, end - value_start)));
}

std::string quote_json(const std::string &s) {
  return "\"" + ps5vol::json_escape(s) + "\"";
}

} // namespace

static pthread_mutex_t g_discover_cache_mu = PTHREAD_MUTEX_INITIALIZER;
static std::string g_discover_cache_json;
static int64_t g_discover_cache_ms = 0;
static constexpr int64_t kDiscoverCacheTtlMs = 4000;

std::string discover_wiim_json_uncached(int timeout_ms) {
  if (timeout_ms < 500)
    timeout_ms = 500;
  const int64_t start_ms = now_ms();
  const int64_t deadline = start_ms + timeout_ms;
  /* Keep the description-fetch phase bounded as well: a LAN full of chatty
   * UPnP devices must not hold a settings-page client thread for long. */
  const int64_t fetch_deadline = start_ms + timeout_ms + 2200;

  const int fd = socket(AF_INET, SOCK_DGRAM, 0);
  if (fd < 0)
    return "[]";
  sockaddr_in local {};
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

  sockaddr_in mcast {};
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
    if (wait_ms <= 0)
      break;
    struct pollfd pfd {};
    pfd.fd = fd;
    pfd.events = POLLIN;
    const int rc = poll(&pfd, 1, wait_ms);
    if (rc <= 0)
      continue;
    char buf[4096];
    sockaddr_in from {};
    socklen_t from_len = sizeof(from);
    const ssize_t n =
        recvfrom(fd, buf, sizeof(buf), 0,
                 reinterpret_cast<sockaddr *>(&from), &from_len);
    if (n <= 0)
      continue;
    std::string location;
    if (!extract_header(std::string(buf, (size_t)n), "location", location))
      continue;
    if (std::find(locations.begin(), locations.end(), location) ==
        locations.end())
      locations.push_back(location);
  }
  close(fd);

  std::string json = "[";
  bool first = true;
  std::vector<std::string> seen_ips;
  const size_t max_locations = std::min<size_t>(locations.size(), 8);
  for (size_t i = 0; i < max_locations; ++i) {
    std::string ip, path;
    int port = 80;
    if (!parse_http_url(locations[i], ip, port, path))
      continue;
    if (std::find(seen_ips.begin(), seen_ips.end(), ip) != seen_ips.end())
      continue;
    const int64_t now = now_ms();
    if (now >= fetch_deadline)
      break;
    const int64_t body_deadline = std::min(now + 1200, fetch_deadline);
    std::string body;
    if (!http_get_body(ip, port, path, body_deadline, 32768, body))
      continue;
    const std::string name = xml_tag(body, "friendlyName");
    const std::string model = xml_tag(body, "modelName");
    const std::string manufacturer = xml_tag(body, "manufacturer");
    std::string uuid = xml_tag(body, "UDN");
    if (uuid.rfind("uuid:", 0) == 0)
      uuid.erase(0, 5);
    if (!contains_ci(manufacturer, "linkplay") && !contains_ci(model, "wiim") &&
        !contains_ci(name, "wiim"))
      continue;
    seen_ips.push_back(ip);
    if (!first)
      json += ",";
    first = false;
    json += "{\"ip\":" + quote_json(ip) + ",\"name\":" + quote_json(name) +
            ",\"model\":" + quote_json(model) +
            ",\"manufacturer\":" + quote_json(manufacturer) +
            ",\"uuid\":" + quote_json(uuid) + "}";
  }
  json += "]";
  return json;
}

std::string discover_wiim_json(int timeout_ms) {
  /* Serialize discovery and cache the result briefly so a few rapid clicks
   * (or several clients) cannot each burn the full scan budget. */
  pthread_mutex_lock(&g_discover_cache_mu);
  const int64_t now = now_ms();
  if (!g_discover_cache_json.empty() &&
      now - g_discover_cache_ms < kDiscoverCacheTtlMs) {
    const std::string cached = g_discover_cache_json;
    pthread_mutex_unlock(&g_discover_cache_mu);
    return cached;
  }
  const std::string result = discover_wiim_json_uncached(timeout_ms);
  g_discover_cache_json = result;
  g_discover_cache_ms = now_ms();
  pthread_mutex_unlock(&g_discover_cache_mu);
  return result;
}
