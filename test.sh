#!/usr/bin/env bash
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
  -I upstream/source/fps_monitor/source \
  tests/home_tile_plan_test.cpp -o "${TMP_DIR}/home_tile_plan_test"
"${TMP_DIR}/home_tile_plan_test"

"${CXX}" -std=c++20 -Wall -Wextra -Werror \
  -I upstream/source/fps_monitor/source \
  tests/json_util_test.cpp -o "${TMP_DIR}/json_util_test"
"${TMP_DIR}/json_util_test"

"${CXX}" -std=c++20 -Wall -Wextra -Werror \
  -I upstream/source/fps_monitor/common \
  -I upstream/source/fps_monitor/source \
  -c upstream/source/fps_monitor/source/discover.cpp -o "${TMP_DIR}/discover.o"

node tests/check_page_js.js
python3 tests/install_test.py

echo "all host tests passed"
