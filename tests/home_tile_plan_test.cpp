#include "home_tile_plan.hpp"
#include <cassert>
#include <cstdio>

using namespace ps5vol::tile;

int main() {
  const std::string param = param_json(8085);
  assert(param.find("\"titleId\":\"VOLB00001\"") != std::string::npos);
  assert(param.find("\"deeplinkUri\":\"http://127.0.0.1:8085/\"") !=
         std::string::npos);
  assert(param.find("PS5 Volume Bridge") != std::string::npos);

  assert(install_ok(0));
  assert(install_ok(static_cast<int>(0x80990002u)));
  assert(!install_ok(-1));
  assert(!install_ok(static_cast<int>(0x80000001u)));

  assert(start_action(false, false) == Start::Add);
  assert(start_action(true, false) == Start::Restore);
  assert(start_action(false, true) == Start::Nothing);
  assert(start_action(true, true) == Start::Restore);

  assert(startup_plan(false, true) == Startup::None);
  assert(startup_plan(true, true) == Startup::Register);
  assert(startup_plan(false, false) == Startup::Remount);
  assert(startup_plan(true, false) == Startup::Register);

  printf("home tile plan tests passed\n");
  return 0;
}
