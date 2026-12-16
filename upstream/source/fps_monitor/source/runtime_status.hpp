/* Live host runtime status exposed to the settings page diagnostics. */
#pragma once

namespace ps5vol {

/* True when the watcher marker belongs to the currently running SceShellUI. */
bool watcher_online_runtime();

} // namespace ps5vol
