#include "modding.hpp"

namespace nd {

void register_modding() {
  // TODO(T0.9): Lua 5.4 sandbox и хуки появятся в M8 (ADR-0005).
}

bool StubLuaHost::load_mod(std::string_view path) {
  (void)path;
  return false;
}

void StubLuaHost::call_hook(std::string_view name, const LuaArgs& args) {
  (void)name;
  (void)args;
}

void StubLuaHost::set_instruction_budget(std::uint64_t budget) {
  (void)budget;
}

} // namespace nd
