/* WiiM bridge network worker for the PS5 volume bridge. */
#pragma once

/* Starts the UDP event listener and WiiM HTTPS worker thread. Returns 0 when
 * the thread was created. */
int net_bridge_start(void);

/* Thread-safe snapshot for the settings web server. */
struct NetBridgeState {
  char wiim_ip[64];
  int volume_step;
  int volume;
  int mute;
  bool synced;
  long long last_sync_age_ms; /* -1 when not synced */
};

void net_bridge_get_state(NetBridgeState *out);

/* Ask the worker to re-read /data/ps5vol/config.ini and apply it without a
 * restart. Invalid files are rejected and the previous config is kept. */
void net_bridge_request_reload(void);
