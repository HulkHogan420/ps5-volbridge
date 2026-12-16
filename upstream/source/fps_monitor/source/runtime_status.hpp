// SPDX-License-Identifier: GPL-3.0-or-later
/* Live host runtime status exposed to the settings page diagnostics. */
#pragma once

namespace ps5vol {

struct RuntimeStatus {
  bool watcher_online = false;
  int shell_pid = 0;
  int watcher_pid = 0;
  int inject_failures = 0;
  bool inject_gave_up = false;
};

RuntimeStatus runtime_status_get();

/* Convenience wrapper for callers that only need the online flag. */
bool watcher_online_runtime();

} // namespace ps5vol
