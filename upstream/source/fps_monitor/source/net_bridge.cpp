/* WiiM Amp Pro volume bridge worker.
 *
 * Listens for UDP events from the SceShellUI watcher on loopback and applies
 * them through the WiiM local HTTPS API. The WiiM uses a self-signed
 * certificate, so the template installs an accept-all SSL callback (same
 * approach as ps5-payload-dev/elfldr). All requests go to the configured
 * LAN address of the WiiM; nothing is exposed to other hosts.
 *
 * Configuration: /data/ps5vol/config.ini
 *   wiim_ip=192.168.1.50
 *   volume_step=1
 *
 * Event tokens from the watcher: 'U' = positive AnalogRightY (stick down),
 * 'D' = negative AnalogRightY (stick up), 'M' = toggle mute. The host maps
 * 'D' to volume-up and 'U' to volume-down.
 */
#include "net_bridge.hpp"

#include <onion/log.h>

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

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
constexpr int kDefaultVolumeStep = 1;
constexpr int64_t kSyncIdleMs = 1000;
constexpr int64_t kSyncMaxAgeMs = 1500;
constexpr int64_t kErrorLogEveryMs = 10000;

int64_t monotonic_ms() {
  struct timespec ts {};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

void log_throttled(int64_t now, const char *fmt, ...) {
  static int64_t last_log = 0;
  if (last_log != 0 && now - last_log < kErrorLogEveryMs)
    return;
  last_log = now;
  char buf[512];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  LOG_WARN("ps5vol-net: %s", buf);
}

int g_net_mem = -1;
int g_ssl_ctx = -1;
int g_http_ctx = -1;
int g_tmpl = -1;
int g_conn = -1;
bool g_inited = false;

int g_vol = -1;
int g_mute = -1;
int64_t g_last_sync_ms = 0;
int64_t g_last_attempt_ms = 0;
bool g_synced = false;

char g_wiim_ip[64] = {};
int g_volume_step = kDefaultVolumeStep;

char *trim(char *s) {
  while (*s == ' ' || *s == '\t')
    ++s;
  char *end = s + strlen(s);
  while (end > s && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r' ||
                     end[-1] == '\n'))
    *--end = 0;
  return s;
}

/* Reads wiim_ip and volume_step from config.ini. Returns true only when a
 * syntactically valid IPv4 address was found. The file is read once at
 * worker start; changing it requires restarting the payload. */
bool load_config() {
  g_wiim_ip[0] = 0;
  g_volume_step = kDefaultVolumeStep;

  const int fd = open(kConfigPath, O_RDONLY);
  if (fd < 0)
    return false;
  char buf[2048];
  const ssize_t n = read(fd, buf, sizeof(buf) - 1);
  close(fd);
  if (n <= 0)
    return false;
  buf[n] = 0;

  char *save = nullptr;
  for (char *line = strtok_r(buf, "\n", &save); line;
       line = strtok_r(nullptr, "\n", &save)) {
    char *text = trim(line);
    if (*text == 0 || *text == '#' || *text == ';')
      continue;
    char *eq = strchr(text, '=');
    if (!eq)
      continue;
    *eq = 0;
    char *key = trim(text);
    char *value = trim(eq + 1);
    if (strcmp(key, "wiim_ip") == 0) {
      snprintf(g_wiim_ip, sizeof(g_wiim_ip), "%s", value);
    } else if (strcmp(key, "volume_step") == 0 || strcmp(key, "step") == 0) {
      char *end = nullptr;
      const long step = strtol(value, &end, 10);
      if (end != value && *trim(end) == 0 && step >= 1 && step <= 20)
        g_volume_step = (int)step;
    }
  }

  in_addr addr {};
  if (inet_pton(AF_INET, g_wiim_ip, &addr) != 1) {
    g_wiim_ip[0] = 0;
    return false;
  }
  return true;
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

  if (!g_inited) {
    if ((rc = sceNetInit()) != 0) {
      log_throttled(monotonic_ms(), "sceNetInit rc=%d (0x%x)", rc, (unsigned)rc);
      return false;
    }
    if ((g_net_mem = sceNetPoolCreate("ps5vol", 32 * 1024, 0)) < 0) {
      log_throttled(monotonic_ms(), "sceNetPoolCreate rc=%d (0x%x)", g_net_mem,
                    (unsigned)g_net_mem);
      return false;
    }
    if ((g_ssl_ctx = sceSslInit(256 * 1024)) < 0) {
      log_throttled(monotonic_ms(), "sceSslInit rc=%d (0x%x)", g_ssl_ctx,
                    (unsigned)g_ssl_ctx);
      return false;
    }
    g_inited = true;
  }

  if ((g_http_ctx = sceHttpInit(g_net_mem, g_ssl_ctx, 256 * 1024)) < 0) {
    log_throttled(monotonic_ms(), "sceHttpInit rc=%d (0x%x)", g_http_ctx,
                  (unsigned)g_http_ctx);
    g_http_ctx = -1;
    return false;
  }
  if ((g_tmpl = sceHttpCreateTemplate(g_http_ctx, "ps5vol/1.0", 2, 1)) < 0) {
    log_throttled(monotonic_ms(), "sceHttpCreateTemplate rc=%d (0x%x)", g_tmpl,
                  (unsigned)g_tmpl);
    g_tmpl = -1;
    http_reset();
    return false;
  }
  (void)sceHttpSetResponseHeaderMaxSize(g_tmpl, 0x2000);
  if ((rc = sceHttpsSetSslCallback(g_tmpl, reinterpret_cast<void *>(ssl_accept_all),
                                   nullptr)) < 0) {
    log_throttled(monotonic_ms(), "sceHttpsSetSslCallback rc=%d (0x%x)", rc,
                  (unsigned)rc);
    http_reset();
    return false;
  }
  char status_url[192];
  snprintf(status_url, sizeof(status_url),
           "https://%s/httpapi.asp?command=getPlayerStatus", g_wiim_ip);
  if ((g_conn = sceHttpCreateConnectionWithURL(g_tmpl, status_url, 0)) < 0) {
    log_throttled(monotonic_ms(), "sceHttpCreateConnectionWithURL rc=%d (0x%x)",
                  g_conn, (unsigned)g_conn);
    g_conn = -1;
    http_reset();
    return false;
  }
  LOG_INFO("ps5vol-net: HTTP ready for %s (volume_step=%d)", g_wiim_ip,
           g_volume_step);
  return true;
}

