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
#include "config_store.hpp"
#include "config_util.hpp"
#include "loopback_protocol.hpp"
#include "output_credentials.hpp"
#include "outputs/output_config.hpp"
#include "outputs/output_registry.hpp"
#include "outputs/profile_factory.hpp"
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
#include <memory>

namespace {

constexpr uint16_t kEventPort = ps5vol::loopback::kEventPort;
constexpr uint16_t kRawPort = ps5vol::loopback::kRawPort;
constexpr uint16_t kRawControlPort = ps5vol::loopback::kRawControlPort;
constexpr int64_t kRawCaptureIdleMs = 2500;
constexpr int64_t kRawArmRefreshMs = 500;
constexpr int kRawStartMaxAttempts = 4;
/* Stop control-port traffic after this long without a matching session
 * acknowledgement, while still accepting legacy/session-0 raw packets. */
constexpr int64_t kRawControlGraceMs = 4000;
constexpr uint32_t kRawSupportedMask = ps5vol::kSupportedMask;
constexpr int64_t kSyncIdleMs = 1000;
constexpr int64_t kSyncMaxAgeMs = 1500;
constexpr int64_t kErrorLogEveryMs = 10000;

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

using Config = ps5vol::host::OutputConfig;

enum class ConfigLoadResult {
  Ok,
  Missing,
  Error,
  TooLarge,
  InvalidIp,
  UnknownOutput
};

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
  case ConfigLoadResult::UnknownOutput:
    return "unknown output backend";
  }
  return "unknown config error";
}

std::unique_ptr<ps5vol::host::OutputBackend> g_output;
uint64_t g_output_generation = 0;
int g_last_event = 0;
int64_t g_last_event_ms = 0;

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

/* Status-only custom output probe, executed on the network worker thread so
 * all sceHttp calls stay on the thread that created the shared context. */
pthread_mutex_t g_probe_mu = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t g_probe_cv = PTHREAD_COND_INITIALIZER;
uint64_t g_probe_next_id = 0;
uint64_t g_probe_active_id = 0;  /* outstanding probe, including abandoned */
uint64_t g_probe_pending_id = 0; /* queued for the worker, not claimed yet */
uint64_t g_probe_running_id = 0; /* claimed by the worker */
uint64_t g_probe_done_id = 0;
uint64_t g_probe_abandoned_id = 0;
ps5vol::host::OutputProfile g_probe_profile;
ps5vol::host::OutputConfig g_probe_cfg;
NetBridgeProbeResult g_probe_result;

/* Pairing handshake, also marshalled onto the network worker thread because
 * Vizio uses sceHttp and TV adapters use the shared TLS path. */
pthread_mutex_t g_pair_mu = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t g_pair_cv = PTHREAD_COND_INITIALIZER;
uint64_t g_pair_next_id = 0;
uint64_t g_pair_active_id = 0;
uint64_t g_pair_pending_id = 0;
uint64_t g_pair_running_id = 0;
uint64_t g_pair_done_id = 0;
uint64_t g_pair_abandoned_id = 0;
std::string g_pair_id;
std::string g_pair_ip;
std::string g_pair_pin;
NetBridgePairResult g_pair_result;

void wake_worker() {
  pthread_mutex_lock(&g_wake_mu);
  const int fd = g_wake_write_fd.load(std::memory_order_acquire);
  if (fd >= 0) {
    const char byte = 1;
    const ssize_t ignored = write(fd, &byte, 1);
    (void)ignored; /* EAGAIN just means a wake is already pending */
  }
  pthread_mutex_unlock(&g_wake_mu);
}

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
  std::string state_error;
  int64_t sync_ms = 0;
  int64_t error_ms = 0;
  if (g_output) {
    const auto &cfg = g_output->config();
    snprintf(next.wiim_ip, sizeof(next.wiim_ip), "%s", cfg.ip.c_str());
    snprintf(next.wiim_scheme, sizeof(next.wiim_scheme), "%s",
             cfg.scheme.c_str());
    next.volume_step = cfg.step;
    const ps5vol::host::OutputState state = g_output->state();
    next.volume = state.volume;
    next.mute = state.mute;
    next.synced = state.synced;
    state_error = state.last_error;
    sync_ms = state.last_sync_ms;
    error_ms = state.last_error_ms;
  }
  next.last_event = g_last_event;
  snprintf(next.last_error, sizeof(next.last_error), "%s", state_error.c_str());
  pthread_mutex_lock(&g_snapshot_mu);
  g_snapshot = next;
  g_snapshot_sync_ms = sync_ms;
  g_snapshot_event_ms = g_last_event_ms;
  g_snapshot_error_ms = error_ms;
  pthread_mutex_unlock(&g_snapshot_mu);
}

