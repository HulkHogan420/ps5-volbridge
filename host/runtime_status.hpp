// SPDX-License-Identifier: GPL-3.0-or-later
/* Live host runtime status exposed to the settings page diagnostics. */
#pragma once

namespace ps5vol {

inline constexpr const char *kShellUiMarker = "ps5vol_ui2";

struct RuntimeStatus {
  bool watcher_online = false;
  int shell_pid = 0;
  int watcher_pid = 0;
  int inject_failures = 0;
  bool inject_gave_up = false;
};

/* Starts the background status thread and performs an initial synchronous
 * refresh. The thread refreshes the lock-free snapshot once a second so
 * settings requests never scan processes/markers and diagnostics stay current
 * even if the main loop is blocked in watcher startup/injection. Returns false
 * if the thread could not be started (caller should refresh in its own loop).
 */
bool runtime_status_start();

/* Refreshes the snapshot synchronously (used by runtime_status_start()). */
void runtime_status_refresh();

RuntimeStatus runtime_status_get();

/* Convenience wrapper for callers that only need the online flag. */
bool watcher_online_runtime();

/* Updated by the host injection loop. */
void runtime_status_set_inject_failures(int failures);
void runtime_status_set_inject_gave_up(bool gave_up);

} // namespace ps5vol
