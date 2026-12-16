/* LAN settings page for the PS5 volume bridge. */
#pragma once

inline constexpr int kSettingsPort = 8085;

/* Starts the settings HTTP server on kSettingsPort. Returns 0 when the
 * server thread was created. */
int settings_server_start(void);
