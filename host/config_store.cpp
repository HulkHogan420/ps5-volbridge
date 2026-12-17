// SPDX-License-Identifier: GPL-3.0-or-later
#include "config_store.hpp"

#include "pin_hash_util.hpp"

#include <onion/log.h>

#include <fcntl.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>

namespace ps5vol::host {

namespace {

constexpr int64_t kConfigCacheMaxAgeMs = 2500;
constexpr int64_t kConfigStatRecheckMs = 500;
constexpr int64_t kPinVerifyCacheMs = 30 * 1000;

int64_t monotonic_ms() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

struct WriteLockGuard {
  explicit WriteLockGuard(pthread_mutex_t *mu) : mu_(mu) {
    pthread_mutex_lock(mu_);
  }
  ~WriteLockGuard() { pthread_mutex_unlock(mu_); }
  pthread_mutex_t *mu_;
};

bool random_pin_salt(uint8_t salt[ps5vol::web::kPinSaltBytes]) {
  const int fd = open("/dev/urandom", O_RDONLY);
  if (fd < 0) return false;
  size_t got = 0;
  while (got < ps5vol::web::kPinSaltBytes) {
    const ssize_t n = read(fd, salt + got, ps5vol::web::kPinSaltBytes - got);
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) break;
    got += static_cast<size_t>(n);
  }
  close(fd);
  return got == ps5vol::web::kPinSaltBytes;
}

} // namespace

std::string config_path() {
#ifdef PS5VOL_HOST_TESTS
  const char *p = getenv("PS5VOL_CONFIG_PATH");
  return (p && *p) ? p : "/tmp/ps5vol-settings-test.ini";
#else
  return "/data/ps5vol/config.ini";
#endif
}

ConfigStore &config_store() {
  static ConfigStore store;
  return store;
}

void ConfigStore::clear_pin_verify_cache() {
  pthread_mutex_lock(&pin_cache_mu_);
  pin_cache_ = PinVerifyCache{};
  pthread_mutex_unlock(&pin_cache_mu_);
}

bool ConfigStore::hash_pin(const std::string &pin, std::string &out) {
  uint8_t salt[ps5vol::web::kPinSaltBytes] = {};
  if (!random_pin_salt(salt)) return false;
  out =
      ps5vol::web::encode_pin_hash(pin, salt, ps5vol::web::kPinHashIterations);
  return true;
}

void ConfigStore::invalidate() {
  pthread_mutex_lock(&cache_mu_);
  cache_.valid = false;
  pthread_mutex_unlock(&cache_mu_);
  clear_pin_verify_cache();
}

ps5vol::web::ConfigReadStatus ConfigStore::load(ps5vol::web::ConfigValues &out,
                                                bool allow_cached_stat) {
  using namespace ps5vol::web;
  out = ConfigValues{};
  const std::string path = config_path();
  const int64_t now = monotonic_ms();

  pthread_mutex_lock(&cache_mu_);
  const bool path_matches = cache_.valid && cache_.path == path;
  if (allow_cached_stat && path_matches &&
      now - cache_.stat_ms < kConfigStatRecheckMs &&
      now - cache_.read_ms < kConfigCacheMaxAgeMs) {
    const ConfigReadStatus status = cache_.status;
    out = cache_.values;
    pthread_mutex_unlock(&cache_mu_);
    return status;
  }

  struct stat st {};
  const bool have_stat = stat(path.c_str(), &st) == 0;
  const bool same_file =
      path_matches && cache_.have_stat == have_stat &&
      (!have_stat ||
       (cache_.dev == st.st_dev && cache_.ino == st.st_ino &&
        cache_.size == st.st_size && cache_.mtime == st.st_mtime &&
        cache_.ctime == st.st_ctime));
  if (same_file && now - cache_.read_ms < kConfigCacheMaxAgeMs) {
    cache_.stat_ms = now;
    const ConfigReadStatus status = cache_.status;
    out = cache_.values;
    pthread_mutex_unlock(&cache_mu_);
    return status;
  }

  std::string text;
  const ConfigReadStatus status = read_config_file(path, text);
  ConfigValues values;
  if (status == ConfigReadStatus::Ok) values = parse_config_text(text);
  cache_.valid = true;
  cache_.path = path;
  cache_.have_stat = have_stat;
  if (have_stat) {
    cache_.dev = st.st_dev;
    cache_.ino = st.st_ino;
    cache_.size = st.st_size;
    cache_.mtime = st.st_mtime;
    cache_.ctime = st.st_ctime;
  }
  cache_.read_ms = now;
  cache_.stat_ms = now;
  cache_.status = status;
  cache_.values = values;
  out = values;
  pthread_mutex_unlock(&cache_mu_);
  return status;
}

bool ConfigStore::write_values(const ps5vol::web::ConfigValues &values) {
  WriteLockGuard guard(&write_mu_);
  return write_values_locked(values);
}

