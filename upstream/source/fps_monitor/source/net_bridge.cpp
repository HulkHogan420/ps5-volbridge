/* WiiM Amp Pro volume bridge worker.
 *
 * Listens for UDP events from the SceShellUI watcher on loopback and applies
 * them through the WiiM local httpapi.asp API over HTTPS by default (or plain
 * HTTP when wiim_scheme=http). For HTTPS the WiiM's certificate is
 * self-signed, so the template installs an accept-all SSL callback (same
 * approach as ps5-payload-dev/elfldr). All requests go to the configured LAN
 * address of the WiiM; nothing is exposed to other hosts. HTTP requests use
 * bounded timeouts and reconnect automatically after errors/endpoint changes.
 *
 * Configuration: /data/ps5vol/config.ini
 *   wiim_ip=192.168.1.50
 *   wiim_scheme=https
 *   volume_step=1
 *
 * Event tokens from the watcher: 'U' = positive AnalogRightY (stick down),
 * 'D' = negative AnalogRightY (stick up), 'M' = toggle mute. The host maps
 * 'D' to volume-up and 'U' to volume-down.
 */
#include "net_bridge.hpp"

#include "button_table.hpp"
#include "config_util.hpp"
#include "raw_capture_util.hpp"

#include <onion/log.h>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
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

namespace {

constexpr const char *kConfigPath = "/data/ps5vol/config.ini";
constexpr uint16_t kEventPort = 39032;
constexpr uint16_t kRawPort = 39033;
constexpr uint16_t kRawControlPort = 39034;
constexpr int64_t kRawCaptureIdleMs = 2500;
constexpr int64_t kRawArmRefreshMs = 500;
constexpr int kRawStartMaxAttempts = 4;
/* Stop control-port traffic after this long without a matching session
 * acknowledgement, while still accepting legacy/session-0 raw packets. */
constexpr int64_t kRawControlGraceMs = 4000;
constexpr uint32_t kRawSupportedMask = ps5vol::kSupportedMask;
constexpr int kDefaultVolumeStep = 1;
constexpr int64_t kSyncIdleMs = 1000;
constexpr int64_t kSyncMaxAgeMs = 1500;
constexpr int64_t kErrorLogEveryMs = 10000;
/* Keep a dead WiiM from wedging the single network worker for long. */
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

struct Config {
  char ip[64] = {};
  char scheme[8] = "https";
  int step = kDefaultVolumeStep;
};

enum class ConfigLoadResult { Ok, Missing, Error, TooLarge, InvalidIp };

const char *config_load_problem(ConfigLoadResult result) {
  switch (result) {
  case ConfigLoadResult::Ok:
    return "ok";
  case ConfigLoadResult::Missing:
    return "config file is missing";
  case ConfigLoadResult::Error:
    return "config file could not be read";
  case ConfigLoadResult::TooLarge:
    return "config file is too large";
  case ConfigLoadResult::InvalidIp:
    return "no valid wiim_ip in config file";
  }
  return "unknown config error";
}

Config g_cfg;
bool g_cfg_valid = false;

int g_net_mem = -1;
int g_ssl_ctx = -1;
int g_http_ctx = -1;
int g_tmpl = -1;
int g_conn = -1;
bool g_net_inited = false;

int g_vol = -1;
int g_mute = -1;
int64_t g_last_sync_ms = 0;
int64_t g_last_attempt_ms = 0;
bool g_synced = false;
int g_last_event = 0;
int64_t g_last_event_ms = 0;
char g_last_error[160] = {};
int64_t g_last_error_ms = 0;

void set_last_error(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(g_last_error, sizeof(g_last_error), fmt, ap);
  va_end(ap);
  g_last_error_ms = monotonic_ms();
}

void note_event(char token, int64_t now) {
  g_last_event = (unsigned char)token;
  g_last_event_ms = now;
}

/* Snapshot read by the settings web server. */
pthread_mutex_t g_snapshot_mu = PTHREAD_MUTEX_INITIALIZER;
NetBridgeState g_snapshot{};
int64_t g_snapshot_sync_ms = 0;
int64_t g_snapshot_event_ms = 0;
int64_t g_snapshot_error_ms = 0;
std::atomic_bool g_reload_requested{false};
int g_wake_read_fd = -1;
std::atomic<int> g_wake_write_fd{-1};
pthread_mutex_t g_wake_mu = PTHREAD_MUTEX_INITIALIZER;

/* Raw primary-controller button capture from the watcher (UDP 39033). */
pthread_mutex_t g_raw_mu = PTHREAD_MUTEX_INITIALIZER;
uint32_t g_raw_current = 0;
uint32_t g_raw_chord_union = 0;
uint32_t g_raw_last_chord = 0;
bool g_raw_active = false;
uint64_t g_raw_completed_seq = 0;
int64_t g_raw_completed_ms = 0;
int64_t g_raw_last_learn_ms = 0;
int64_t g_raw_last_arm_ms = 0;
uint32_t g_raw_session_id = 0;
bool g_raw_start_pending = false;
bool g_raw_fallback_logged = false;
bool g_raw_control_gave_up_logged = false;
int g_raw_start_attempts = 0;
int64_t g_raw_control_until_ms = 0;

/* Persistent per-port UDP senders. Keeping event and raw-control sockets
 * separate stops ICMP/connection errors from a closed control listener from
 * poisoning the next quick-volume event send. */
struct LoopbackSender {
  pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
  int fd = -1;
};
LoopbackSender g_event_sender;
LoopbackSender g_control_sender;

bool send_loopback_slot(LoopbackSender &slot, uint16_t port, const void *data,
                        size_t len) {
  pthread_mutex_lock(&slot.mu);
  if (slot.fd < 0) {
    const int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd >= 0) {
      const int flags = fcntl(fd, F_GETFL, 0);
      if (flags >= 0) (void)fcntl(fd, F_SETFL, flags | O_NONBLOCK);
      slot.fd = fd;
    }
  }
  bool ok = false;
  if (slot.fd >= 0) {
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    for (int attempt = 0; attempt < 2 && !ok; ++attempt) {
      ssize_t n;
      do {
        n = sendto(slot.fd, data, len, 0, reinterpret_cast<sockaddr *>(&addr),
                   sizeof(addr));
      } while (n < 0 && errno == EINTR);
      if (n == static_cast<ssize_t>(len)) {
        ok = true;
        break;
      }
      if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
        if (attempt == 0) {
          pollfd pfd{};
          pfd.fd = slot.fd;
          pfd.events = POLLOUT;
          int pr;
          do {
            pr = poll(&pfd, 1, 10);
          } while (pr < 0 && errno == EINTR);
          if (pr > 0 && (pfd.revents & POLLOUT)) continue;
        }
        break; /* transient congestion: keep the socket */
      }
      close(slot.fd);
      slot.fd = -1;
      break;
    }
  }
  pthread_mutex_unlock(&slot.mu);
  return ok;
}

