// SPDX-License-Identifier: GPL-3.0-or-later
/* Per-output credentials/options store (mode 0600 JSON file). */
#pragma once

#include <map>
#include <string>

namespace ps5vol::host {

std::string output_credentials_path();

/* Loads option key/value pairs for an output. Missing file/output is not an
 * error (out is cleared and true is returned). */
bool load_output_options(const std::string &output_id,
                         std::map<std::string, std::string> &out);
bool load_output_credentials(const std::string &output_id,
                             std::map<std::string, std::string> &out);

/* Replaces all stored options for output_id. Empty map removes the entry. */
bool save_output_options(const std::string &output_id,
                         const std::map<std::string, std::string> &options,
                         std::string &error);
bool clear_output_options(const std::string &output_id, std::string &error);

} // namespace ps5vol::host