/* GET a WiiM command. Returns true only for HTTP 2xx. */
bool do_get(const char *command, char *body, size_t body_size, long *out_ms) {
  char url[512];
  int rc, status = -1;
  int req;
  size_t used = 0;
  struct timespec t0 {}, t1 {};
  const int64_t now = monotonic_ms();

  snprintf(url, sizeof(url), "https://%s/httpapi.asp?command=%s", g_wiim_ip,
           command);
  req = sceHttpCreateRequestWithURL(g_conn, 0, url, 0);
  if (req < 0) {
    log_throttled(now, "create request rc=%d (0x%x)", req, (unsigned)req);
    return false;
  }
  clock_gettime(CLOCK_MONOTONIC, &t0);
  rc = sceHttpSendRequest(req, nullptr, 0);
  if (rc < 0) {
    log_throttled(now, "send %s rc=%d (0x%x)", command, rc, (unsigned)rc);
    sceHttpDeleteRequest(req);
    return false;
  }
  rc = sceHttpGetStatusCode(req, &status);
  if (rc < 0) {
    log_throttled(now, "status %s rc=%d (0x%x)", command, rc, (unsigned)rc);
    sceHttpDeleteRequest(req);
    return false;
  }
  for (;;) {
    rc = sceHttpReadData(req, body + used, body_size - used - 1);
    if (rc < 0) {
      log_throttled(now, "read %s rc=%d (0x%x)", command, rc, (unsigned)rc);
      sceHttpDeleteRequest(req);
      return false;
    }
    if (rc == 0 || used >= body_size - 1)
      break;
    used += (size_t)rc;
  }
  body[used] = 0;
  clock_gettime(CLOCK_MONOTONIC, &t1);
  if (out_ms)
    *out_ms = (t1.tv_sec - t0.tv_sec) * 1000L +
              (t1.tv_nsec - t0.tv_nsec) / 1000000L;
  sceHttpDeleteRequest(req);
  if (status < 200 || status >= 300) {
    log_throttled(now, "HTTP %d for %s body=%.80s", status, command, body);
    return false;
  }
  return true;
}

int parse_int_field(const char *json, const char *name, int fallback) {
  char key[64];
  snprintf(key, sizeof(key), "\"%s\":\"", name);
  const char *p = strstr(json, key);
  if (!p)
    return fallback;
  return atoi(p + strlen(key));
}

bool sync_status(int64_t now) {
  char body[1024];
  long ms = 0;
  g_last_attempt_ms = now;
  if (!do_get("getPlayerStatus", body, sizeof(body), &ms))
    return false;
  const int vol = parse_int_field(body, "vol", -1);
  const int mute = parse_int_field(body, "mute", -1);
  if (vol < 0 || vol > 100 || (mute != 0 && mute != 1)) {
    log_throttled(now, "unexpected getPlayerStatus: %.160s", body);
    return false;
  }
  if (!g_synced) {
    LOG_INFO("ps5vol-net: initial state vol=%d mute=%d (%ld ms)", vol, mute, ms);
  } else if (vol != g_vol || mute != g_mute) {
    LOG_INFO("ps5vol-net: synced external change vol %d->%d mute %d->%d", g_vol,
             vol, g_mute, mute);
  }
  g_vol = vol;
  g_mute = mute;
  g_last_sync_ms = now;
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
    http_reset();
    g_synced = false;
    return false;
  }
  return true;
}