bool send_loopback_packet(uint16_t port, const void *data, size_t len) {
  if (port == kEventPort)
    return send_loopback_slot(g_event_sender, port, data, len);
  if (port == kRawControlPort)
    return send_loopback_slot(g_control_sender, port, data, len);
  return false;
}

void update_raw_buttons(uint32_t mask, uint32_t session, bool tagged,
                        int64_t now) {
  mask &= kRawSupportedMask;
  bool log_fallback = false;
  const char *fallback_kind = nullptr;
  pthread_mutex_lock(&g_raw_mu);
  if (!ps5vol::raw_session_accepts(g_raw_session_id, session, tagged)) {
    pthread_mutex_unlock(&g_raw_mu);
    return;
  }
  if (g_raw_session_id != 0 && !g_raw_fallback_logged &&
      ((tagged && session == 0) || !tagged)) {
    g_raw_fallback_logged = true;
    log_fallback = true;
    fallback_kind = tagged ? "fallback session-0" : "legacy untagged";
  }
  /* Only a tagged packet matching our session acknowledges control traffic.
   * Legacy/session-0 fallback packets are still used, but do not keep the
   * host retrying a closed control port forever. */
  if (tagged && session != 0 && session == g_raw_session_id)
    g_raw_start_pending = false;
  if (mask != 0) {
    g_raw_active = true;
    g_raw_chord_union |= mask;
  } else if (g_raw_active) {
    g_raw_active = false;
    g_raw_last_chord = g_raw_chord_union;
    g_raw_chord_union = 0;
    ++g_raw_completed_seq;
    g_raw_completed_ms = now;
  }
  g_raw_current = mask;
  pthread_mutex_unlock(&g_raw_mu);
  if (log_fallback)
    LOG_WARN("ps5vol-net: raw capture using %s watcher", fallback_kind);
}

