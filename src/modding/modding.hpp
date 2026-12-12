#pragma once

// Заглушка модуля modding (T0.9): Lua 5.4 sandbox-хост.
//
// StubLuaHost не загружает моды и не вызывает хуки: load_mod() возвращает
// false, остальные вызовы — no-op. io/os/package/debug наружу не выводим.
//
// Зона: src/modding/**, mods/** (AGENTS.md §2).

#include "contracts/modding.hpp"

namespace nd {

// Регистрирует модуль в умбрелле (src/registry/register_all.cpp).
void register_modding();

// Заглушка LuaHost: моды не загружаются, хуки не вызываются.
class StubLuaHost final : public LuaHost {
public:
  bool load_mod(std::string_view path) override;
  void call_hook(std::string_view name, const LuaArgs& args) override;
  void set_instruction_budget(std::uint64_t budget) override;
};

} // namespace nd
