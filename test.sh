#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Host test suite: C++ unit tests, socket/discovery integration checks,
# generated web asset checks, and mock-engine installer tests.
# Requires: g++, python3, node.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
CXX="${CXX:-g++}"
TMP_DIR="$(mktemp -d)"
trap 'rm -rf "${TMP_DIR}"' EXIT
GEN_DIR="${TMP_DIR}/generated"
mkdir -p "${GEN_DIR}"

cd "${ROOT}"
python3 tools/embed_assets.py --output "${GEN_DIR}/web_assets.hpp"

"${CXX}" -std=c++20 -Wall -Wextra -Werror \
  -I common -I watcher \
  tests/unit/pad_test.cpp -o "${TMP_DIR}/pad_test"
"${TMP_DIR}/pad_test"

"${CXX}" -std=c++20 -Wall -Wextra -Werror \
  -I common \
  tests/unit/button_table_test.cpp -o "${TMP_DIR}/button_table_test"
"${TMP_DIR}/button_table_test"

"${CXX}" -std=c++20 -Wall -Wextra -Werror \
  -I common -I host \
  tests/unit/settings_util_test.cpp -o "${TMP_DIR}/settings_util_test"
"${TMP_DIR}/settings_util_test"

"${CXX}" -std=c++20 -Wall -Wextra -Werror \
  -I common \
  tests/unit/raw_capture_util_test.cpp -o "${TMP_DIR}/raw_capture_util_test"
"${TMP_DIR}/raw_capture_util_test"

"${CXX}" -std=c++20 -Wall -Wextra -Werror \
  -I common \
  tests/unit/config_util_test.cpp -o "${TMP_DIR}/config_util_test"
"${TMP_DIR}/config_util_test"

"${CXX}" -std=c++20 -Wall -Wextra -Werror \
  -I common \
  tests/unit/pin_hash_util_test.cpp -o "${TMP_DIR}/pin_hash_util_test"
"${TMP_DIR}/pin_hash_util_test"

"${CXX}" -std=c++20 -Wall -Wextra -Werror \
  -I common \
  tests/unit/discover_util_test.cpp -o "${TMP_DIR}/discover_util_test"
"${TMP_DIR}/discover_util_test"

"${CXX}" -std=c++20 -Wall -Wextra -Werror -pthread \
  -I common -I host \
  tests/integration/discover_http_test.cpp -o "${TMP_DIR}/discover_http_test"
"${TMP_DIR}/discover_http_test"

"${CXX}" -std=c++20 -Wall -Wextra -Werror \
  -I common -I host -I watcher \
  tests/unit/home_tile_plan_test.cpp -o "${TMP_DIR}/home_tile_plan_test"
"${TMP_DIR}/home_tile_plan_test"

"${CXX}" -std=c++20 -Wall -Wextra -Werror \
  -I common \
  tests/unit/json_util_test.cpp -o "${TMP_DIR}/json_util_test"
"${TMP_DIR}/json_util_test"

"${CXX}" -std=c++20 -Wall -Wextra -Werror \
  -I watcher \
  tests/unit/pending_send_test.cpp -o "${TMP_DIR}/pending_send_test"
"${TMP_DIR}/pending_send_test"

"${CXX}" -std=c++20 -Wall -Wextra -Werror -pthread \
  -I common -I host \
  host/outputs/output_registry.cpp \
  tests/unit/output_registry_test.cpp -o "${TMP_DIR}/output_registry_test"
"${TMP_DIR}/output_registry_test"

"${CXX}" -std=c++20 -Wall -Wextra -Werror \
  -I common -I host \
  host/outputs/profile.cpp host/outputs/profile_store.cpp \
  tests/unit/profile_parser_test.cpp -o "${TMP_DIR}/profile_parser_test"
"${TMP_DIR}/profile_parser_test"

"${CXX}" -std=c++20 -Wall -Wextra -Werror -pthread \
  -DPS5VOL_HOST_TESTS -I common -I host \
  host/output_credentials.cpp \
  tests/unit/output_credentials_test.cpp \
  -o "${TMP_DIR}/output_credentials_test"
"${TMP_DIR}/output_credentials_test"

"${CXX}" -std=c++20 -Wall -Wextra -Werror -pthread \
  -I common -I host \
  host/outputs/profile.cpp host/outputs/http_profile_output.cpp \
  host/outputs/posix_http_transport.cpp \
  tests/integration/custom_profile_http_test.cpp \
  -o "${TMP_DIR}/custom_profile_http_test"
"${TMP_DIR}/custom_profile_http_test"

"${CXX}" -std=c++20 -Wall -Wextra -Werror -pthread \
  -I common -I host -I tests/integration \
  host/outputs/profile.cpp host/outputs/http_profile_output.cpp \
  host/outputs/posix_http_transport.cpp \
  tests/integration/profile_upgrade_http_test.cpp \
  -o "${TMP_DIR}/profile_upgrade_http_test"