void publish_state() {
  NetBridgeState next{};
  snprintf(next.wiim_ip, sizeof(next.wiim_ip), "%s", g_cfg.ip);
  snprintf(next.wiim_scheme, sizeof(next.wiim_scheme), "%s", g_cfg.scheme);
  next.volume_step = g_cfg.step;
  next.volume = g_vol;
  next.mute = g_mute;
  next.synced = g_synced;
  next.last_event = g_last_event;
  snprintf(next.last_error, sizeof(next.last_error), "%s", g_last_error);
  pthread_mutex_lock(&g_snapshot_mu);
  g_snapshot = next;
  g_snapshot_sync_ms = g_last_sync_ms;
  g_snapshot_event_ms = g_last_event_ms;
  g_snapshot_error_ms = g_last_error_ms;
  pthread_mutex_unlock(&g_snapshot_mu);
}

void http_reset();

void apply_config(const Config &next) {
  const bool endpoint_changed = !g_cfg_valid ||
                                strcmp(g_cfg.ip, next.ip) != 0 ||
                                strcmp(g_cfg.scheme, next.scheme) != 0;
  g_cfg = next;
  g_cfg_valid = true;
  if (endpoint_changed) {
    http_reset();
    g_synced = false;
    g_vol = -1;
    g_mute = -1;
    g_last_sync_ms = 0;
    g_last_attempt_ms = 0;
  }
  publish_state();
}

/* Reads wiim_ip, wiim_scheme and volume_step from config.ini into out. Does
 * not touch the active configuration; reports why the file was rejected so
 * startup/reload logs can distinguish missing, unreadable, oversize and
 * invalid-IP configs. */
ConfigLoadResult read_config(Config &out) {
  out.ip[0] = 0;
  snprintf(out.scheme, sizeof(out.scheme), "https");
  out.step = kDefaultVolumeStep;

  std::string text;
  const ps5vol::web::ConfigReadStatus status =
      ps5vol::web::read_config_file(kConfigPath, text);
  if (status == ps5vol::web::ConfigReadStatus::Missing)
    return ConfigLoadResult::Missing;
  if (status == ps5vol::web::ConfigReadStatus::Error)
    return ConfigLoadResult::Error;
  if (status == ps5vol::web::ConfigReadStatus::TooLarge)
    return ConfigLoadResult::TooLarge;
  const ps5vol::web::ConfigValues values = ps5vol::web::parse_config_text(text);
  if (!ps5vol::web::valid_unicast_ipv4(values.wiim_ip)) {
    out.ip[0] = 0;
    return ConfigLoadResult::InvalidIp;
  }
  snprintf(out.ip, sizeof(out.ip), "%s", values.wiim_ip.c_str());
  snprintf(out.scheme, sizeof(out.scheme), "%s", values.wiim_scheme.c_str());
  out.step = values.volume_step;
  return ConfigLoadResult::Ok;
}

int ssl_accept_all(void) {
  return 0;
}

void http_reset() {
  if (g_conn >= 0) {
    sceHttpDeleteConnection(g_conn);
    g_conn = -1;
  }
  if (g_tmpl >= 0) {
    sceHttpDeleteTemplate(g_tmpl);
    g_tmpl = -1;
  }
  if (g_http_ctx >= 0) {
    sceHttpTerm(g_http_ctx);
    g_http_ctx = -1;
  }
}

