cmake_minimum_required (VERSION 3.20)

# PS5 volume bridge: volbridge.elf embeds vol_shellui.elf.
# Built on the OnionHEN / fps-monitor-panel injection libraries.
project(volbridge C CXX ASM)

onion_module_prologue(C_STANDARD 11 CXX_STANDARD 20)

set(D_CWD "${CMAKE_CURRENT_SOURCE_DIR}")
onion_output_dirs()
set(D_SHELLUI "${PROJECT_ROOT}/shellui")

set(CMAKE_C_FLAGS "${ONION_PS5_TARGET_FLAGS} ")
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -Wno-nested-anon-types -Wno-gnu-anonymous-struct -Wno-zero-length-array -Wno-keyword-macro -fPIC -fPIE -march=znver2 -Wall -Werror -fstack-protector-all -ffunction-sections -fdata-sections")
set(CMAKE_CXX_FLAGS "${CMAKE_C_FLAGS} -gfull -gdwarf-2 -pedantic -pedantic-errors")
set(CMAKE_C_FLAGS_RELEASE "-Os -DNDEBUG")
set(CMAKE_CXX_FLAGS_RELEASE "-Os -DNDEBUG")

# --- vol_shellui.elf: injected into SceShellUI, watches GamePad.GetData ---
add_executable(volbridge_shellui)
set_target_properties(volbridge_shellui PROPERTIES OUTPUT_NAME "vol_shellui.elf")
target_link_options(volbridge_shellui PRIVATE "-Wl,--gc-sections" "-Wl,--icf=safe")
target_sources(volbridge_shellui PRIVATE
	"${D_CWD}/shellui/main.cpp"
	"${D_SHELLUI}/src/external_symbols.cpp"
)
onion_target_debug_define(volbridge_shellui)
target_include_directories(volbridge_shellui PRIVATE
	"${D_CWD}/common"
	"${D_CWD}/shellui"
	"${D_SHELLUI}/include"
	"${PROJECT_ROOT}/libonion_detour/include"
	"${PROJECT_ROOT}/libonion_proc/include"
	"${PROJECT_ROOT}/libonion_platform/include"
	"${PROJECT_ROOT}/include"
)
target_link_directories(volbridge_shellui PUBLIC
	"${FPSMON_PS5_STUB_DIR}"
	"${PS5_PAYLOAD_SDK}/target/lib"
)
add_dependencies(volbridge_shellui onion_detour onion_proc onion_platform onion_ready)
target_link_libraries(volbridge_shellui PUBLIC onion_detour onion_proc onion_platform onion_ready SceNetCtl)
onion_strip_debug(volbridge_shellui)

# --- volbridge.elf: watcher injector + WiiM HTTPS worker -------------------
set(_vol_shellui_elf "${FPSMON_OUT_BIN}/vol_shellui.elf")
add_executable(volbridge)
set_target_properties(volbridge PROPERTIES OUTPUT_NAME "volbridge.elf")
target_link_options(volbridge PRIVATE "-Wl,--gc-sections" "-Wl,--icf=safe")
set(_tile_icon_png "${D_CWD}/assets/volbridge_icon0.png")
target_sources(volbridge PRIVATE
	"${D_CWD}/source/main.cpp"
	"${D_CWD}/source/embedded.c"
	"${D_CWD}/source/net_bridge.cpp"
	"${D_CWD}/source/settings_server.cpp"
	"${D_CWD}/source/discover.cpp"
	"${D_CWD}/source/home_tile.cpp"
	"${D_CWD}/source/volbridge_icon.c"
)
set_source_files_properties("${D_CWD}/source/embedded.c"
	PROPERTIES OBJECT_DEPENDS "${_vol_shellui_elf}")
set_source_files_properties("${D_CWD}/source/volbridge_icon.c"
	PROPERTIES OBJECT_DEPENDS "${_tile_icon_png}")
target_compile_definitions(volbridge PRIVATE
	VOLBRIDGE_SHELLUI_ELF="${_vol_shellui_elf}"
	VOLBRIDGE_TILE_ICON="${_tile_icon_png}"
)
onion_target_debug_define(volbridge)
target_include_directories(volbridge PRIVATE
	"${D_CWD}/common"
	"${D_CWD}/source"
	"${PROJECT_ROOT}/daemon/include"
	"${PROJECT_ROOT}/libonion_proc/include"
	"${PROJECT_ROOT}/libonion_platform/include"
	"${PROJECT_ROOT}/libonion_elfldr/include"
	"${PROJECT_ROOT}/include"
)
target_link_directories(volbridge PUBLIC "${FPSMON_PS5_STUB_DIR}")
add_dependencies(volbridge volbridge_shellui NineS hijacker onion_proc onion_platform onion_ready onion_elfldr)
target_link_libraries(volbridge PUBLIC onion_proc onion_platform onion_ready onion_elfldr hijacker NineS SceSystemService SceNetCtl kernel_sys SceNet SceSsl SceHttp)
onion_strip_debug(volbridge)
