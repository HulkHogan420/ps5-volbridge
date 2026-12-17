// SPDX-License-Identifier: GPL-3.0-or-later
#include "json_util.hpp"
#include <cassert>
#include <cstdio>
#include <string>

using namespace ps5vol;

int main() {
  assert(json_escape("plain") == "plain");
  assert(json_escape("a\"b\\c") == "a\\\"b\\\\c");
  assert(json_escape("line1\nline2\r\n\ttab") == "line1\\nline2\\r\\n\\ttab");
  assert(json_escape("\b\f") == "\\b\\f");
  assert(json_escape(std::string("x\x01y", 3)) == "x\\u0001y");
  printf("json util tests passed\n");
  return 0;
}
