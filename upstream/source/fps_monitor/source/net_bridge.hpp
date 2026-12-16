/* WiiM bridge network worker for the PS5 volume bridge. */
#pragma once

/* Starts the UDP event listener and WiiM HTTPS worker thread. Returns 0 when
 * the thread was created. */
int net_bridge_start(void);
