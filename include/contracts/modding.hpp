#pragma once

// ---------------------------------------------------------------------------
// contracts/modding.hpp
// Stability: PROVISIONAL (docs/CONTRACTS.md §1.1).
//
// Lua 5.4 sandbox host (docs/ARCHITECTURE.md §15, ADR-0005). Mods extend the
// registries through JSON defs and react through hooks; the host never exposes
// io/os/package/debug.
//
// State ownership: LuaHost is a pure interface. The implementation owns the VM,
// mod list, hook table and instruction budget privately (opaque Impl in
// src/modding); this contract carries no state and no Lua headers.
// ---------------------------------------------------------------------------

#include <cstdint>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "contracts/core.hpp"

namespace nd {

// nil | bool | integer | float | string. std::monostate is Lua nil.
struct LuaValue {
  using Scalar = std::variant<std::monostate, bool, std::int64_t, double, std::string>;

  Scalar value{};
};

using LuaArgs = std::vector<LuaValue>;

// Hook names passed to call_hook(): "on_tick", "on_build", "on_attack",
// "on_job", "on_event", "on_ui_panel", "on_worldgen".
//
// `set_instruction_budget` sets the max VM instructions per simulation tick
// (e.g. 1'000'000). Exceeding it aborts the hook, logs the mod id and leaves
// the simulation running.
class LuaHost {
public:
  virtual ~LuaHost() = default;

  virtual bool load_mod(std::string_view path) = 0;
  virtual void call_hook(std::string_view name, const LuaArgs& args) = 0;
  virtual void set_instruction_budget(std::uint64_t budget) = 0;
};

} // namespace nd
