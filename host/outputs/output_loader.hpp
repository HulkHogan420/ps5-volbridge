// SPDX-License-Identifier: GPL-3.0-or-later
/* Reloads custom JSON profiles from disk into the global output registry. */
#pragma once

#include "outputs/profile_store.hpp"

#include <vector>

namespace ps5vol::host {

/* Unregisters existing custom outputs, reloads profiles from
 * output_profiles_dir(), and registers valid profiles as custom:<id>.
 * Built-in outputs remain untouched. Errors are optionally returned. */
void reload_output_profiles_from_disk(
    std::vector<ProfileLoadError> *errors = nullptr);

} // namespace ps5vol::host
