// SPDX-License-Identifier: GPL-3.0-or-later
#include "outputs/profile_store.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <string>

namespace ps5vol::host {

std::string output_profiles_dir() {
  const char *env = getenv("PS5VOL_OUTPUTS_DIR");
  if (env && *env) return env;
  return "/data/ps5vol/outputs";
}

bool load_output_profile_file(const std::string &path, OutputProfile &out,
                              std::string &error) {
  error.clear();
  const int fd = open(path.c_str(), O_RDONLY);
  if (fd < 0) {
    error = "could not open profile";
    return false;
  }
  struct stat st {};
  if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
    close(fd);
    error = "could not read profile";
    return false;
  }
  std::string text;
  char buf[1024];
  for (;;) {
    const ssize_t n = read(fd, buf, sizeof(buf));
    if (n < 0) {
      if (errno == EINTR) continue;
      close(fd);
      error = "could not read profile";
      return false;
    }
    if (n == 0) break;
    if (text.size() + static_cast<size_t>(n) > kOutputProfileMaxBytes) {
      close(fd);
      error = "profile is too large";
      return false;
    }
    text.append(buf, static_cast<size_t>(n));
  }
  close(fd);
  return parse_output_profile_json(text, out, error);
}

bool read_output_profile_raw(const std::string &path, std::string &raw,
                             std::string &error) {
  raw.clear();
  error.clear();
  const int fd = open(path.c_str(), O_RDONLY);
  if (fd < 0) {
    error = "could not open profile";
    return false;
  }
  struct stat st {};
  if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
    close(fd);
    error = "could not read profile";
    return false;
  }
  char buf[1024];
  for (;;) {
    const ssize_t n = read(fd, buf, sizeof(buf));
    if (n < 0) {
      if (errno == EINTR) continue;
      close(fd);
      error = "could not read profile";
      return false;
    }
    if (n == 0) break;
    if (raw.size() + static_cast<size_t>(n) > kOutputProfileMaxBytes) {
      close(fd);
      error = "profile is too large";
      return false;
    }
    raw.append(buf, static_cast<size_t>(n));
  }
  close(fd);
  return true;
}

bool find_output_profile_file(const std::string &dir,
                              const std::string &profile_id,
                              std::string &path_out) {
  path_out.clear();
  if (!valid_output_profile_id(profile_id)) return false;
  const std::string canonical = dir + "/" + profile_id + ".json";
  struct stat st {};
  if (stat(canonical.c_str(), &st) == 0 && S_ISREG(st.st_mode)) {
    OutputProfile profile;
    std::string error;
    if (load_output_profile_file(canonical, profile, error) &&
        profile.id == profile_id) {
      path_out = canonical;
      return true;
    }
  }
  DIR *d = opendir(dir.c_str());
  if (!d) return false;
  std::vector<std::string> names;
  while (const dirent *entry = readdir(d)) {
    const std::string name = entry->d_name;
    if (name.size() <= 5 || name.compare(name.size() - 5, 5, ".json") != 0)
      continue;
    names.push_back(name);
  }
  closedir(d);
  std::sort(names.begin(), names.end());
  for (const std::string &name : names) {
    const std::string path = dir + "/" + name;
    if (stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) continue;
    OutputProfile profile;
    std::string error;
    if (load_output_profile_file(path, profile, error) &&
        profile.id == profile_id) {
      path_out = path;
      return true;
    }
  }
  return false;
}

bool save_output_profile(const std::string &dir, const std::string &raw_json,
                         const OutputProfile &profile, std::string &error) {
  error.clear();
  if (!valid_output_profile_id(profile.id)) {
    error = "invalid profile id";
    return false;
  }
  if (raw_json.size() > kOutputProfileMaxBytes) {
    error = "profile is too large";
    return false;
  }
  if (mkdir(dir.c_str(), 0755) != 0 && errno != EEXIST) {
    error = "could not create output profile directory";
    return false;
  }
  std::string old_path;
  const bool had_old = find_output_profile_file(dir, profile.id, old_path);
  const std::string target = dir + "/" + profile.id + ".json";
  static std::atomic<unsigned> seq{0};
  char tmp[640] = {};
  int fd = -1;
  for (int attempt = 0; attempt < 4 && fd < 0; ++attempt) {
    snprintf(tmp, sizeof(tmp), "%s/.%s.tmp.%d.%u", dir.c_str(),
             profile.id.c_str(), static_cast<int>(getpid()), seq.fetch_add(1));
    fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
    if (fd < 0 && errno != EEXIST) {
      error = "could not create profile file";
      return false;
    }
  }
  if (fd < 0) {
    error = "could not create profile file";
    return false;
  }
  bool ok = true;
  size_t written = 0;
  while (written < raw_json.size()) {
    const ssize_t w =
        ::write(fd, raw_json.data() + written, raw_json.size() - written);
    if (w < 0 && errno == EINTR) continue;
    if (w <= 0) {
      ok = false;
      break;
    }
    written += static_cast<size_t>(w);
  }
  if (ok && fsync(fd) != 0) ok = false;
  if (close(fd) != 0) ok = false;
  if (!ok || rename(tmp, target.c_str()) != 0) {
    unlink(tmp);
    error = "could not write profile file";
    return false;
  }
  bool removed_old = true;
  if (had_old && old_path != target)
    removed_old = unlink(old_path.c_str()) == 0 || errno == ENOENT;
  const int dir_fd = open(dir.c_str(), O_RDONLY);
  if (dir_fd >= 0) {
    (void)fsync(dir_fd);
    close(dir_fd);
  }
  if (!removed_old) {
    error = "could not remove old profile file";
    return false;
  }
  return true;
}

bool delete_output_profile(const std::string &dir,
                           const std::string &profile_id, std::string &error) {
  error.clear();
  std::string path;
  if (!find_output_profile_file(dir, profile_id, path)) {
    error = "profile not found";
    return false;
  }
  if (unlink(path.c_str()) != 0) {
    error = "could not delete profile file";
    return false;
  }
  const int dir_fd = open(dir.c_str(), O_RDONLY);
  if (dir_fd >= 0) {
    (void)fsync(dir_fd);
    close(dir_fd);
  }
  return true;
}

std::vector<OutputProfile>
load_output_profiles(const std::string &dir,
                     std::vector<ProfileLoadError> &errors) {
  errors.clear();
  std::vector<OutputProfile> profiles;
  DIR *d = opendir(dir.c_str());
  if (!d) return profiles;
  std::vector<std::string> names;
  while (const dirent *entry = readdir(d)) {
    const std::string name = entry->d_name;
    if (name.size() <= 5 || name.compare(name.size() - 5, 5, ".json") != 0)
      continue;
    names.push_back(name);
  }
  closedir(d);
  std::sort(names.begin(), names.end());
  std::set<std::string> seen_ids;
  for (const std::string &name : names) {
    const std::string path = dir + "/" + name;
    struct stat st {};
    if (stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) continue;
    OutputProfile profile;
    std::string error;
    if (!load_output_profile_file(path, profile, error)) {
      errors.push_back({path, error});
      continue;
    }
    if (!seen_ids.insert(profile.id).second) {
      errors.push_back({path, "duplicate profile id '" + profile.id + "'"});
      continue;
    }
    profiles.push_back(std::move(profile));
  }
  return profiles;
}

} // namespace ps5vol::host
