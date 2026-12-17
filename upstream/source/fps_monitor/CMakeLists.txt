cmake_minimum_required (VERSION 3.20)

# PS5 volume bridge: volbridge.elf embeds vol_shellui.elf.
# Built on the OnionHEN / fps-monitor-panel injection libraries.
project(volbridge C CXX ASM)

onion_module_prologue(C_STANDARD 11 CXX_STANDARD 20)

set(D_CWD "${CMAKE_CURRENT_SOURCE_DIR}")
onion_output_dirs()
set(D_SHELLUI "${PROJECT_ROOT}/shellui")
get_filename_component(VOLBRIDGE_REPO_ROOT "${D_CWD}/../../.." ABSOLUTE)
set(VOLBRIDGE_COMMON_DIR "${VOLBRIDGE_REPO_ROOT}/common")
set(VOLBRIDGE_HOST_DIR "${VOLBRIDGE_REPO_ROOT}/host")
set(VOLBRIDGE_WATCHER_DIR "${VOLBRIDGE_REPO_ROOT}/watcher")
set(VOLBRIDGE_WEB_DIR "${VOLBRIDGE_REPO_ROOT}/web")
set(VOLBRIDGE_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(VOLBRIDGE_WEB_ASSETS "${VOLBRIDGE_GENERATED_DIR}/web_assets.hpp")

set(CMAKE_C_FLAGS "${ONION_PS5_TARGET_FLAGS} ")
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -Wno-nested-anon-types -Wno-gnu-anonymous-struct -Wno-zero-length-array -Wno-keyword-macro -fPIC -fPIE -march=znver2 -Wall -Werror -fstack-protector-all -ffunction-sections -fdata-sections")
set(CMAKE_CXX_FLAGS "${CMAKE_C_FLAGS} -gfull -gdwarf-2 -pedantic -pedantic-errors")
set(CMAKE_C_FLAGS_RELEASE "-Os -DNDEBUG")
set(CMAKE_CXX_FLAGS_RELEASE "-Os -DNDEBUG")

# --- generated embedded web assets (no hand-maintained C++ HTML string) ---
file(MAKE_DIRECTORY "${VOLBRIDGE_GENERATED_DIR}")
add_custom_command(
	OUTPUT "${VOLBRIDGE_WEB_ASSETS}"
	COMMAND python3 "${VOLBRIDGE_REPO_ROOT}/tools/embed_assets.py"
		--web-dir "${VOLBRIDGE_WEB_DIR}"
		--output "${VOLBRIDGE_WEB_ASSETS}"
	DEPENDS
		"${VOLBRIDGE_WEB_DIR}/index.html"
		"${VOLBRIDGE_WEB_DIR}/app.css"
		"${VOLBRIDGE_WEB_DIR}/app.js"
		"${VOLBRIDGE_REPO_ROOT}/tools/embed_assets.py"
	COMMENT "Embedding settings web assets"
	VERBATIM
)
add_custom_target(volbridge_web_assets DEPENDS "${VOLBRIDGE_WEB_ASSETS}")

# --- vol_shellui.elf: injected into SceShellUI, watches GamePad.GetData ---
add_executable(volbridge_shellui)
set_target_properties(volbridge_shellui PROPERTIES OUTPUT_NAME "vol_shellui.elf")
target_link_options(volbridge_shellui PRIVATE "-Wl,--gc-sections" "-Wl,--icf=safe")
target_sources(volbridge_shellui PRIVATE
	"${VOLBRIDGE_WATCHER_DIR}/main.cpp"
	"${VOLBRIDGE_WATCHER_DIR}/controls.cpp"
	"${D_SHELLUI}/src/external_symbols.cpp"
)
onion_target_debug_define(volbridge_shellui)
target_include_directories(volbridge_shellui PRIVATE
	"${VOLBRIDGE_COMMON_DIR}"
	"${VOLBRIDGE_WATCHER_DIR}"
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

# --- volbridge.elf: watcher injector + config/settings/discovery/WiiM worker ---
set(_vol_shellui_elf "${FPSMON_OUT_BIN}/vol_shellui.elf")
set(_tile_icon_png "${VOLBRIDGE_REPO_ROOT}/assets/volbridge_icon0.png")
add_executable(volbridge)
set_target_properties(volbridge PROPERTIES OUTPUT_NAME "volbridge.elf")
target_link_options(volbridge PRIVATE "-Wl,--gc-sections" "-Wl,--icf=safe")
target_sources(volbridge PRIVATE
	"${VOLBRIDGE_HOST_DIR}/main.cpp"
	"${VOLBRIDGE_HOST_DIR}/runtime_status.cpp"
	"${VOLBRIDGE_HOST_DIR}/config_store.cpp"
	"${VOLBRIDGE_HOST_DIR}/output_credentials.cpp"
	"${VOLBRIDGE_HOST_DIR}/ps5_net.cpp"
	"${VOLBRIDGE_HOST_DIR}/wiim_client.cpp"
	"${VOLBRIDGE_HOST_DIR}/outputs/output_registry.cpp"
	"${VOLBRIDGE_HOST_DIR}/outputs/profile.cpp"
	"${VOLBRIDGE_HOST_DIR}/outputs/profile_store.cpp"
	"${VOLBRIDGE_HOST_DIR}/outputs/http_profile_output.cpp"
	"${VOLBRIDGE_HOST_DIR}/outputs/ps5_http_transport.cpp"
	"${VOLBRIDGE_HOST_DIR}/outputs/platform_profile_factory.cpp"
	"${VOLBRIDGE_HOST_DIR}/outputs/builtin_outputs.cpp"
	"${VOLBRIDGE_HOST_DIR}/outputs/wiim_output_backend.cpp"
	"${VOLBRIDGE_HOST_DIR}/outputs/musiccast_output_backend.cpp"
	"${VOLBRIDGE_HOST_DIR}/outputs/sonos_output_backend.cpp"
	"${VOLBRIDGE_HOST_DIR}/outputs/http_output_base.cpp"
	"${VOLBRIDGE_HOST_DIR}/outputs/tcp_client.cpp"
	"${VOLBRIDGE_HOST_DIR}/outputs/tls_socket.cpp"
	"${VOLBRIDGE_HOST_DIR}/outputs/websocket_client.cpp"
	"${VOLBRIDGE_HOST_DIR}/outputs/tcp_output_base.cpp"
	"${VOLBRIDGE_HOST_DIR}/outputs/bluos_output_backend.cpp"
	"${VOLBRIDGE_HOST_DIR}/outputs/denon_output_backend.cpp"
	"${VOLBRIDGE_HOST_DIR}/outputs/heos_output_backend.cpp"
	"${VOLBRIDGE_HOST_DIR}/outputs/onkyo_output_backend.cpp"
	"${VOLBRIDGE_HOST_DIR}/outputs/roku_output_backend.cpp"
	"${VOLBRIDGE_HOST_DIR}/outputs/bravia_output_backend.cpp"
	"${VOLBRIDGE_HOST_DIR}/outputs/philips_output_backend.cpp"
	"${VOLBRIDGE_HOST_DIR}/outputs/upnp_output_backend.cpp"
	"${VOLBRIDGE_HOST_DIR}/outputs/vizio_output_backend.cpp"
	"${VOLBRIDGE_HOST_DIR}/outputs/panasonic_output_backend.cpp"
	"${VOLBRIDGE_HOST_DIR}/outputs/lg_output_backend.cpp"
	"${VOLBRIDGE_HOST_DIR}/outputs/samsung_output_backend.cpp"
	"${VOLBRIDGE_HOST_DIR}/outputs/cast_transport.cpp"
	"${VOLBRIDGE_HOST_DIR}/outputs/cast_output_backend.cpp"
	"${VOLBRIDGE_HOST_DIR}/outputs/homeassistant_output_backend.cpp"
	"${VOLBRIDGE_HOST_DIR}/net_bridge.cpp"
	"${VOLBRIDGE_HOST_DIR}/discover.cpp"
	"${VOLBRIDGE_HOST_DIR}/home_tile.cpp"
	"${VOLBRIDGE_HOST_DIR}/settings_server.cpp"
	"${VOLBRIDGE_HOST_DIR}/default_backend.cpp"
	"${VOLBRIDGE_HOST_DIR}/embedded.c"
	"${VOLBRIDGE_HOST_DIR}/volbridge_icon.c"
)
set_source_files_properties("${VOLBRIDGE_HOST_DIR}/embedded.c"
	PROPERTIES OBJECT_DEPENDS "${_vol_shellui_elf}")
set_source_files_properties("${VOLBRIDGE_HOST_DIR}/volbridge_icon.c"
	PROPERTIES OBJECT_DEPENDS "${_tile_icon_png}")
set_source_files_properties("${VOLBRIDGE_HOST_DIR}/settings_server.cpp"
	PROPERTIES OBJECT_DEPENDS "${VOLBRIDGE_WEB_ASSETS}")
target_compile_definitions(volbridge PRIVATE
	VOLBRIDGE_SHELLUI_ELF="${_vol_shellui_elf}"
	VOLBRIDGE_TILE_ICON="${_tile_icon_png}"
)
onion_target_debug_define(volbridge)
target_include_directories(volbridge PRIVATE
	"${VOLBRIDGE_COMMON_DIR}"
	"${VOLBRIDGE_HOST_DIR}"
	"${VOLBRIDGE_GENERATED_DIR}"
	"${PROJECT_ROOT}/daemon/include"
	"${PROJECT_ROOT}/libonion_proc/include"
	"${PROJECT_ROOT}/libonion_platform/include"
	"${PROJECT_ROOT}/libonion_elfldr/include"
	"${PROJECT_ROOT}/include"
)
target_link_directories(volbridge PUBLIC "${FPSMON_PS5_STUB_DIR}")
add_dependencies(volbridge volbridge_web_assets volbridge_shellui NineS hijacker onion_proc onion_platform onion_ready onion_elfldr)
target_link_libraries(volbridge PUBLIC onion_proc onion_platform onion_ready onion_elfldr hijacker NineS SceSystemService SceNetCtl kernel_sys SceNet SceSsl SceHttp)
onion_strip_debug(volbridge)