"${TMP_DIR}/profile_upgrade_http_test"

"${CXX}" -std=c++20 -Wall -Wextra -Werror -pthread \
  -I common -I host \
  host/outputs/musiccast_output_backend.cpp \
  host/outputs/sonos_output_backend.cpp \
  host/outputs/posix_http_transport.cpp \
  tests/integration/builtin_outputs_http_test.cpp \
  -o "${TMP_DIR}/builtin_outputs_http_test"
"${TMP_DIR}/builtin_outputs_http_test"

"${CXX}" -std=c++20 -Wall -Wextra -Werror -pthread \
  -DPS5VOL_HOST_TESTS -I common -I host -I tests/integration \
  host/outputs/http_output_base.cpp \
  host/outputs/posix_http_transport.cpp \
  host/outputs/tls_socket.cpp \
  host/outputs/cast_transport.cpp \
  host/outputs/cast_output_backend.cpp \
  host/outputs/bluos_output_backend.cpp \
  host/outputs/roku_output_backend.cpp \
  host/outputs/bravia_output_backend.cpp \
  host/outputs/philips_output_backend.cpp \
  host/outputs/panasonic_output_backend.cpp \
  host/outputs/upnp_output_backend.cpp \
  host/outputs/vizio_output_backend.cpp \
  host/outputs/homeassistant_output_backend.cpp \
  tests/integration/extra_http_adapters_test.cpp \
  -o "${TMP_DIR}/extra_http_adapters_test"
"${TMP_DIR}/extra_http_adapters_test"

"${CXX}" -std=c++20 -Wall -Wextra -Werror -pthread \
  -DPS5VOL_HOST_TESTS -I common -I host -I tests/integration \
  host/outputs/tcp_client.cpp host/outputs/tls_socket.cpp \
  host/outputs/websocket_client.cpp host/outputs/tcp_output_base.cpp \
  host/outputs/denon_output_backend.cpp \
  host/outputs/heos_output_backend.cpp \
  host/outputs/onkyo_output_backend.cpp \
  host/outputs/lg_output_backend.cpp \
  host/outputs/samsung_output_backend.cpp \
  tests/integration/extra_tcp_adapters_test.cpp \
  -o "${TMP_DIR}/extra_tcp_adapters_test"
"${TMP_DIR}/extra_tcp_adapters_test"

"${CXX}" -std=c++20 -Wall -Wextra -Werror \
  -I common -I watcher \
  -c watcher/controls.cpp -o "${TMP_DIR}/controls.o"

"${CXX}" -std=c++20 -Wall -Wextra -Werror -pthread \
  -DPS5VOL_HOST_TESTS \
  -I tests/integration/host_stubs \
  -I common -I host -I "${GEN_DIR}" \
  host/settings_server.cpp host/config_store.cpp host/output_credentials.cpp \
  host/outputs/profile.cpp host/outputs/profile_store.cpp \
  tests/integration/settings_server_test.cpp -o "${TMP_DIR}/settings_server_test"
"${TMP_DIR}/settings_server_test"

"${CXX}" -std=c++20 -Wall -Wextra -Werror \
  -I common -I host \
  -c host/discover.cpp -o "${TMP_DIR}/discover.o"

node tests/integration/check_page_js.js
node tests/integration/page_behavior_test.js
python3 tests/integration/install_test.py
python3 tests/integration/native_metadata_test.py

cat > "${TMP_DIR}/CHANGELOG.md" <<'EOF'
# Changelog

## v1.6.10 — Newer release

Newer body.

## v1.6.1 — Older release

Older body.
EOF
python3 tools/extract_release_notes.py v1.6.1 "${TMP_DIR}/CHANGELOG.md" \
  "${TMP_DIR}/title.txt" "${TMP_DIR}/notes.md"
grep -qx "PS5 Volume Bridge v1.6.1 — Older release" "${TMP_DIR}/title.txt"
grep -qx "Older body." "${TMP_DIR}/notes.md"
if grep -q "Newer body." "${TMP_DIR}/notes.md"; then
  echo "v1.6.1 notes leaked the v1.6.10 section" >&2
  exit 1
fi
python3 tools/extract_release_notes.py v1.6.10 "${TMP_DIR}/CHANGELOG.md" \
  "${TMP_DIR}/title.txt" "${TMP_DIR}/notes.md"
grep -qx "PS5 Volume Bridge v1.6.10 — Newer release" "${TMP_DIR}/title.txt"
grep -qx "Newer body." "${TMP_DIR}/notes.md"
if python3 tools/extract_release_notes.py v1.6 \
  "${TMP_DIR}/CHANGELOG.md" "${TMP_DIR}/title.txt" "${TMP_DIR}/notes.md" \
  2>/dev/null; then
  echo "v1.6 should not match a changelog heading" >&2
  exit 1
fi

echo "all host tests passed"
