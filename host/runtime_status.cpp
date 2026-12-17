// SPDX-License-Identifier: GPL-3.0-or-later
#include "runtime_status.hpp"

#include <onion/log.h>
#include <onion/proc_query.h>
#include <onion/ready.h>

#include <ps5/kernel.h>

#include <atomic>
#include <cstring>
#include <pthread.h>
#include <unistd.h>

extern "C" int sceKernelGetProcessName(int pid, char *name);

namespace {

std::atomic<int> g_inject_failures{0};
std::atomic<bool> g_inject_gave_up{false};

/* RuntimeStatus snapshot packed into one atomic so settings requests only do
 * an atomic load and never observe a mixed PID/online state. */
std::atomic<uint64_t> g_cached_runtime{0};

uint64_t pack_runtime_status(int shell_pid, int watcher_pid, bool online) {
  return (static_cast<uint64_t>(static_cast<uint32_t>(shell_pid)) << 32) |
         (static_cast<uint64_t>(static_cast<uint32_t>(watcher_pid) &
                                0x7fffffffu)
          << 1) |
         (online ? 1u : 0u);
}

void *runtime_status_thread(void *) {
  for (;;) {
    sleep(1);
    ps5vol::runtime_status_refresh();
  }
  return nullptr;
}

} // namespace

namespace ps5vol {

void runtime_status_refresh() {
  const uint64_t previous = g_cached_runtime.load(std::memory_order_relaxed);
  int shell_pid = static_cast<int>(static_cast<int32_t>(previous >> 32));
  bool shell_alive = false;
  if (shell_pid > 1 && onion_proc_is_alive(shell_pid)) {
    char proc_name[64] = {};
    shell_alive = sceKernelGetProcessName(shell_pid, proc_name) >= 0 &&
                  strcmp(proc_name, "SceShellUI") == 0;
  }
  if (!shell_alive) {
    shell_pid = (int)onion_find_pid("SceShellUI");
    shell_alive = shell_pid > 1;
  }
  int watcher_pid = 0;
  pid_t raw_watcher_pid = -1;
  if (onion_ready_read_pid(kShellUiMarker, &raw_watcher_pid))
    watcher_pid = (int)raw_watcher_pid;
  const bool online = shell_alive && watcher_pid == shell_pid;
  g_cached_runtime.store(pack_runtime_status(shell_pid, watcher_pid, online),
                         std::memory_order_release);
}

bool runtime_status_start() {
  runtime_status_refresh();
  pthread_t thread;
  const int rc =
      pthread_create(&thread, nullptr, runtime_status_thread, nullptr);
  if (rc == 0) {
    pthread_detach(thread);
    return true;
  }
  LOG_WARN("ps5vol: runtime status thread failed rc=%d; refreshing in main "
           "loop",
           rc);
  return false;
}

RuntimeStatus runtime_status_get() {
  RuntimeStatus status{};
  const uint64_t snapshot = g_cached_runtime.load(std::memory_order_acquire);
  status.shell_pid = static_cast<int>(static_cast<int32_t>(snapshot >> 32));
  status.watcher_pid =
      static_cast<int>((snapshot >> 1) & static_cast<uint64_t>(0x7fffffffu));
  status.watcher_online = (snapshot & 1u) != 0;
  status.inject_failures = g_inject_failures.load(std::memory_order_relaxed);
  status.inject_gave_up = g_inject_gave_up.load(std::memory_order_relaxed);
  return status;
}

bool watcher_online_runtime() {
  return runtime_status_get().watcher_online;
}

void runtime_status_set_inject_failures(int failures) {
  g_inject_failures.store(failures, std::memory_order_relaxed);
}

void runtime_status_set_inject_gave_up(bool gave_up) {
  g_inject_gave_up.store(gave_up, std::memory_order_relaxed);
}

} // namespace ps5vol
