// SPDX-License-Identifier: GPL-3.0-or-later
#include "json_util.hpp"
#include "json_value.hpp"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <string>

using namespace ps5vol;

int main() {
  assert(json_escape("plain") == "plain");
  assert(json_escape("a\"b\\c") == "a\\\"b\\\\c");
  assert(json_escape("line1\nline2\r\n\ttab") == "line1\\nline2\\r\\n\\ttab");
  assert(json_escape("\b\f") == "\\b\\f");
  assert(json_escape(std::string("x\x01y", 3)) == "x\\u0001y");

  ps5vol::json::Value value;
  std::string error;
  assert(!ps5vol::json::parse("1e9999", value, &error));
  assert(!ps5vol::json::parse("-1e9999", value, &error));
  assert(ps5vol::json::parse("0.42", value, &error));
  double number = 0.0;
  assert(ps5vol::json::to_double(value, number));
  assert(number > 0.419 && number < 0.421);
  assert(ps5vol::json::get_path(value, "$") == &value);
  assert(ps5vol::json::get_path(value, "$.") == &value);
  assert(ps5vol::json::parse("1e-400", value, &error));
  assert(ps5vol::json::to_double(value, number));
  assert(number == 0.0);
  value.type = ps5vol::json::Value::Type::Number;
  value.number = std::nan("");
  int integer = 0;
  assert(!ps5vol::json::to_int(value, integer));
  assert(!ps5vol::json::to_double(value, number));
  value.type = ps5vol::json::Value::Type::String;
  value.string_value = "nan";
  assert(!ps5vol::json::to_double(value, number));
  value.string_value = "1e9999";
  assert(!ps5vol::json::to_double(value, number));
  value.string_value = "0.5";
  assert(ps5vol::json::to_double(value, number));
  assert(number == 0.5);
  printf("json util tests passed\n");
  return 0;
}
