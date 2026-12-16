/* PS5 Media-tab shortcut (title VOLB00001) that opens the settings page in
 * the PS5 browser. Always added/restored automatically at payload start; the
 * settings page has no tile toggle. See home_tile.cpp.
 */
#pragma once

#include <ctime>
#include <pthread.h>
#include <string>

/* Held around every ucred authid swap in this process (the overlay inject's
 * and the tile uninstall's): two overlapping save/restore pairs could leave
 * the process on the wrong authid. */
extern pthread_mutex_t g_authid_mutex;

/* Call once before the web server starts. Remembers how long after boot Sony
 * calls must wait (`boot_settle_sec` of uptime) and, in the background,
 * restores the shortcut or adds it automatically. */
void home_tile_start(time_t boot_settle_sec);

/* Legacy explicit on/off request kept for the unbuilt upstream web UI; the
 * current settings page only reads home_tile_state() for diagnostics. */
void home_tile_request(bool on);

struct HomeTileState {
  bool on;           // installed (marker), or while busy: being added
  bool busy;         // the worker is still applying a request
  std::string error; // why the last request failed, "" when it did not
};
HomeTileState home_tile_state();
