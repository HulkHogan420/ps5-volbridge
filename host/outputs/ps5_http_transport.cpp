// SPDX-License-Identifier: GPL-3.0-or-later
#include "outputs/ps5_http_transport.hpp"

#include "ps5_net.hpp"

#include <cstdio>
#include <cstring>
#include <string>

extern "C" {
int sceHttpSetConnectTimeOut(int, unsigned int);
int sceHttpSetSendTimeOut(int, unsigned int);
int sceHttpSetRecvTimeOut(int, unsigned int);
int sceHttpCreateConnectionWithURL(int, const char *, int);
int sceHttpDeleteConnection(int);
int sceHttpCreateRequestWithURL(int, int, const char *, uint64_t);
int sceHttpAddRequestHeader(int, const char *, const char *, unsigned int);
int sceHttpSendRequest(int, const void *, size_t);
int sceHttpGetStatusCode(int, int *);
int sceHttpReadData(int, void *, size_t);
int sceHttpDeleteRequest(int);
}

namespace ps5vol::host {

namespace {

int http_method_code(const std::string &method) {
  if (method == "GET") return 0;
  if (method == "POST") return 1;
  if (method == "PUT") return 4;
  return -1;
}

} // namespace

Ps5HttpTransport::~Ps5HttpTransport() {
  reset();
}

void Ps5HttpTransport::reset() {
  /* The sceHttp context is process-wide and shared with the WiiM client. */
  http_ctx_ = -1;
}

bool Ps5HttpTransport::request(const HttpRequest &request,
                               HttpResponse &response) {
  response = HttpResponse{};
  if (request.url.empty()) {
    response.error = "empty request URL";
    return false;
  }
  const int method = http_method_code(request.method);
  if (method < 0) {
    response.error = "unsupported HTTP method";
    return false;
  }
  Ps5HttpLock http_lock;
  int tmpl = -1;
  Ps5HttpInitError err;
  if (!ps5_http_ensure(http_ctx_, tmpl, &err)) {
    char msg[96];
    if (err.http_rc != 0)
      snprintf(msg, sizeof(msg), "HTTP init failed rc=%d (0x%x)", err.http_rc,
               static_cast<unsigned>(err.http_rc));
    else if (err.template_rc != 0)
      snprintf(msg, sizeof(msg), "template init failed rc=%d (0x%x)",
               err.template_rc, static_cast<unsigned>(err.template_rc));
    else
      snprintf(msg, sizeof(msg), "network init failed (stage %d rc=%d)",
               err.net.stage, err.net.rc);
    response.error = msg;
    http_ctx_ = -1;
    return false;
  }
  const int timeout_us =
      (request.timeout_ms > 0 ? request.timeout_ms : 2000) * 1000;
  int conn = -1;
  int req = -1;
  auto cleanup = [&]() {
    if (req >= 0) sceHttpDeleteRequest(req);
    if (conn >= 0) sceHttpDeleteConnection(conn);
  };
  conn = sceHttpCreateConnectionWithURL(tmpl, request.url.c_str(), 0);
  if (conn < 0) {
    cleanup();
    char msg[80];
    snprintf(msg, sizeof(msg), "could not create HTTP connection rc=%d (0x%x)",
             conn, static_cast<unsigned>(conn));
    response.error = msg;
    return false;
  }
  (void)sceHttpSetConnectTimeOut(conn, static_cast<unsigned int>(timeout_us));
  (void)sceHttpSetSendTimeOut(conn, static_cast<unsigned int>(timeout_us));
  (void)sceHttpSetRecvTimeOut(conn, static_cast<unsigned int>(timeout_us));
  req = sceHttpCreateRequestWithURL(conn, method, request.url.c_str(),
                                    request.body.size());
  if (req < 0) {
    cleanup();
    char msg[80];
    snprintf(msg, sizeof(msg), "could not create HTTP request rc=%d (0x%x)",
             req, static_cast<unsigned>(req));
    response.error = msg;
    return false;
  }
  for (const auto &header : request.headers) {
    const int hrc = sceHttpAddRequestHeader(req, header.first.c_str(),
                                            header.second.c_str(), 0);
    if (hrc < 0) {
      cleanup();
      char msg[80];
      snprintf(msg, sizeof(msg), "could not add HTTP header rc=%d (0x%x)", hrc,
               static_cast<unsigned>(hrc));
      response.error = msg;
      return false;
    }
  }
  const int send_rc = sceHttpSendRequest(
      req, request.body.empty() ? nullptr : request.body.data(),
      request.body.size());
  if (send_rc < 0) {
    cleanup();
    char msg[72];
    snprintf(msg, sizeof(msg), "HTTP send failed rc=%d (0x%x)", send_rc,
             static_cast<unsigned>(send_rc));
    response.error = msg;
    return false;
  }
  int status = -1;
  const int st_rc = sceHttpGetStatusCode(req, &status);
  if (st_rc < 0) {
    cleanup();
    char msg[72];
    snprintf(msg, sizeof(msg), "HTTP status failed rc=%d (0x%x)", st_rc,
             static_cast<unsigned>(st_rc));
    response.error = msg;
    return false;
  }
  response.status = status;
  char buf[1024];
  size_t used = 0;
  while (used < kHttpTransportMaxResponseBytes) {
    const size_t want = sizeof(buf);
    const int rc = sceHttpReadData(req, buf, want);
    if (rc < 0) {
      cleanup();
      char msg[72];
      snprintf(msg, sizeof(msg), "HTTP read failed rc=%d (0x%x)", rc,
               static_cast<unsigned>(rc));
      response.error = msg;
      response.body.clear();
      return false;
    }
    if (rc == 0) break;
    const size_t chunk = static_cast<size_t>(rc);
    if (used + chunk > kHttpTransportMaxResponseBytes)
      response.body.append(buf, kHttpTransportMaxResponseBytes - used);
    else
      response.body.append(buf, chunk);
    used += chunk;
  }
  cleanup();
  return true;
}

} // namespace ps5vol::host
