// SPDX-License-Identifier: GPL-3.0-or-later
/* PS5 Media-tab shortcut (title VOLB00001) that opens the settings page in
 * the PS5 browser. Always added/restored automatically at payload start; the
 * settings page has no tile toggle. See home_tile.cpp.
 */
#pragma once

#include <ctime>
#include <string>

struct HomeTileState {
  bool on;           // installed (marker + artifacts), or while busy: adding
  bool busy;         // the worker is still applying a request
  std::string error; // why the last request failed, "" when it did not
};

class HomeTileService {
public:
  /* Remembers how long after boot Sony calls must wait (boot_settle_sec of
   * uptime) and, in the background, restores/adds the shortcut. */
  void start(time_t boot_settle_sec);
  HomeTileState state();
};

HomeTileService &home_tile_service();
