// SPDX-License-Identifier: GPL-3.0-or-later
#include "output_credentials.hpp"

#include "config_util.hpp"
#include "json_value.hpp"

#include <fcntl.h>
#include <pthread.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace ps5vol::host {

namespace {

constexpr size_t kMaxCredentialFileBytes = 16384;

pthread_mutex_t g_credentials_mu = PTHREAD_MUTEX_INITIALIZER;

bool valid_option_key(const std::string &key) {
  if (key.empty() || key.size() > 32) return false;
  for (const unsigned char c : key) {
    const bool ok =
        (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
    if (!ok) return false;
  }
  return true;
}

bool valid_option_value(const std::string &value) {
  if (value.size() > 1024) return false;
  for (const unsigned char c : value) {
    if (c < 0x20 || c > 0x7e) return false;
  }
  return true;
}

bool read_file(const std::string &path, std::string &text, bool &missing) {
  text.clear();
  missing = false;
  const int fd = open(path.c_str(), O_RDONLY | O_NOFOLLOW);
  if (fd < 0) {
    if (errno == ENOENT) {
      missing = true;
      return true;
    }
    return false;
  }
  struct stat st {};
  if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
    close(fd);
    return false;
  }
  char buf[1024];
  for (;;) {
    const ssize_t n = read(fd, buf, sizeof(buf));
    if (n < 0) {
      if (errno == EINTR) continue;
      close(fd);
      return false;
    }
    if (n == 0) break;
    if (text.size() + static_cast<size_t>(n) > kMaxCredentialFileBytes) {
      close(fd);
      return false;
    }
    text.append(buf, static_cast<size_t>(n));
  }
  close(fd);
  return true;
}

using OptionMap = std::map<std::string, std::string>;
using OutputMap = std::map<std::string, OptionMap>;

bool parse_store(const std::string &text, OutputMap &out) {
  out.clear();
  if (text.empty()) return true;
  json::Value root;
  if (!json::parse(text, root, nullptr) || !root.is_object()) return false;
  for (const auto &entry : root.object) {
    if (!ps5vol::web::valid_output_id(entry.first) || !entry.second.is_object())
      return false;
    OptionMap options;
    for (const auto &kv : entry.second.object) {
      if (!valid_option_key(kv.first) || !kv.second.is_string() ||
          !valid_option_value(kv.second.string_value))
        return false;
      options[kv.first] = kv.second.string_value;
    }
    out[entry.first] = options;
  }
  return true;
}

std::string serialize_store(const OutputMap &store) {
  std::string out = "{";
  bool first_out = true;
  for (const auto &entry : store) {
    if (entry.second.empty()) continue;
    if (!first_out) out += ",";
    first_out = false;
    json::append_json_string(entry.first, out);
    out += ":{";
    bool first_key = true;
    for (const auto &kv : entry.second) {
      if (!first_key) out += ",";
      first_key = false;
      json::append_json_string(kv.first, out);
      out += ":";
      json::append_json_string(kv.second, out);
    }
    out += "}";
  }
  out += "}";
  return out;
}

bool write_store(const std::string &path, const OutputMap &store,
                 std::string &error) {
  const size_t slash = path.rfind('/');
  const std::string dir =
      (slash != std::string::npos && slash > 0) ? path.substr(0, slash) : ".";
  if (dir != ".") (void)mkdir(dir.c_str(), 0700);
  const std::string text = serialize_store(store);
  if (text.size() > kMaxCredentialFileBytes) {
    error = "credentials file too large";
    return false;
  }
  static std::atomic<unsigned> seq{0};
  char tmp[640] = {};
  int fd = -1;
  for (int attempt = 0; attempt < 4 && fd < 0; ++attempt) {
    std::snprintf(tmp, sizeof(tmp), "%s.tmp.%d.%u", path.c_str(),
                  static_cast<int>(getpid()), seq.fetch_add(1));
    fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
    if (fd < 0 && errno != EEXIST) {
      error = "could not create credentials file";
      return false;
    }
  }
  if (fd < 0) {
    error = "could not create credentials file";
    return false;
  }
  bool ok = true;
  size_t written = 0;
  while (written < text.size()) {
    const ssize_t w = ::write(fd, text.data() + written, text.size() - written);
    if (w < 0 && errno == EINTR) continue;
    if (w <= 0) {
      ok = false;
      break;
    }
    written += static_cast<size_t>(w);
  }
  if (ok && fsync(fd) != 0) ok = false;
  if (close(fd) != 0) ok = false;
  if (!ok || rename(tmp, path.c_str()) != 0) {
    unlink(tmp);
    error = "could not write credentials file";
    return false;
  }
  const int dir_fd = open(dir.c_str(), O_RDONLY);
  if (dir_fd >= 0) {
    (void)fsync(dir_fd);
    close(dir_fd);
  }
  return true;
}

} // namespace

std::string output_credentials_path() {
#ifdef PS5VOL_HOST_TESTS
  const char *p = getenv("PS5VOL_CREDENTIALS_PATH");
  return (p && *p) ? p : "/tmp/ps5vol-credentials-test.json";
#else
  return "/data/ps5vol/output-credentials.json";
#endif
}

bool load_output_options(const std::string &output_id,
                         std::map<std::string, std::string> &out) {
  out.clear();
  pthread_mutex_lock(&g_credentials_mu);
  const std::string path = output_credentials_path();
  std::string text;
  bool missing = false;
  OutputMap store;
  const bool ok = read_file(path, text, missing) && parse_store(text, store);
  if (ok) {
    const auto it = store.find(output_id);
    if (it != store.end()) out = it->second;
  }
  pthread_mutex_unlock(&g_credentials_mu);
  return ok;
}

bool load_output_credentials(const std::string &output_id,
                             std::map<std::string, std::string> &out) {
  return load_output_options(output_id, out);
}

bool save_output_options(const std::string &output_id,
                         const std::map<std::string, std::string> &options,
                         std::string &error) {
  error.clear();
  if (!ps5vol::web::valid_output_id(output_id)) {
    error = "invalid output id";
    return false;
  }
  for (const auto &kv : options) {
    if (!valid_option_key(kv.first) || !valid_option_value(kv.second)) {
      error = "invalid credential field";
      return false;
    }
  }
  pthread_mutex_lock(&g_credentials_mu);
  const std::string path = output_credentials_path();
  std::string text;
  bool missing = false;
  OutputMap store;
  if (!read_file(path, text, missing) || !parse_store(text, store)) {
    pthread_mutex_unlock(&g_credentials_mu);
    error = "could not read credentials file";
    return false;
  }
  if (options.empty())
    store.erase(output_id);
  else
    store[output_id] = options;
  const bool ok = write_store(path, store, error);
  pthread_mutex_unlock(&g_credentials_mu);
  return ok;
}

bool clear_output_options(const std::string &output_id, std::string &error) {
  return save_output_options(output_id, {}, error);
}

} // namespace ps5vol::host
