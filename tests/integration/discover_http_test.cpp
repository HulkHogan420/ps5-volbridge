// SPDX-License-Identifier: GPL-3.0-or-later
/* Socket-level tests for the discovery HTTP helper. Includes discover.cpp so
 * the file-local parser/socket loop can be exercised against a local server. */
#include "discover.cpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cassert>
#include <cstdio>
#include <string>
#include <thread>

namespace {

int64_t test_now_ms() {
  struct timespec ts {};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int make_listener(uint16_t &port) {
  const int fd = socket(AF_INET, SOCK_STREAM, 0);
  assert(fd >= 0);
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  addr.sin_port = 0;
  assert(bind(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) == 0);
  assert(listen(fd, 1) == 0);
  socklen_t len = sizeof(addr);
  assert(getsockname(fd, reinterpret_cast<sockaddr *>(&addr), &len) == 0);
  port = ntohs(addr.sin_port);
  return fd;
}

bool run_case(const std::string &response, int hold_ms, bool expect_ok,
              std::string *body_out = nullptr) {
  uint16_t port = 0;
  const int listener = make_listener(port);
  std::thread server([&]() {
    const int client = accept(listener, nullptr, nullptr);
    assert(client >= 0);
    char request[1024];
    (void)recv(client, request, sizeof(request), 0);
    size_t sent = 0;
    while (sent < response.size()) {
      const ssize_t n =
          send(client, response.data() + sent, response.size() - sent, 0);
      assert(n > 0);
      sent += static_cast<size_t>(n);
    }
    if (hold_ms > 0) usleep(static_cast<useconds_t>(hold_ms) * 1000);
    close(client);
    close(listener);
  });
  std::string body;
  const bool ok = http_get_body("127.0.0.1", port, "/desc.xml",
                                test_now_ms() + 200, 257, body);
  server.join();
  assert(ok == expect_ok);
  if (body_out) *body_out = body;
  return ok;
}

} // namespace

int main() {
  std::string body;
  // A close-delimited response that stalls past the deadline is truncated,
  // not accepted as a complete body.
  assert(!run_case("HTTP/1.0 200 OK\r\n\r\npartial", 500, false, &body));

  // A server that closes normally still works for close-delimited responses.
  assert(run_case("HTTP/1.0 200 OK\r\n\r\nhello", 0, true, &body));
  assert(body == "hello");

  // Chunked bodies with trailers complete before the peer closes.
  assert(run_case("HTTP/1.1 200 OK\r\n"
                  "Transfer-Encoding: chunked\r\n\r\n"
                  "4;ext=1\r\nWiki\r\n"
                  "0\r\nX-Trailer: yes\r\n\r\n",
                  0, true, &body));
  assert(body == "Wiki");

  // A deliberately stalled Content-Length body also fails on timeout.
  assert(!run_case("HTTP/1.0 200 OK\r\nContent-Length: 5\r\n\r\nabc", 500,
                   false, &body));

  // Malformed, duplicate or conflicting framing headers are rejected instead
  // of falling back to a close-delimited body.
  assert(!run_case("HTTP/1.0 200 OK\r\nContent-Length: 5abc\r\n\r\nhello", 0,
                   false, &body));
  assert(!run_case("HTTP/1.0 200 OK\r\nContent-Length: 5\r\n"
                   "Content-Length: 5\r\n\r\nhello",
                   0, false, &body));
  assert(!run_case("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n"
                   "Content-Length: 5\r\n\r\n5\r\nhello\r\n0\r\n\r\n",
                   0, false, &body));

  // An oversized close-delimited response is rejected as truncated, not
  // silently accepted with its body cut at max_bytes.
  assert(!run_case("HTTP/1.0 200 OK\r\n\r\n" + std::string(9000, 'A'), 0, false,
                   &body));

  printf("discover http tests passed\n");
  return 0;
}
