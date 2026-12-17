// SPDX-License-Identifier: GPL-3.0-or-later
/* Loads custom HTTP output profile JSON files from disk. */
#pragma once

#include "outputs/profile.hpp"

#include <string>
#include <vector>

namespace ps5vol::host {

struct ProfileLoadError {
  std::string path;
  std::string error;
};

/* /data/ps5vol/outputs on console (PS5VOL_OUTPUTS_DIR can override for
 * tests/development). */
std::string output_profiles_dir();

bool load_output_profile_file(const std::string &path, OutputProfile &out,
                              std::string &error);
bool read_output_profile_raw(const std::string &path, std::string &raw,
                             std::string &error);

/* Looks up the file backing a custom profile ID (without the `custom:`
 * prefix). */
bool find_output_profile_file(const std::string &dir,
                              const std::string &profile_id,
                              std::string &path_out);

/* Writes `<dir>/<id>.json` atomically with mode 0600, removing a stale file
 * for the same profile ID if it had a different filename. */
bool save_output_profile(const std::string &dir, const std::string &raw_json,
                         const OutputProfile &profile, std::string &error);
bool delete_output_profile(const std::string &dir,
                           const std::string &profile_id, std::string &error);

/* Loads sorted *.json files, skipping invalid profiles and recording errors.
 * Duplicate profile IDs keep the first loaded file and report the duplicate. */
std::vector<OutputProfile>
load_output_profiles(const std::string &dir,
                     std::vector<ProfileLoadError> &errors);

} // namespace ps5vol::host
