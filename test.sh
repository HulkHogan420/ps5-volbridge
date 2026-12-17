#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Host test suite: C++ unit tests, discovery compile check, embedded page JS
# syntax check, and mock-engine installer tests.
# Requires: g++, python3, node.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
CXX="${CXX:-g++}"
TMP_DIR="$(mktemp -d)"
trap 'rm -rf "${TMP_DIR}"' EXIT

cd "${ROOT}"

"${CXX}" -std=c++20 -Wall -Wextra -Werror \
  -I upstream/source/fps_monitor/common \
  -I upstream/source/fps_monitor/shellui \
  tests/pad_test.cpp -o "${TMP_DIR}/pad_test"
"${TMP_DIR}/pad_test"

"${CXX}" -std=c++20 -Wall -Wextra -Werror \
  -I upstream/source/fps_monitor/common \
  tests/button_table_test.cpp -o "${TMP_DIR}/button_table_test"
"${TMP_DIR}/button_table_test"

"${CXX}" -std=c++20 -Wall -Wextra -Werror \
  -I upstream/source/fps_monitor/common \
  -I upstream/source/fps_monitor/source \
  tests/settings_util_test.cpp -o "${TMP_DIR}/settings_util_test"
"${TMP_DIR}/settings_util_test"

"${CXX}" -std=c++20 -Wall -Wextra -Werror \
  -I upstream/source/fps_monitor/common \
  tests/raw_capture_util_test.cpp -o "${TMP_DIR}/raw_capture_util_test"
"${TMP_DIR}/raw_capture_util_test"

"${CXX}" -std=c++20 -Wall -Wextra -Werror \
  -I upstream/source/fps_monitor/common \
  -I upstream/source/fps_monitor/source \
  tests/config_util_test.cpp -o "${TMP_DIR}/config_util_test"
"${TMP_DIR}/config_util_test"

"${CXX}" -std=c++20 -Wall -Wextra -Werror \
  -I upstream/source/fps_monitor/common \
  -I upstream/source/fps_monitor/source \
  tests/pin_hash_util_test.cpp -o "${TMP_DIR}/pin_hash_util_test"
"${TMP_DIR}/pin_hash_util_test"

"${CXX}" -std=c++20 -Wall -Wextra -Werror \
  -I upstream/source/fps_monitor/common \
  -I upstream/source/fps_monitor/source \
  tests/discover_util_test.cpp -o "${TMP_DIR}/discover_util_test"
"${TMP_DIR}/discover_util_test"

"${CXX}" -std=c++20 -Wall -Wextra -Werror -pthread \
  -I upstream/source/fps_monitor/common \
  -I upstream/source/fps_monitor/source \
  tests/discover_http_test.cpp -o "${TMP_DIR}/discover_http_test"
"${TMP_DIR}/discover_http_test"

"${CXX}" -std=c++20 -Wall -Wextra -Werror \
  -I upstream/source/fps_monitor/source \
  tests/home_tile_plan_test.cpp -o "${TMP_DIR}/home_tile_plan_test"
"${TMP_DIR}/home_tile_plan_test"

"${CXX}" -std=c++20 -Wall -Wextra -Werror \
  -I upstream/source/fps_monitor/source \
  tests/json_util_test.cpp -o "${TMP_DIR}/json_util_test"
"${TMP_DIR}/json_util_test"

"${CXX}" -std=c++20 -Wall -Wextra -Werror -pthread \
  -DPS5VOL_HOST_TESTS \
  -I tests/host_stubs \
  -I upstream/source/fps_monitor/common \
  -I upstream/source/fps_monitor/source \
  upstream/source/fps_monitor/source/settings_server.cpp \
  tests/settings_server_test.cpp -o "${TMP_DIR}/settings_server_test"
"${TMP_DIR}/settings_server_test"

"${CXX}" -std=c++20 -Wall -Wextra -Werror \
  -I upstream/source/fps_monitor/common \
  -I upstream/source/fps_monitor/source \
  -c upstream/source/fps_monitor/source/discover.cpp -o "${TMP_DIR}/discover.o"

node tests/check_page_js.js
node tests/page_behavior_test.js
python3 tests/install_test.py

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