bool http_open() {
  int rc;

  if (!g_cfg_valid) return false;

  if (!g_net_inited) {
    if ((rc = sceNetInit()) != 0) {
      log_throttled(monotonic_ms(), "sceNetInit rc=%d (0x%x)", rc,
                    (unsigned)rc);
      return false;
    }
    g_net_inited = true;
  }
  if (g_net_mem < 0) {
    const int mem = sceNetPoolCreate("ps5vol", 32 * 1024, 0);
    if (mem < 0) {
      log_throttled(monotonic_ms(), "sceNetPoolCreate rc=%d (0x%x)", mem,
                    (unsigned)mem);
      return false;
    }
    g_net_mem = mem;
  }
  if (g_ssl_ctx < 0) {
    const int ssl = sceSslInit(256 * 1024);
    if (ssl < 0) {
      log_throttled(monotonic_ms(), "sceSslInit rc=%d (0x%x)", ssl,
                    (unsigned)ssl);
      return false;
    }
    g_ssl_ctx = ssl;
  }

  if ((g_http_ctx = sceHttpInit(g_net_mem, g_ssl_ctx, 256 * 1024)) < 0) {
    log_throttled(monotonic_ms(), "sceHttpInit rc=%d (0x%x)", g_http_ctx,
                  (unsigned)g_http_ctx);
    g_http_ctx = -1;
    return false;
  }
  const bool use_https = strcmp(g_cfg.scheme, "http") != 0;
  /* Fourth argument is autoProxyConf, not Tls: keep the tested value 1 for
   * both schemes; the URL determines HTTP vs HTTPS. */
  if ((g_tmpl = sceHttpCreateTemplate(g_http_ctx, "ps5vol/1.0", 2, 1)) < 0) {
    log_throttled(monotonic_ms(), "sceHttpCreateTemplate rc=%d (0x%x)", g_tmpl,
                  (unsigned)g_tmpl);
    g_tmpl = -1;
    http_reset();
    return false;
  }
  (void)sceHttpSetResponseHeaderMaxSize(g_tmpl, 0x2000);
  bool timeout_failed = false;
  timeout_failed |= sceHttpSetResolveTimeOut(g_tmpl, kHttpTimeoutUs) < 0;
  timeout_failed |= sceHttpSetConnectTimeOut(g_tmpl, kHttpTimeoutUs) < 0;
  timeout_failed |= sceHttpSetSendTimeOut(g_tmpl, kHttpTimeoutUs) < 0;
  timeout_failed |= sceHttpSetRecvTimeOut(g_tmpl, kHttpTimeoutUs) < 0;
  if (timeout_failed)
    log_throttled(monotonic_ms(), "setting template timeouts failed");
  if (use_https &&
      (rc = sceHttpsSetSslCallback(
           g_tmpl, reinterpret_cast<void *>(ssl_accept_all), nullptr)) < 0) {
    log_throttled(monotonic_ms(), "sceHttpsSetSslCallback rc=%d (0x%x)", rc,
                  (unsigned)rc);
    http_reset();
    return false;
  }
  char status_url[192];
  snprintf(status_url, sizeof(status_url),
           "%s://%s/httpapi.asp?command=getPlayerStatus", g_cfg.scheme,
           g_cfg.ip);
  if ((g_conn = sceHttpCreateConnectionWithURL(g_tmpl, status_url, 0)) < 0) {
    log_throttled(monotonic_ms(), "sceHttpCreateConnectionWithURL rc=%d (0x%x)",
                  g_conn, (unsigned)g_conn);
    g_conn = -1;
    http_reset();
    return false;
  }
  bool conn_timeout_failed = false;
  conn_timeout_failed |= sceHttpSetConnectTimeOut(g_conn, kHttpTimeoutUs) < 0;
  conn_timeout_failed |= sceHttpSetSendTimeOut(g_conn, kHttpTimeoutUs) < 0;
  conn_timeout_failed |= sceHttpSetRecvTimeOut(g_conn, kHttpTimeoutUs) < 0;
  if (conn_timeout_failed)
    log_throttled(monotonic_ms(), "setting connection timeouts failed");
  LOG_INFO("ps5vol-net: HTTP ready for %s://%s (volume_step=%d)", g_cfg.scheme,
           g_cfg.ip, g_cfg.step);
  return true;
}