void apply_config(const Config &next) {
  const uint64_t generation = ps5vol::host::output_registry().generation();
  if (!g_output || g_output->id() != next.id ||
      g_output_generation != generation) {
    auto created = ps5vol::host::output_registry().create(next.id);
    if (!created) return;
    g_output = std::move(created);
    g_output_generation = generation;
  }
  (void)g_output->configure(next);
  publish_state();
}

/* Reads the active output and connection settings from config.ini into out.
 * Does not touch the active configuration; reports why the file was rejected
 * so startup/reload logs can distinguish missing, unreadable, oversize,
 * invalid-IP and unknown-output configs. */
ConfigLoadResult read_config(Config &out) {
  out = Config{};

  std::string text;
  const ps5vol::web::ConfigReadStatus status =
      ps5vol::web::read_config_file(ps5vol::host::config_path(), text);
  if (status == ps5vol::web::ConfigReadStatus::Missing)
    return ConfigLoadResult::Missing;
  if (status == ps5vol::web::ConfigReadStatus::Error)
    return ConfigLoadResult::Error;
  if (status == ps5vol::web::ConfigReadStatus::TooLarge)
    return ConfigLoadResult::TooLarge;
  const ps5vol::web::ConfigValues values = ps5vol::web::parse_config_text(text);
  if (!ps5vol::web::valid_unicast_ipv4(values.wiim_ip))
    return ConfigLoadResult::InvalidIp;
  out = ps5vol::host::output_config_from_values(values);
  if (!ps5vol::host::output_registry().has(out.id))
    return ConfigLoadResult::UnknownOutput;
  std::map<std::string, std::string> options;
  (void)ps5vol::host::load_output_options(out.id, options);
  out.options = std::move(options);
  return ConfigLoadResult::Ok;
}

