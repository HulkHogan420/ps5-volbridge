/* Media-tab tile icon (source/fps_monitor/assets/volbridge_icon0.png,
 * 512x512), embedded by home_tile.cpp. The path comes from CMake. */
#ifndef VOLBRIDGE_TILE_ICON
#define VOLBRIDGE_TILE_ICON "../assets/volbridge_icon0.png"
#endif

__asm__(
    ".global volbridge_tile_icon_start\n"
    ".type   volbridge_tile_icon_start, @object\n"
    ".global volbridge_tile_icon_end\n"
    ".type   volbridge_tile_icon_end, @object\n"
    ".align  16\n"
    "volbridge_tile_icon_start:\n"
    ".incbin \"" VOLBRIDGE_TILE_ICON "\"\n"
    "volbridge_tile_icon_end:\n");