/* GET a WiiM command. Returns true only for HTTP 2xx. */
bool do_get(const char *command, char *body, size_t body_size, long *out_ms) {
  char url[512];
  int rc, status = -1;
  int req;
  size_t used = 0;
  struct timespec t0 {
  }, t1{};
  const int64_t now = monotonic_ms();

  snprintf(url, sizeof(url), "%s://%s/httpapi.asp?command=%s", g_cfg.scheme,
           g_cfg.ip, command);
  req = sceHttpCreateRequestWithURL(g_conn, 0, url, 0);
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

int parse_int_field(const char *json, const char *name, int fallback) {
  char key[64];
  snprintf(key, sizeof(key), "\"%s\":\"", name);
  const char *p = strstr(json, key);
  if (!p) return fallback;
  return atoi(p + strlen(key));
}

bool sync_status() {
  char body[1024];
  long ms = 0;
  g_last_attempt_ms = monotonic_ms();
  if (!do_get("getPlayerStatus", body, sizeof(body), &ms)) {
    g_last_attempt_ms = monotonic_ms();
    return false;
  }
  const int64_t completed_ms = monotonic_ms();
  g_last_attempt_ms = completed_ms;
  const int vol = parse_int_field(body, "vol", -1);
  const int mute = parse_int_field(body, "mute", -1);
  if (vol < 0 || vol > 100 || (mute != 0 && mute != 1)) {
    log_throttled(completed_ms, "unexpected getPlayerStatus: %.160s", body);
    set_last_error("unexpected getPlayerStatus: %.120s", body);
    return false;
  }
  if (!g_synced) {
    LOG_INFO("ps5vol-net: initial state vol=%d mute=%d (%ld ms)", vol, mute,
             ms);
  } else if (vol != g_vol || mute != g_mute) {
    LOG_INFO("ps5vol-net: synced external change vol %d->%d mute %d->%d", g_vol,
             vol, g_mute, mute);
  }
  g_vol = vol;
  g_mute = mute;
  g_last_sync_ms = completed_ms;
  g_synced = true;
  return true;
}

bool send_command(const char *command, int64_t now) {
  char body[256];
  long ms = 0;
  if (!do_get(command, body, sizeof(body), &ms)) {
    http_reset();
    g_synced = false;
    return false;
  }
  if (body[0] != 'O' || body[1] != 'K') {
    log_throttled(now, "command %s answered %.60s", command, body);
    set_last_error("command %s answered %.100s", command, body);
    http_reset();
    g_synced = false;
    return false;
  }
  return true;
}

void process_event(char event, int64_t now) {
  if (event != 'U' && event != 'D' && event != 'M') return;

  /* The watcher labels positive GamePadData.AnalogRightY as 'U'. Verified on
   * the console: positive Y is stick-DOWN. So its 'D' token (negative Y,
   * stick up) is volume-up, and its 'U' token (stick down) is volume-down. */
  if (event == 'U')
    event = 'D';
  else if (event == 'D')
    event = 'U';

  if (g_conn < 0) {
    if (!http_open()) return;
    g_synced = false;
  }
  if (!g_synced || now - g_last_sync_ms > kSyncMaxAgeMs) {
    if (!sync_status()) {
      http_reset();
      g_synced = false;
      return;
    }
  }

  char cmd[64];
  if (event == 'M') {
    const int target = g_mute ? 0 : 1;
    snprintf(cmd, sizeof(cmd), "setPlayerCmd:mute:%d", target);
    if (!send_command(cmd, now)) return;
    g_mute = target;
    g_last_sync_ms = monotonic_ms();
    LOG_INFO("ps5vol-net: mute -> %d", target);
    return;
  }

  /* Volume up/down also unmutes, matching the usual TV remote behavior. */
  if (g_mute) {
    if (!send_command("setPlayerCmd:mute:0", now)) return;
    g_mute = 0;
  }
  const int old_vol = g_vol;
  int target = g_vol + (event == 'U' ? g_cfg.step : -g_cfg.step);
  if (target < 0) target = 0;
  if (target > 100) target = 100;
  if (target != g_vol) {
    snprintf(cmd, sizeof(cmd), "setPlayerCmd:vol:%d", target);
    if (!send_command(cmd, now)) return;
    g_vol = target;
  }
  g_last_sync_ms = monotonic_ms();
  LOG_INFO("ps5vol-net: event %c vol %d->%d", event, old_vol, g_vol);
}

int open_udp_on(uint16_t port) {
  int fd = socket(AF_INET, SOCK_DGRAM, 0);
  if (fd < 0) return -1;
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(port);
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (bind(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) < 0) {
    close(fd);
    return -1;
  }
  return fd;
}

void drain_wake_pipe(int fd) {
  if (fd < 0) return;
  char buf[32];
  for (;;) {
    const ssize_t n = read(fd, buf, sizeof(buf));
    if (n > 0) continue;
    if (n < 0 && errno == EINTR) continue;
    break;
  }
}

void *net_worker(void *) {
  int wake_fd = g_wake_read_fd;
  bool warned_config = false;
  ConfigLoadResult last_load_result = ConfigLoadResult::Missing;
  Config initial;
  for (;;) {
    const ConfigLoadResult result = read_config(initial);
    if (result == ConfigLoadResult::Ok) break;
    if (!warned_config || result != last_load_result) {
      LOG_ERROR("ps5vol-net: %s (%s); create/fix it or use the settings page "
                "at http://<PS5-IP>:8085/",
                config_load_problem(result), kConfigPath);
      warned_config = true;
      last_load_result = result;
    }
    sleep(2);
  }
  apply_config(initial);
  LOG_INFO("ps5vol-net: WiiM at %s://%s, volume_step=%d", g_cfg.scheme,
           g_cfg.ip, g_cfg.step);

  int udp = -1;
  while (udp < 0) {
    udp = open_udp_on(kEventPort);
    if (udp < 0) {
      LOG_WARN("ps5vol-net: cannot bind UDP %u errno=%d; retrying", kEventPort,
               errno);
      sleep(2);
    }
  }
  LOG_INFO("ps5vol-net: listening on UDP %u", kEventPort);

  int raw = open_udp_on(kRawPort);
  int64_t next_raw_retry_ms = 0;
  if (raw < 0) {
    LOG_WARN("ps5vol-net: cannot bind raw-input UDP %u errno=%d; "
             "press-to-bind capture is unavailable; retrying",
             kRawPort, errno);
    next_raw_retry_ms = monotonic_ms() + 2000;
  } else {
    LOG_INFO("ps5vol-net: listening for raw buttons on UDP %u", kRawPort);
  }

  (void)http_open(); /* failures are retried by the loop below */

  const auto handle_reload_request = [&]() {
    if (!g_reload_requested.exchange(false, std::memory_order_acq_rel)) return;
    Config next;
    const ConfigLoadResult result = read_config(next);
    if (result == ConfigLoadResult::Ok) {
      const bool endpoint_changed = strcmp(g_cfg.ip, next.ip) != 0 ||
                                    strcmp(g_cfg.scheme, next.scheme) != 0;
      const bool changed =
          !g_cfg_valid || endpoint_changed || g_cfg.step != next.step;
      if (changed) {
        apply_config(next);
        LOG_INFO("ps5vol-net: reloaded config: WiiM at %s://%s, "
                 "volume_step=%d%s",
                 g_cfg.scheme, g_cfg.ip, g_cfg.step,
                 endpoint_changed ? " (reconnecting)" : "");
      }
    } else {
      LOG_WARN("ps5vol-net: config reload rejected (%s); keeping previous "
               "configuration",
               config_load_problem(result));
    }
    publish_state();
  };

  for (;;) {
    handle_reload_request();
    if (udp < 0) {
      udp = open_udp_on(kEventPort);
      if (udp >= 0)
        LOG_INFO("ps5vol-net: listening on UDP %u again", kEventPort);
      else
        log_throttled(monotonic_ms(), "cannot reopen event UDP %u errno=%d",
                      kEventPort, errno);
    }
    if (raw < 0) {
      const int64_t now = monotonic_ms();
      if (now >= next_raw_retry_ms) {
        raw = open_udp_on(kRawPort);
        if (raw >= 0)
          LOG_INFO("ps5vol-net: listening for raw buttons on UDP %u again",
                   kRawPort);
        else {
          log_throttled(now, "raw-input UDP unavailable errno=%d; retrying",
                        errno);
          next_raw_retry_ms = now + 2000;
        }
      }
    }

    const int64_t deadline_now = monotonic_ms();
    const int64_t next_due = g_synced ? g_last_sync_ms + kSyncIdleMs
                                      : g_last_attempt_ms + kSyncMaxAgeMs;
    int timeout_ms = 0;
    if (next_due > deadline_now) {
      const int64_t wait = next_due - deadline_now;
      timeout_ms = wait > 60000 ? 60000 : (int)wait;
    }
    if (wake_fd < 0 && timeout_ms > 200) timeout_ms = 200;

    struct pollfd pfds[3]{};
    pfds[0].fd = udp;
    pfds[0].events = POLLIN;
    nfds_t nfds = 1;
    int raw_idx = -1;
    if (raw >= 0) {
      raw_idx = (int)nfds;
      pfds[raw_idx].fd = raw;
      pfds[raw_idx].events = POLLIN;
      ++nfds;
    }
    int wake_idx = -1;
    if (wake_fd >= 0) {
      wake_idx = (int)nfds;
      pfds[wake_idx].fd = wake_fd;
      pfds[wake_idx].events = POLLIN;
      ++nfds;
    }
    int pr = poll(pfds, nfds, timeout_ms);
    if (pr < 0 && errno == EINTR) continue;
    if (pr < 0) {
      log_throttled(monotonic_ms(), "poll failed errno=%d", errno);
      usleep(200 * 1000);
      continue;
    }
    if (pr > 0 && wake_idx >= 0) {
      const short rev = pfds[wake_idx].revents;
      if (rev & (POLLERR | POLLHUP | POLLNVAL)) {
        log_throttled(monotonic_ms(),
                      "wake pipe error revents=0x%x; using poll fallback",
                      (unsigned)rev);
        pthread_mutex_lock(&g_wake_mu);
        const int write_fd =
            g_wake_write_fd.exchange(-1, std::memory_order_acq_rel);
        g_wake_read_fd = -1;
        if (wake_fd >= 0) close(wake_fd);
        if (write_fd >= 0) close(write_fd);
        wake_fd = -1;
        pthread_mutex_unlock(&g_wake_mu);
      } else if (rev & POLLIN) {
        drain_wake_pipe(wake_fd);
        handle_reload_request();
      }
    }
    if (pr > 0 && (pfds[0].revents & (POLLERR | POLLHUP | POLLNVAL))) {
      log_throttled(monotonic_ms(),
                    "event UDP error revents=0x%x; reopening socket",
                    (unsigned)pfds[0].revents);
      close(udp);
      udp = -1;
    } else if (pr > 0 && (pfds[0].revents & POLLIN)) {
      char buf[16];
      const ssize_t n = recv(udp, buf, sizeof(buf), 0);
      if (n > 0) {
        for (ssize_t i = 0; i < n; ++i) {
          const int64_t event_now = monotonic_ms();
          note_event(buf[i], event_now);
          process_event(buf[i], event_now);
        }
        publish_state();
      }
    }
    if (raw_idx >= 0 && pr > 0) {
      const short rev = pfds[raw_idx].revents;
      if (rev & (POLLERR | POLLHUP | POLLNVAL)) {
        log_throttled(monotonic_ms(),
                      "raw-input UDP error revents=0x%x; reopening socket",
                      (unsigned)rev);
        const int64_t retry_now = monotonic_ms();
        close(raw);
        raw = open_udp_on(kRawPort);
        if (raw < 0) {
          log_throttled(retry_now,
                        "raw-input UDP unavailable errno=%d; retrying", errno);
          next_raw_retry_ms = retry_now + 2000;
        } else {
          LOG_INFO("ps5vol-net: listening for raw buttons on UDP %u again",
                   kRawPort);
        }
      } else if (rev & POLLIN) {
        unsigned char packet[16];
        const ssize_t n = recv(raw, packet, sizeof(packet), 0);
        if (n >= 4) {
          const uint32_t mask = static_cast<uint32_t>(packet[0]) |
                                (static_cast<uint32_t>(packet[1]) << 8) |
                                (static_cast<uint32_t>(packet[2]) << 16) |
                                (static_cast<uint32_t>(packet[3]) << 24);
          const bool tagged = n >= 8;
          uint32_t session = 0;
          if (tagged) {
            session = static_cast<uint32_t>(packet[4]) |
                      (static_cast<uint32_t>(packet[5]) << 8) |
                      (static_cast<uint32_t>(packet[6]) << 16) |
                      (static_cast<uint32_t>(packet[7]) << 24);
          }
          update_raw_buttons(mask, session, tagged, monotonic_ms());
        }
      }
    }

    int64_t now = monotonic_ms();
    if (g_synced && now - g_last_sync_ms >= kSyncIdleMs) {
      if (g_conn >= 0 || http_open()) {
        if (!sync_status()) {
          http_reset();
          g_synced = false;
        }
      } else {
        g_synced = false;
        g_last_attempt_ms = monotonic_ms();
      }
      publish_state();
    } else if (!g_synced && now - g_last_attempt_ms >= kSyncMaxAgeMs) {
      g_last_attempt_ms = now;
      if (g_conn >= 0 || http_open()) {
        if (!sync_status()) {
          http_reset();
          g_synced = false;
        }
      }
      publish_state();
    }
  }
}

} // namespace