bool ConfigStore::write_values_locked(const ps5vol::web::ConfigValues &values) {
  using namespace ps5vol::web;
  const std::string path = config_path();
  const size_t slash = path.rfind('/');
  const std::string dir =
      (slash != std::string::npos && slash > 0) ? path.substr(0, slash) : ".";
  if (dir != ".") (void)mkdir(dir.c_str(), 0755);

  std::string existing;
  const ConfigReadStatus status = read_config_file(path, existing);
  if (status == ConfigReadStatus::Error || status == ConfigReadStatus::TooLarge)
    return false;
  if (status == ConfigReadStatus::Missing) existing.clear();

  const std::string out = render_config(existing, values);
  if (out.size() > kConfigMaxBytes) return false;

  static std::atomic<unsigned> seq{0};
  char tmp[640] = {};
  int fd = -1;
  for (int attempt = 0; attempt < 4 && fd < 0; ++attempt) {
    snprintf(tmp, sizeof(tmp), "%s.tmp.%d.%u", path.c_str(), (int)getpid(),
             seq.fetch_add(1));
    fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
    if (fd < 0 && errno != EEXIST) return false;
  }
  if (fd < 0) return false;
  (void)fchmod(fd, 0600);
  bool ok = true;
  size_t written = 0;
  while (written < out.size()) {
    const ssize_t w = ::write(fd, out.data() + written, out.size() - written);
    if (w < 0 && errno == EINTR) continue;
    if (w <= 0) {
      ok = false;
      break;
    }
    written += (size_t)w;
  }
  if (ok && fsync(fd) != 0) ok = false;
  if (close(fd) != 0) ok = false;
  if (!ok) {
    unlink(tmp);
    return false;
  }
  if (rename(tmp, path.c_str()) != 0) {
    unlink(tmp);
    return false;
  }
  const int dir_fd = open(dir.c_str(), O_RDONLY);
  if (dir_fd >= 0) {
    (void)fsync(dir_fd);
    close(dir_fd);
  }
  invalidate();
  return true;
}

bool ConfigStore::write(const std::string &ip, int step,
                        const std::string &scheme, const std::string &modifier,
                        const std::string &axis, const std::string &pin_hash,
                        const std::string &output) {
  ps5vol::web::ConfigValues values;
  values.output = output;
  values.wiim_ip = ip;
  values.volume_step = step;
  values.wiim_scheme = scheme;
  values.control_modifier = modifier;
  values.control_axis = axis;
  values.settings_pin_hash = pin_hash;
  return write_values(values);
}

void ConfigStore::migrate_legacy_pin() {
  using namespace ps5vol::web;
  WriteLockGuard guard(&write_mu_);
  const std::string path = config_path();
  std::string text;
  if (read_config_file(path, text) != ConfigReadStatus::Ok) return;
  const ConfigValues parsed = parse_config_text(text);
  if (parsed.settings_pin.empty()) return;
  ConfigValues updated = parsed;
  const bool had_hash = !updated.settings_pin_hash.empty();
  if (!had_hash && !hash_pin(parsed.settings_pin, updated.settings_pin_hash)) {
    LOG_WARN("ps5vol-web: could not hash legacy PIN; keeping it until the "
             "next config save");
    return;
  }
  updated.settings_pin.clear();
  if (!write_values_locked(updated)) {
    LOG_WARN("ps5vol-web: could not remove legacy plaintext PIN");
    return;
  }
  LOG_INFO(had_hash ? "ps5vol-web: removed legacy plaintext PIN entry"
                    : "ps5vol-web: migrated settings PIN to a salted hash");
}

bool ConfigStore::verify_pin(const ps5vol::web::ConfigValues &cfg,
                             const std::string &supplied) {
  using namespace ps5vol::web;
  if (cfg.settings_pin_hash.empty())
    return verify_config_pin(cfg, supplied); /* legacy or no PIN path */
  const int64_t now = monotonic_ms();
  const std::string fingerprint =
      pin_verify_fingerprint(cfg.settings_pin_hash, supplied);
  pthread_mutex_lock(&pin_cache_mu_);
  const bool hit =
      pin_cache_.valid && now < pin_cache_.expires_ms &&
      constant_time_equal(pin_cache_.hash, cfg.settings_pin_hash) &&
      constant_time_equal(pin_cache_.fingerprint, fingerprint);
  pthread_mutex_unlock(&pin_cache_mu_);
  if (hit) return true;
  if (!verify_config_pin(cfg, supplied)) return false;
  pthread_mutex_lock(&pin_cache_mu_);
  pin_cache_.valid = true;
  pin_cache_.hash = cfg.settings_pin_hash;
  pin_cache_.fingerprint = fingerprint;
  pin_cache_.expires_ms = monotonic_ms() + kPinVerifyCacheMs;
  pthread_mutex_unlock(&pin_cache_mu_);
  return true;
}

} // namespace ps5vol::host
