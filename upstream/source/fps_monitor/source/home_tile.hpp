/* PS5 Media-tab shortcut (title VOLB00001) that opens the settings page in
 * the PS5 browser. Always added/restored automatically at payload start; the
 * settings page has no tile toggle. See home_tile.cpp.
 */
#pragma once

#include <ctime>
#include <string>

/* Call once before the web server starts. Remembers how long after boot Sony
 * calls must wait (`boot_settle_sec` of uptime) and, in the background,
 * restores the shortcut or adds it automatically. */
void home_tile_start(time_t boot_settle_sec);

struct HomeTileState {
  bool on;           // installed (marker), or while busy: being added
  bool busy;         // the worker is still applying a request
  std::string error; // why the last request failed, "" when it did not
};
HomeTileState home_tile_state();