int net_bridge_start(void) {
  int wake_pipe[2] = {-1, -1};
  if (pipe(wake_pipe) == 0) {
    for (int fd : wake_pipe) {
      const int flags = fcntl(fd, F_GETFL, 0);
      if (flags >= 0) (void)fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    }
    g_wake_read_fd = wake_pipe[0];
    g_wake_write_fd.store(wake_pipe[1], std::memory_order_release);
  } else {
    LOG_WARN("ps5vol-net: wake pipe failed errno=%d; using poll fallback",
             errno);
  }
  pthread_t thread;
  const int rc = pthread_create(&thread, nullptr, net_worker, nullptr);
  if (rc != 0) {
    LOG_ERROR("ps5vol-net: pthread_create failed rc=%d", rc);
    pthread_mutex_lock(&g_wake_mu);
    g_wake_read_fd = -1;
    g_wake_write_fd.store(-1, std::memory_order_release);
    if (wake_pipe[0] >= 0) close(wake_pipe[0]);
    if (wake_pipe[1] >= 0) close(wake_pipe[1]);
    pthread_mutex_unlock(&g_wake_mu);
    return rc;
  }
  pthread_detach(thread);
  return 0;
}

void net_bridge_get_state(NetBridgeState *out) {
  if (!out) return;
  pthread_mutex_lock(&g_snapshot_mu);
  NetBridgeState state = g_snapshot;
  const int64_t sync_ms = g_snapshot_sync_ms;
  const int64_t event_ms = g_snapshot_event_ms;
  const int64_t error_ms = g_snapshot_error_ms;
  pthread_mutex_unlock(&g_snapshot_mu);
  const int64_t now = monotonic_ms();
  state.last_sync_age_ms =
      (state.synced && sync_ms > 0) ? (long long)(now - sync_ms) : -1;
  state.last_event_age_ms = (state.last_event != 0 && event_ms > 0)
                                ? (long long)(now - event_ms)
                                : -1;
  state.last_error_age_ms = (state.last_error[0] != 0 && error_ms > 0)
                                ? (long long)(now - error_ms)
                                : -1;
  *out = state;
}