void apply_output_event(char token, int64_t now) {
  if (!g_output) return;
  if (token == ps5vol::loopback::kTokenVolumeUp)
    g_output->volume_up(now);
  else if (token == ps5vol::loopback::kTokenVolumeDown)
    g_output->volume_down(now);
  else if (token == ps5vol::loopback::kTokenMute)
    g_output->toggle_mute(now);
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

void process_probe_request() {
  ps5vol::host::OutputProfile profile;
  ps5vol::host::OutputConfig cfg;
  uint64_t id = 0;
  pthread_mutex_lock(&g_probe_mu);
  if (g_probe_pending_id == 0) {
    pthread_mutex_unlock(&g_probe_mu);
    return;
  }
  id = g_probe_pending_id;
  g_probe_pending_id = 0;
  g_probe_running_id = id;
  profile = g_probe_profile;
  cfg = g_probe_cfg;
  pthread_mutex_unlock(&g_probe_mu);

  NetBridgeProbeResult result;
  auto backend = ps5vol::host::create_platform_http_profile_output(profile);
  if (!backend) {
    result.error = "could not create output";
  } else {
    (void)backend->configure(cfg);
    if (!backend->open()) {
      result.error = "could not open output";
    } else if (!backend->sync()) {
      const ps5vol::host::OutputState state = backend->state();
      result.error =
          state.last_error.empty() ? "probe failed" : state.last_error;
    } else {
      const ps5vol::host::OutputState state = backend->state();
      result.ok = true;
      result.volume = state.volume;
      result.mute = state.mute;
    }
  }

  pthread_mutex_lock(&g_probe_mu);
  g_probe_running_id = 0;
  g_probe_result = result;
  g_probe_done_id = id;
  if (g_probe_abandoned_id == id) {
    g_probe_abandoned_id = 0;
    g_probe_active_id = 0;
    g_probe_done_id = 0;
  }
  pthread_cond_broadcast(&g_probe_cv);
  pthread_mutex_unlock(&g_probe_mu);
}

void process_pair_request() {
  std::string id;
  std::string ip;
  std::string pin;
  uint64_t job_id = 0;
  pthread_mutex_lock(&g_pair_mu);
  if (g_pair_pending_id == 0) {
    pthread_mutex_unlock(&g_pair_mu);
    return;
  }
  job_id = g_pair_pending_id;
  g_pair_pending_id = 0;
  g_pair_running_id = job_id;
  id = g_pair_id;
  ip = g_pair_ip;
  pin = g_pair_pin;
  pthread_mutex_unlock(&g_pair_mu);

  NetBridgePairResult result;
  auto backend = ps5vol::host::output_registry().create(id);
  if (!backend) {
    result.error = "output not found";
  } else {
    Config cfg;
    cfg.id = id;
    cfg.ip = ip;
    cfg.scheme.clear();
    cfg.port = 0;
    (void)backend->configure(cfg);
    if (!backend->pairing_supported()) {
      result.error = "pairing is not supported by this output";
    } else if (!backend->pair(pin, result.credentials, result.error)) {
      if (backend->pair_needs_pin() && pin.empty()) {
        result.need_pin = true;
        result.error.clear();
      } else if (result.error.empty()) {
        result.error = "pairing failed";
      }
    } else {
      result.ok = true;
      result.message = "paired";
    }
  }

  pthread_mutex_lock(&g_pair_mu);
  g_pair_running_id = 0;
  g_pair_result = std::move(result);
  g_pair_done_id = job_id;
  if (g_pair_abandoned_id == job_id) {
    g_pair_abandoned_id = 0;
    g_pair_active_id = 0;
    g_pair_done_id = 0;
  }
  pthread_cond_broadcast(&g_pair_cv);
  pthread_mutex_unlock(&g_pair_mu);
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
                config_load_problem(result),
                ps5vol::host::config_path().c_str());
      warned_config = true;
      last_load_result = result;
    }
    sleep(2);
  }
  apply_config(initial);
  if (g_output)
    LOG_INFO("ps5vol-net: %s at %s://%s, volume_step=%d",
             g_output->display_name().c_str(),
             g_output->config().scheme.c_str(), g_output->config().ip.c_str(),
             g_output->config().step);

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

  if (g_output)
    (void)g_output->open(); /* failures are retried by the loop below */

  const auto handle_reload_request = [&]() {
    if (!g_reload_requested.exchange(false, std::memory_order_acq_rel)) return;
    Config next;
    const ConfigLoadResult result = read_config(next);
    if (result == ConfigLoadResult::Ok) {
      const bool output_changed =
          g_output &&
          (g_output->id() != next.id ||
           g_output_generation != ps5vol::host::output_registry().generation());
      const bool endpoint_changed =
          !g_output || output_changed ||
          ps5vol::host::output_config_differs(g_output->config(), next);
      if (endpoint_changed) {
        apply_config(next);
        if (g_output)
          LOG_INFO("ps5vol-net: reloaded config: %s at %s://%s, "
                   "volume_step=%d%s",
                   g_output->display_name().c_str(),
                   g_output->config().scheme.c_str(),
                   g_output->config().ip.c_str(), g_output->config().step,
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
    process_probe_request();
    process_pair_request();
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
    int64_t next_due = deadline_now + 1000;
    if (g_output) {
      const ps5vol::host::OutputState state = g_output->state();
      next_due = state.synced ? state.last_sync_ms + kSyncIdleMs
                              : state.last_attempt_ms + kSyncMaxAgeMs;
    }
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
        process_probe_request();
        process_pair_request();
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
        bool applied = false;
        for (ssize_t i = 0; i < n; ++i) {
          const char token = buf[i];
          if (token != ps5vol::loopback::kTokenVolumeUp &&
              token != ps5vol::loopback::kTokenVolumeDown &&
              token != ps5vol::loopback::kTokenMute)
            continue;
          const int64_t event_now = monotonic_ms();
          note_event(token, event_now);
          apply_output_event(token, event_now);
          applied = true;
        }
        if (applied) publish_state();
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
        if (n >= ps5vol::loopback::kRawLegacyPacketBytes) {
          const uint32_t mask = static_cast<uint32_t>(packet[0]) |
                                (static_cast<uint32_t>(packet[1]) << 8) |
                                (static_cast<uint32_t>(packet[2]) << 16) |
                                (static_cast<uint32_t>(packet[3]) << 24);
          const bool tagged = n >= ps5vol::loopback::kRawPacketBytes;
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
    if (g_output) {
      const ps5vol::host::OutputState state = g_output->state();
      if (state.synced && now - state.last_sync_ms >= kSyncIdleMs) {
        if (g_output->is_open() || g_output->open())
          g_output->sync();
        else
          g_output->mark_unsynced(monotonic_ms());
        publish_state();
      } else if (!state.synced &&
                 now - state.last_attempt_ms >= kSyncMaxAgeMs) {
        g_output->note_attempt(now);
        if (g_output->is_open() || g_output->open()) g_output->sync();
        publish_state();
      }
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
  wake_worker();
}

bool net_bridge_probe_output(const ps5vol::host::OutputProfile &profile,
                             const ps5vol::host::OutputConfig &cfg,
                             NetBridgeProbeResult *out) {
  if (!out) return false;
  *out = NetBridgeProbeResult{};

  pthread_mutex_lock(&g_probe_mu);
  if (g_probe_active_id != 0) {
    pthread_mutex_unlock(&g_probe_mu);
    out->error = "another output probe is in progress";
    return false;
  }
  const uint64_t id = ++g_probe_next_id;
  g_probe_active_id = id;
  g_probe_pending_id = id;
  g_probe_done_id = 0;
  g_probe_abandoned_id = 0;
  g_probe_profile = profile;
  g_probe_cfg = cfg;
  g_probe_result = NetBridgeProbeResult{};
  pthread_mutex_unlock(&g_probe_mu);
  wake_worker();

  struct timespec deadline {};
  clock_gettime(CLOCK_REALTIME, &deadline);
  deadline.tv_sec += 4;
  deadline.tv_nsec += 500 * 1000 * 1000;
  if (deadline.tv_nsec >= 1000000000) {
    deadline.tv_sec += 1;
    deadline.tv_nsec -= 1000000000;
  }

  pthread_mutex_lock(&g_probe_mu);
  while (g_probe_done_id != id) {
    const int rc = pthread_cond_timedwait(&g_probe_cv, &g_probe_mu, &deadline);
    if (rc == ETIMEDOUT) break;
  }
  const bool completed = g_probe_done_id == id;
  if (completed) {
    *out = g_probe_result;
    g_probe_done_id = 0;
    g_probe_active_id = 0;
    g_probe_abandoned_id = 0;
  } else {
    out->error = "output probe timed out";
    g_probe_abandoned_id = id;
    /* If the worker never picked the request up (for example the network
       thread failed to start or is stuck before its poll loop), cancel the
       pending slot so later probes are not locked out forever. If the worker
       is already running it, leave the slot owned until completion clears
       it. */
    if (g_probe_pending_id == id && g_probe_running_id == 0) {
      g_probe_pending_id = 0;
      g_probe_abandoned_id = 0;
      g_probe_active_id = 0;
    }
  }
  pthread_mutex_unlock(&g_probe_mu);
  return completed && out->ok;
}

bool net_bridge_pair_output(const std::string &id, const std::string &ip,
                            const std::string &pin, NetBridgePairResult *out) {
  if (!out) return false;
  *out = NetBridgePairResult{};

  pthread_mutex_lock(&g_pair_mu);
  if (g_pair_active_id != 0) {
    pthread_mutex_unlock(&g_pair_mu);
    out->error = "another output pairing is in progress";
    return false;
  }
  const uint64_t job_id = ++g_pair_next_id;
  g_pair_active_id = job_id;
  g_pair_pending_id = job_id;
  g_pair_done_id = 0;
  g_pair_abandoned_id = 0;
  g_pair_id = id;
  g_pair_ip = ip;
  g_pair_pin = pin;
  g_pair_result = NetBridgePairResult{};
  pthread_mutex_unlock(&g_pair_mu);
  wake_worker();

  struct timespec deadline {};
  clock_gettime(CLOCK_REALTIME, &deadline);
  deadline.tv_sec += 8;

  pthread_mutex_lock(&g_pair_mu);
  while (g_pair_done_id != job_id) {
    const int rc = pthread_cond_timedwait(&g_pair_cv, &g_pair_mu, &deadline);
    if (rc == ETIMEDOUT) break;
  }
  const bool completed = g_pair_done_id == job_id;
  if (completed) {
    *out = g_pair_result;
    g_pair_done_id = 0;
    g_pair_active_id = 0;
    g_pair_abandoned_id = 0;
  } else {
    out->error = "output pairing timed out";
    g_pair_abandoned_id = job_id;
    if (g_pair_pending_id == job_id && g_pair_running_id == 0) {
      g_pair_pending_id = 0;
      g_pair_abandoned_id = 0;
      g_pair_active_id = 0;
    }
  }
  pthread_mutex_unlock(&g_pair_mu);
  return completed && out->ok;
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
      const char token = ps5vol::loopback::kControlRefresh;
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
  if (event != ps5vol::loopback::kTokenVolumeDown &&
      event != ps5vol::loopback::kTokenVolumeUp &&
      event != ps5vol::loopback::kTokenMute)
    return false;
  return send_loopback_packet(kEventPort, &event, 1);
}
