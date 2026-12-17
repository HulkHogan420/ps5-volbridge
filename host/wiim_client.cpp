// SPDX-License-Identifier: GPL-3.0-or-later
#include "wiim_client.hpp"

#include <onion/log.h>

#include <time.h>

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

extern "C" {
int sceNetInit(void);
int sceNetPoolCreate(const char *, int, int);
int sceSslInit(size_t);
int sceHttpInit(int, int, size_t);
int sceHttpTerm(int);
int sceHttpCreateTemplate(int, const char *, int, int);
int sceHttpsSetSslCallback(int, void *, void *);
int sceHttpSetResponseHeaderMaxSize(int, size_t);
int sceHttpSetResolveTimeOut(int, unsigned int);
int sceHttpSetConnectTimeOut(int, unsigned int);
int sceHttpSetSendTimeOut(int, unsigned int);
int sceHttpSetRecvTimeOut(int, unsigned int);
int sceHttpDeleteTemplate(int);
int sceHttpCreateConnectionWithURL(int, const char *, int);
int sceHttpDeleteConnection(int);
int sceHttpCreateRequestWithURL(int, int, const char *, uint64_t);
int sceHttpSendRequest(int, const void *, size_t);
int sceHttpGetStatusCode(int, int *);
int sceHttpReadData(int, void *, size_t);
int sceHttpDeleteRequest(int);
}