void net_bridge_request_reload(void) {
  g_reload_requested.store(true, std::memory_order_release);
  pthread_mutex_lock(&g_wake_mu);
  const int fd = g_wake_write_fd.load(std::memory_order_acquire);
  if (fd >= 0) {
    const char byte = 1;
    const ssize_t ignored = write(fd, &byte, 1);
    (void)ignored; /* EAGAIN just means a wake is already pending */
  }
  pthread_mutex_unlock(&g_wake_mu);
}

void net_bridge_arm_raw_capture(bool start, RawInputState *snapshot) {
  const int64_t now = monotonic_ms();
  pthread_mutex_lock(&g_raw_mu);
  const bool reset = start || g_raw_last_learn_ms == 0 ||
                     now - g_raw_last_learn_ms > kRawCaptureIdleMs;
  if (reset) {
    /* Start each capture session from a clean host-side snapshot and tagged
     * watcher packets; stale packets from the previous session are ignored. */
    g_raw_session_id = ps5vol::next_raw_session_id(g_raw_session_id);
    g_raw_current = 0;
    g_raw_chord_union = 0;
    g_raw_last_chord = 0;
    g_raw_active = false;
    g_raw_start_pending = true;
    g_raw_fallback_logged = false;
    g_raw_control_gave_up_logged = false;
    g_raw_start_attempts = 0;
    g_raw_control_until_ms = now + kRawControlGraceMs;
    g_raw_last_arm_ms = 0;
  }
  const bool control_stopped =
      g_raw_start_pending && now > g_raw_control_until_ms;
  if (control_stopped && !g_raw_control_gave_up_logged) {
    g_raw_control_gave_up_logged = true;
    LOG_INFO("ps5vol-net: raw capture control not acknowledged; accepting "
             "legacy/fallback packets without further control sends");
  }
  const bool need_arm =
      !control_stopped &&
      (g_raw_last_arm_ms == 0 || now - g_raw_last_arm_ms >= kRawArmRefreshMs);
  if (need_arm) {
    if (reset ||
        (g_raw_start_pending && g_raw_start_attempts < kRawStartMaxAttempts)) {
      /* 'S' + session ID resets/forces a fresh watcher snapshot; retry a
       * bounded number of times until a raw packet acknowledges the session,
       * then keep extending the window with 'A' refreshes. */
      ++g_raw_start_attempts;
      char packet[5];
      ps5vol::encode_raw_start_packet(packet, g_raw_session_id);
      (void)send_loopback_packet(kRawControlPort, packet, sizeof(packet));
    } else {
      /* 'A' only extends the capture window. */
      const char token = 'A';
      (void)send_loopback_packet(kRawControlPort, &token, 1);
    }
    /* Keep retries at the arm-refresh cadence even if a send failed, so a
     * closed legacy control port does not cause 10 Hz socket churn. */
    g_raw_last_arm_ms = now;
  }
  g_raw_last_learn_ms = now;
  if (snapshot) {
    snapshot->current_mask = g_raw_current;
    snapshot->chord_mask = g_raw_last_chord;
    snapshot->completed_seq = g_raw_completed_seq;
    snapshot->completed_age_ms =
        (g_raw_completed_seq > 0 && g_raw_completed_ms > 0)
            ? (long long)(monotonic_ms() - g_raw_completed_ms)
            : -1;
  }
  pthread_mutex_unlock(&g_raw_mu);
}

void net_bridge_get_raw_input(RawInputState *out) {
  if (!out) return;
  RawInputState state{};
  int64_t completed_ms = 0;
  pthread_mutex_lock(&g_raw_mu);
  state.current_mask = g_raw_current;
  state.chord_mask = g_raw_last_chord;
  state.completed_seq = g_raw_completed_seq;
  completed_ms = g_raw_completed_ms;
  pthread_mutex_unlock(&g_raw_mu);
  state.completed_age_ms = (state.completed_seq > 0 && completed_ms > 0)
                               ? (long long)(monotonic_ms() - completed_ms)
                               : -1;
  *out = state;
}

bool net_bridge_send_event(char event) {
  if (event != 'U' && event != 'D' && event != 'M') return false;
  return send_loopback_packet(kEventPort, &event, 1);
}
