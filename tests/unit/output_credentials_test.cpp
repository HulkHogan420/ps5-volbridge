// SPDX-License-Identifier: GPL-3.0-or-later
#include "output_credentials.hpp"

#include <sys/stat.h>
#include <unistd.h>

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>

using namespace ps5vol::host;

int main() {
  char dir_tmpl[] = "/tmp/ps5vol-cred-XXXXXX";
  char *dir = mkdtemp(dir_tmpl);
  assert(dir);
  const std::string path = std::string(dir) + "/credentials.json";
  setenv("PS5VOL_CREDENTIALS_PATH", path.c_str(), 1);

  std::map<std::string, std::string> options;
  assert(load_output_options("vizio", options));
  assert(options.empty());

  std::map<std::string, std::string> values = {{"auth_token", "abc123"}};
  std::string error;
  assert(save_output_options("vizio", values, error));
  struct stat st {};
  assert(stat(path.c_str(), &st) == 0);
  assert((st.st_mode & 0777) == 0600);
  assert(load_output_options("vizio", options));
  assert(options["auth_token"] == "abc123");

  std::map<std::string, std::string> bad = {{"bad key", "x"}};
  assert(!save_output_options("vizio", bad, error));
  assert(!save_output_options("bad/id", values, error));

  assert(clear_output_options("vizio", error));
  assert(load_output_options("vizio", options));
  assert(options.empty());

  printf("output credentials tests passed\n");
  return 0;
}