namespace ps5vol::host {

namespace {

constexpr int64_t kSyncMaxAgeMs = 1500;
constexpr int64_t kErrorLogEveryMs = 10000;
constexpr unsigned int kHttpTimeoutUs = 2u * 1000u * 1000u;

int64_t monotonic_ms() {
  struct timespec ts {};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

struct ThrottleEntry {
  const char *fmt = nullptr;
  int64_t last = 0;
};

void log_throttled(int64_t now, const char *fmt, ...) {
  static ThrottleEntry entries[16];
  ThrottleEntry *slot = nullptr;
  for (ThrottleEntry &e : entries) {
    if (e.fmt == fmt) {
      slot = &e;
      break;
    }
    if (!e.fmt && !slot) slot = &e;
  }
  if (!slot) slot = &entries[0];
  if (slot->fmt == fmt && slot->last != 0 &&
      now - slot->last < kErrorLogEveryMs)
    return;
  slot->fmt = fmt;
  slot->last = now;
  char buf[512];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  LOG_WARN("ps5vol-net: %s", buf);
}

int ssl_accept_all(void) {
  return 0;
}

int parse_int_field(const char *json, const char *name, int fallback) {
  char key[64];
  snprintf(key, sizeof(key), "\"%s\":\"", name);
  const char *p = strstr(json, key);
  if (!p) return fallback;
  return atoi(p + strlen(key));
}

} // namespace

void WiimClient::set_last_error(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(last_error_, sizeof(last_error_), fmt, ap);
  va_end(ap);
  last_error_ms_ = monotonic_ms();
}

bool WiimClient::set_config(const WiimConfig &cfg) {
  const bool endpoint_changed =
      !cfg_valid_ || cfg_.ip != cfg.ip || cfg_.scheme != cfg.scheme;
  cfg_ = cfg;
  cfg_valid_ = true;
  if (endpoint_changed) {
    reset_http();
    synced_ = false;
    vol_ = -1;
    mute_ = -1;
    last_sync_ms_ = 0;
    last_attempt_ms_ = 0;
  }
  return endpoint_changed;
}

void WiimClient::note_attempt(int64_t now_ms) {
  last_attempt_ms_ = now_ms;
}

void WiimClient::mark_unsynced(int64_t now_ms) {
  synced_ = false;
  last_attempt_ms_ = now_ms;
}

void WiimClient::reset_http() {
  if (conn_ >= 0) {
    sceHttpDeleteConnection(conn_);
    conn_ = -1;
  }
  if (tmpl_ >= 0) {
    sceHttpDeleteTemplate(tmpl_);
    tmpl_ = -1;
  }
  if (http_ctx_ >= 0) {
    sceHttpTerm(http_ctx_);
    http_ctx_ = -1;
  }
}

bool WiimClient::open() {
  int rc;

  if (!cfg_valid_) return false;

  if (!net_inited_) {
    if ((rc = sceNetInit()) != 0) {
      log_throttled(monotonic_ms(), "sceNetInit rc=%d (0x%x)", rc,
                    (unsigned)rc);
      return false;
    }
    net_inited_ = true;
  }
  if (net_mem_ < 0) {
    const int mem = sceNetPoolCreate("ps5vol", 32 * 1024, 0);
    if (mem < 0) {
      log_throttled(monotonic_ms(), "sceNetPoolCreate rc=%d (0x%x)", mem,
                    (unsigned)mem);
      return false;
    }
    net_mem_ = mem;
  }
  if (ssl_ctx_ < 0) {
    const int ssl = sceSslInit(256 * 1024);
    if (ssl < 0) {
      log_throttled(monotonic_ms(), "sceSslInit rc=%d (0x%x)", ssl,
                    (unsigned)ssl);
      return false;
    }
    ssl_ctx_ = ssl;
  }

  if ((http_ctx_ = sceHttpInit(net_mem_, ssl_ctx_, 256 * 1024)) < 0) {
    log_throttled(monotonic_ms(), "sceHttpInit rc=%d (0x%x)", http_ctx_,
                  (unsigned)http_ctx_);
    http_ctx_ = -1;
    return false;
  }
  const bool use_https = cfg_.scheme != "http";
  /* Fourth argument is autoProxyConf, not Tls: keep the tested value 1 for
   * both schemes; the URL determines HTTP vs HTTPS. */
  if ((tmpl_ = sceHttpCreateTemplate(http_ctx_, "ps5vol/1.0", 2, 1)) < 0) {
    log_throttled(monotonic_ms(), "sceHttpCreateTemplate rc=%d (0x%x)", tmpl_,
                  (unsigned)tmpl_);
    tmpl_ = -1;
    reset_http();
    return false;
  }
  (void)sceHttpSetResponseHeaderMaxSize(tmpl_, 0x2000);
  bool timeout_failed = false;
  timeout_failed |= sceHttpSetResolveTimeOut(tmpl_, kHttpTimeoutUs) < 0;
  timeout_failed |= sceHttpSetConnectTimeOut(tmpl_, kHttpTimeoutUs) < 0;
  timeout_failed |= sceHttpSetSendTimeOut(tmpl_, kHttpTimeoutUs) < 0;
  timeout_failed |= sceHttpSetRecvTimeOut(tmpl_, kHttpTimeoutUs) < 0;
  if (timeout_failed)
    log_throttled(monotonic_ms(), "setting template timeouts failed");
  if (use_https &&
      (rc = sceHttpsSetSslCallback(
           tmpl_, reinterpret_cast<void *>(ssl_accept_all), nullptr)) < 0) {
    log_throttled(monotonic_ms(), "sceHttpsSetSslCallback rc=%d (0x%x)", rc,
                  (unsigned)rc);
    reset_http();
    return false;
  }
  char status_url[192];
  snprintf(status_url, sizeof(status_url),
           "%s://%s/httpapi.asp?command=getPlayerStatus", cfg_.scheme.c_str(),
           cfg_.ip.c_str());
  if ((conn_ = sceHttpCreateConnectionWithURL(tmpl_, status_url, 0)) < 0) {
    log_throttled(monotonic_ms(), "sceHttpCreateConnectionWithURL rc=%d (0x%x)",
                  conn_, (unsigned)conn_);
    conn_ = -1;
    reset_http();
    return false;
  }
  bool conn_timeout_failed = false;
  conn_timeout_failed |= sceHttpSetConnectTimeOut(conn_, kHttpTimeoutUs) < 0;
  conn_timeout_failed |= sceHttpSetSendTimeOut(conn_, kHttpTimeoutUs) < 0;
  conn_timeout_failed |= sceHttpSetRecvTimeOut(conn_, kHttpTimeoutUs) < 0;
  if (conn_timeout_failed)
    log_throttled(monotonic_ms(), "setting connection timeouts failed");
  LOG_INFO("ps5vol-net: HTTP ready for %s://%s (volume_step=%d)",
           cfg_.scheme.c_str(), cfg_.ip.c_str(), cfg_.step);
  return true;
}

/* GET a WiiM command. Returns true only for HTTP 2xx. */
bool WiimClient::do_get(const char *command, char *body, size_t body_size,
                        long *out_ms) {
  char url[512];
  int rc, status = -1;
  int req;
  size_t used = 0;
  struct timespec t0 {
  }, t1{};
  const int64_t now = monotonic_ms();

  snprintf(url, sizeof(url), "%s://%s/httpapi.asp?command=%s",
           cfg_.scheme.c_str(), cfg_.ip.c_str(), command);
  req = sceHttpCreateRequestWithURL(conn_, 0, url, 0);
  if (req < 0) {
    log_throttled(now, "create request rc=%d (0x%x)", req, (unsigned)req);
    set_last_error("create request rc=%d (0x%x)", req, (unsigned)req);
    return false;
  }
  clock_gettime(CLOCK_MONOTONIC, &t0);
  rc = sceHttpSendRequest(req, nullptr, 0);
  if (rc < 0) {
    log_throttled(now, "send %s rc=%d (0x%x)", command, rc, (unsigned)rc);
    set_last_error("send %s rc=%d (0x%x)", command, rc, (unsigned)rc);
    sceHttpDeleteRequest(req);
    return false;
  }
  rc = sceHttpGetStatusCode(req, &status);
  if (rc < 0) {
    log_throttled(now, "status %s rc=%d (0x%x)", command, rc, (unsigned)rc);
    set_last_error("status %s rc=%d (0x%x)", command, rc, (unsigned)rc);
    sceHttpDeleteRequest(req);
    return false;
  }
  while (used < body_size - 1) {
    rc = sceHttpReadData(req, body + used, body_size - used - 1);
    if (rc < 0) {
      log_throttled(now, "read %s rc=%d (0x%x)", command, rc, (unsigned)rc);
      set_last_error("read %s rc=%d (0x%x)", command, rc, (unsigned)rc);
      sceHttpDeleteRequest(req);
      return false;
    }
    if (rc == 0) break;
    used += (size_t)rc;
  }
  body[used] = 0;
  clock_gettime(CLOCK_MONOTONIC, &t1);
  if (out_ms)
    *out_ms =
        (t1.tv_sec - t0.tv_sec) * 1000L + (t1.tv_nsec - t0.tv_nsec) / 1000000L;
  sceHttpDeleteRequest(req);
  if (status < 200 || status >= 300) {
    log_throttled(now, "HTTP %d for %s body=%.80s", status, command, body);
    set_last_error("HTTP %d for %s", status, command);
    return false;
  }
  return true;
}

bool WiimClient::sync_status() {
  char body[1024];
  long ms = 0;
  last_attempt_ms_ = monotonic_ms();
  if (!do_get("getPlayerStatus", body, sizeof(body), &ms)) {
    last_attempt_ms_ = monotonic_ms();
    reset_http();
    synced_ = false;
    return false;
  }
  const int64_t completed_ms = monotonic_ms();
  last_attempt_ms_ = completed_ms;
  const int vol = parse_int_field(body, "vol", -1);
  const int mute = parse_int_field(body, "mute", -1);
  if (vol < 0 || vol > 100 || (mute != 0 && mute != 1)) {
    log_throttled(completed_ms, "unexpected getPlayerStatus: %.160s", body);
    set_last_error("unexpected getPlayerStatus: %.120s", body);
    reset_http();
    synced_ = false;
    return false;
  }
  if (!synced_) {
    LOG_INFO("ps5vol-net: initial state vol=%d mute=%d (%ld ms)", vol, mute,
             ms);
  } else if (vol != vol_ || mute != mute_) {
    LOG_INFO("ps5vol-net: synced external change vol %d->%d mute %d->%d", vol_,
             vol, mute_, mute);
  }
  vol_ = vol;
  mute_ = mute;
  last_sync_ms_ = completed_ms;
  synced_ = true;
  return true;
}

bool WiimClient::send_command(const char *command, int64_t now_ms) {
  char body[256];
  long ms = 0;
  if (!do_get(command, body, sizeof(body), &ms)) {
    reset_http();
    synced_ = false;
    return false;
  }
  if (body[0] != 'O' || body[1] != 'K') {
    log_throttled(now_ms, "command %s answered %.60s", command, body);
    set_last_error("command %s answered %.100s", command, body);
    reset_http();
    synced_ = false;
    return false;
  }
  return true;
}

void WiimClient::process_event(char event, int64_t now_ms) {
  if (event != 'U' && event != 'D' && event != 'M') return;

  /* The watcher labels positive GamePadData.AnalogRightY as 'U'. Verified on
   * the console: positive Y is stick-DOWN. So its 'D' token (negative Y,
   * stick up) is volume-up, and its 'U' token (stick down) is volume-down. */
  if (event == 'U')
    event = 'D';
  else if (event == 'D')
    event = 'U';

  if (conn_ < 0) {
    if (!open()) return;
    synced_ = false;
  }
  if (!synced_ || now_ms - last_sync_ms_ > kSyncMaxAgeMs) {
    if (!sync_status()) return;
  }

  char cmd[64];
  if (event == 'M') {
    const int target = mute_ ? 0 : 1;
    snprintf(cmd, sizeof(cmd), "setPlayerCmd:mute:%d", target);
    if (!send_command(cmd, now_ms)) return;
    mute_ = target;
    last_sync_ms_ = monotonic_ms();
    LOG_INFO("ps5vol-net: mute -> %d", target);
    return;
  }

  /* Volume up/down also unmutes, matching the usual TV remote behavior. */
  if (mute_) {
    if (!send_command("setPlayerCmd:mute:0", now_ms)) return;
    mute_ = 0;
  }
  const int old_vol = vol_;
  int target = vol_ + (event == 'U' ? cfg_.step : -cfg_.step);
  if (target < 0) target = 0;
  if (target > 100) target = 100;
  if (target != vol_) {
    snprintf(cmd, sizeof(cmd), "setPlayerCmd:vol:%d", target);
    if (!send_command(cmd, now_ms)) return;
    vol_ = target;
  }
  last_sync_ms_ = monotonic_ms();
  LOG_INFO("ps5vol-net: event %c vol %d->%d", event, old_vol, vol_);
}

} // namespace ps5vol::host