void process_event(char event, int64_t now) {
  if (event != 'U' && event != 'D' && event != 'M')
    return;

  /* The watcher labels positive GamePadData.AnalogRightY as 'U'. Verified on
   * the console: positive Y is stick-DOWN. So its 'D' token (negative Y,
   * stick up) is volume-up, and its 'U' token (stick down) is volume-down. */
  if (event == 'U')
    event = 'D';
  else if (event == 'D')
    event = 'U';

  if (!g_conn) {
    if (!http_open())
      return;
    g_synced = false;
  }
  if (!g_synced || now - g_last_sync_ms > kSyncMaxAgeMs) {
    if (!sync_status(now)) {
      http_reset();
      g_synced = false;
      return;
    }
  }

  char cmd[64];
  if (event == 'M') {
    const int target = g_mute ? 0 : 1;
    snprintf(cmd, sizeof(cmd), "setPlayerCmd:mute:%d", target);
    if (!send_command(cmd, now))
      return;
    g_mute = target;
    g_last_sync_ms = now;
    LOG_INFO("ps5vol-net: mute -> %d", target);
    return;
  }

  /* Volume up/down also unmutes, matching the usual TV remote behavior. */
  if (g_mute) {
    if (!send_command("setPlayerCmd:mute:0", now))
      return;
    g_mute = 0;
  }
  const int old_vol = g_vol;
  int target = g_vol + (event == 'U' ? g_volume_step : -g_volume_step);
  if (target < 0)
    target = 0;
  if (target > 100)
    target = 100;
  if (target != g_vol) {
    snprintf(cmd, sizeof(cmd), "setPlayerCmd:vol:%d", target);
    if (!send_command(cmd, now))
      return;
    g_vol = target;
  }
  g_last_sync_ms = now;
  LOG_INFO("ps5vol-net: event %c vol %d->%d", event, old_vol, g_vol);
}

int open_udp() {
  int fd = socket(AF_INET, SOCK_DGRAM, 0);
  if (fd < 0)
    return -1;
  sockaddr_in addr {};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(kEventPort);
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (bind(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) < 0) {
    close(fd);
    return -1;
  }
  return fd;
}

void *net_worker(void *) {
  bool warned_config = false;
  while (!load_config()) {
    if (!warned_config) {
      LOG_ERROR("ps5vol-net: no valid wiim_ip in %s; create the file, then "
                "restart this payload",
                kConfigPath);
      warned_config = true;
    }
    sleep(2);
  }
  LOG_INFO("ps5vol-net: WiiM at %s, volume_step=%d", g_wiim_ip, g_volume_step);

  int udp = -1;
  while (udp < 0) {
    udp = open_udp();
    if (udp < 0) {
      LOG_WARN("ps5vol-net: cannot bind UDP %u errno=%d; retrying", kEventPort,
               errno);
      sleep(2);
    }
  }
  LOG_INFO("ps5vol-net: listening on UDP %u", kEventPort);

  (void)http_open(); /* failures are retried by the loop below */

  for (;;) {
    struct pollfd pfd {};
    pfd.fd = udp;
    pfd.events = POLLIN;
    const int pr = poll(&pfd, 1, 1000);
    int64_t now = monotonic_ms();
    if (pr > 0 && (pfd.revents & POLLIN)) {
      char buf[16];
      const ssize_t n = recv(udp, buf, sizeof(buf), 0);
      if (n > 0) {
        for (ssize_t i = 0; i < n; ++i)
          process_event(buf[i], monotonic_ms());
        continue; /* idle sync can wait for the next loop */
      }
    }

    now = monotonic_ms();
    if (g_synced && now - g_last_sync_ms >= kSyncIdleMs) {
      if (g_conn || http_open()) {
        if (!sync_status(now)) {
          http_reset();
          g_synced = false;
        }
      }
    } else if (!g_synced && now - g_last_attempt_ms >= kSyncMaxAgeMs) {
      if (g_conn || http_open()) {
        if (!sync_status(now)) {
          http_reset();
          g_synced = false;
        }
      }
    }
  }
}

} // namespace

int net_bridge_start(void) {
  pthread_t thread;
  const int rc = pthread_create(&thread, nullptr, net_worker, nullptr);
  if (rc != 0) {
    LOG_ERROR("ps5vol-net: pthread_create failed rc=%d", rc);
    return rc;
  }
  pthread_detach(thread);
  return 0;
}
