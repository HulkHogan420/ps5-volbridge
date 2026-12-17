/* WiiM bridge network worker for the PS5 volume bridge. */
#pragma once

#include "outputs/output_config.hpp"
#include "outputs/profile.hpp"

#include <cstdint>
#include <map>
#include <string>

/* Starts the UDP event listener and WiiM HTTPS worker thread. Returns 0 when
 * the thread was created. */
int net_bridge_start(void);

/* Thread-safe snapshot for the settings web server. */
struct NetBridgeState {
  char wiim_ip[64];
  char wiim_scheme[8];
  int volume_step;
  int volume;
  int mute;
  bool synced;
  long long last_sync_age_ms;  /* -1 when not synced */
  int last_event;              /* watcher token 'U'/'D'/'M', 0 if none */
  long long last_event_age_ms; /* -1 when no event yet */
  char last_error[160];        /* most recent WiiM worker error, "" if none */
  long long last_error_age_ms; /* -1 when no error recorded */
};

void net_bridge_get_state(NetBridgeState *out);

/* Ask the worker to re-read /data/ps5vol/config.ini and apply it without a
 * restart. Invalid files are rejected and the previous config is kept. */
void net_bridge_request_reload(void);

struct NetBridgeProbeResult {
  bool ok = false;
  int volume = -1;
  int mute = -1;
  std::string error;
};

/* Runs a status-only probe of a custom output profile on the worker thread,
 * which owns all sceHttp use, and waits for the result. */
bool net_bridge_probe_output(const ps5vol::host::OutputProfile &profile,
                             const ps5vol::host::OutputConfig &cfg,
                             NetBridgeProbeResult *out);

struct NetBridgePairResult {
  bool ok = false;
  bool need_pin = false;
  std::string message;
  std::string error;
  std::map<std::string, std::string> credentials;
};

/* Runs a pairing handshake on the network worker thread, which owns all
 * sceHttp/TLS use, and waits for the result. */
bool net_bridge_pair_output(const std::string &id, const std::string &ip,
                            const std::string &pin, NetBridgePairResult *out);

/* Latest raw primary-controller button snapshot for press-to-bind capture.
 * completed_seq increments after each press/chord is fully released, and
 * chord_mask then holds the union of buttons seen during that press. */
struct RawInputState {
  uint32_t current_mask;
  uint32_t chord_mask;
  uint64_t completed_seq;
  long long completed_age_ms; /* -1 when no chord completed yet */
};

void net_bridge_get_raw_input(RawInputState *out);

/* Arms the watcher's press-to-bind raw streaming for a short capture window.
 * Called by /api/learn so ordinary gameplay buttons do not wake the worker.
 * start resets host raw state and forces a fresh watcher snapshot. When
 * snapshot is non-null it receives the raw state atomically with the arm
 * operation, so a capture baseline cannot race a fast press/release. */
void net_bridge_arm_raw_capture(bool start, RawInputState *snapshot);

/* Inject a watcher-style event ('U' down, 'D' up, 'M' mute) over loopback
 * for the settings page's quick volume test buttons. Returns false when the
 * datagram could not be sent. */
bool net_bridge_send_event(char event);
