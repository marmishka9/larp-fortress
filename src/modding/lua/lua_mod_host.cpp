// ---------------------------------------------------------------------------
// src/modding/lua/lua_mod_host.cpp — Lua 5.4 sandbox-хост модов (M10-LUA-01).
//
// Зона: src/modding/lua/** (AGENTS.md §2).
//
// Модель песочницы:
//   * VM создаётся один раз (luaL_newstate + luaL_openlibs); настоящая
//     глобальная таблица VM моду недоступна — она остаётся источником библиотек;
//   * на каждый мод строится своя таблица _ENV: из настоящих глобалов
//     копируются только разрешённые имена (base, string/table/math/utf8/
//     coroutine); io/os/package/debug/dofile/loadfile/require не копируются;
//   * base `load` подменён на версию, которая всегда подставляет _ENV мода и
//     принимает только текстовые чанки (string.dump-байткод отклоняется);
//   * print — штатный base-print, пишет в stdout.
//
// Лимит инструкций: lua_sethook(LUA_MASKCOUNT) взводится перед каждым хуком и
// снимается после. Срабатывание хука — luaL_error, ошибка ловится pcall'ом
// хоста, поэтому мод не может зациклить тик.
// ---------------------------------------------------------------------------

#include "lua_mod_host.hpp"

#include <array>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

// Lua-заголовки не содержат extern "C": без обёртки C++ искажает имена
// (lua_* против _lua_*) и линковка падает.
extern "C" {
#include <lauxlib.h>
#include <lua.h>
#include <lualib.h>
}

namespace nd {

namespace {

namespace fs = std::filesystem;

// Имена хуков из include/contracts/modding.hpp (docs/ARCHITECTURE.md §15).
constexpr std::array<const char*, 7> kHookNames = {
    "on_tick", "on_build", "on_attack", "on_job", "on_event", "on_ui_panel", "on_worldgen"};

// Бюджет по умолчанию — «например, 1 млн инструкций на тик»
// (include/contracts/modding.hpp, docs/ARCHITECTURE.md §15). 0 отключает лимит.
constexpr std::uint64_t kDefaultInstructionBudget = 1'000'000;

// Имена, которые НЕ попадают в sandbox _ENV: io/os/package/debug дают файлы,
// процессы, сеть и внутренности VM; dofile/loadfile/require читают файлы и
// грузят код; `load` и `_G` ставятся отдельно (безопасная версия и сам env).
constexpr std::array<const char*, 9> kBlockedGlobals = {
    "io", "os", "package", "debug", "dofile", "loadfile", "require", "load", "_G"};

bool is_blocked_global(const char* name) {
  for (const char* blocked : kBlockedGlobals) {
    if (std::strcmp(name, blocked) == 0) {
      return true;
    }
  }
  return false;
}

std::string pop_error(lua_State* state) {
  const char* message = lua_tostring(state, -1);
  std::string text = message != nullptr ? message : std::string("(non-string error)");
  lua_pop(state, 1);
  return text;
}

void log_mod_error(std::string_view mod_id, std::string_view message) {
  std::fprintf(stderr, "neon modding: %.*s: %.*s\n", static_cast<int>(mod_id.size()), mod_id.data(),
               static_cast<int>(message.size()), message.data());
}

// base `load(chunk [, chunkname])` с принудительным _ENV мода. Без этого
// подмены чанк получил бы настоящую глобальную таблицу VM, где остались
// io/os/package/debug. Бинарные чанки (mode "t") отклоняются.
int sandbox_load(lua_State* state) {
  std::size_t size = 0;
  const char* chunk = luaL_checklstring(state, 1, &size);
  const char* chunk_name = luaL_optstring(state, 2, "=(load)");
  if (luaL_loadbufferx(state, chunk, size, chunk_name, "t") != LUA_OK) {
    // load возвращает nil, errmsg, а не бросает (как в стандартном base).
    lua_pushnil(state);
    lua_insert(state, -2);
    return 2;
  }
  lua_pushvalue(state, lua_upvalueindex(1));
  if (lua_setupvalue(state, -2, 1) == nullptr) {
    lua_pop(state, 1);
    return luaL_error(state, "load: chunk has no _ENV upvalue");
  }
  return 1;
}

// Копирует разрешённые глобалы в env (абсолютный индекс таблицы). Библиотеки
// копируются ссылкой: один экземпляр библиотеки на VM, как в обычном Lua.
void copy_allowed_globals(lua_State* state, int env) {
  lua_pushglobaltable(state);
  lua_pushnil(state);
  while (lua_next(state, -2) != 0) {
    if (lua_type(state, -2) == LUA_TSTRING && !is_blocked_global(lua_tostring(state, -2))) {
      lua_pushvalue(state, -2); // ключ
      lua_pushvalue(state, -2); // значение
      lua_settable(state, env);
    }
    lua_pop(state, 1); // значение, ключ остаётся для lua_next
  }
  lua_pop(state, 1); // настоящие глобалы
}

// Кладёт на стек новую таблицу _ENV мода.
void push_new_sandbox(lua_State* state) {
  lua_newtable(state);
  const int env = lua_absindex(state, -1);

  copy_allowed_globals(state, env);

  lua_pushvalue(state, env);
  lua_pushcclosure(state, sandbox_load, 1);
  lua_setfield(state, env, "load");

  lua_pushvalue(state, env);
  lua_setfield(state, env, "_G");
}

// Счётный хук: превышение бюджета — обычная Lua-ошибка, её ловит pcall хоста.
void budget_hook(lua_State* state, lua_Debug* debug) {
  (void)debug;
  luaL_error(state, "instruction budget exceeded");
}

void arm_budget_hook(lua_State* state, std::uint64_t budget) {
  if (budget == 0) {
    lua_sethook(state, nullptr, 0, 0);
    return;
  }
  // lua_sethook принимает int; больший бюджет фактически не ограничивает
  // достижимое число инструкций (INT_MAX >> реального тика).
  const int count =
      budget > static_cast<std::uint64_t>(INT_MAX) ? INT_MAX : static_cast<int>(budget);
  // Повторная установка заново запускает счётчик: бюджет у каждого вызова свой.
  lua_sethook(state, budget_hook, LUA_MASKCOUNT, count);
}

void disarm_budget_hook(lua_State* state) {
  lua_sethook(state, nullptr, 0, 0);
}

void push_lua_value(lua_State* state, const LuaValue& value) {
  std::visit(
      [state](const auto& scalar) {
        using Scalar = std::decay_t<decltype(scalar)>;
        if constexpr (std::is_same_v<Scalar, std::monostate>) {
          lua_pushnil(state);
        } else if constexpr (std::is_same_v<Scalar, bool>) {
          lua_pushboolean(state, scalar ? 1 : 0);
        } else if constexpr (std::is_same_v<Scalar, std::int64_t>) {
          lua_pushinteger(state, static_cast<lua_Integer>(scalar));
        } else if constexpr (std::is_same_v<Scalar, double>) {
          lua_pushnumber(state, static_cast<lua_Number>(scalar));
        } else {
          lua_pushlstring(state, scalar.data(), scalar.size());
        }
      },
      value.value);
}

} // namespace

struct LuaModHost::Impl {
  struct ModEntry {
    std::string id;     // имя каталога/файла — для логов
    std::string source; // путь к init.lua/.lua (дедупликация)
    int env_ref = LUA_NOREF;
  };

  struct HookRef {
    std::size_t mod = 0;
    int ref = LUA_NOREF;
  };

  lua_State* state = nullptr;
  std::uint64_t budget = kDefaultInstructionBudget;
  std::string last_error;
  std::vector<ModEntry> mods;
  std::unordered_map<std::string, std::vector<HookRef>> hooks;

  Impl() {
    state = luaL_newstate();
    if (state != nullptr) {
      luaL_openlibs(state);
    }
  }

  ~Impl() {
    if (state != nullptr) {
      lua_close(state);
    }
  }

  Impl(const Impl&) = delete;
  Impl& operator=(const Impl&) = delete;
};

LuaModHost::LuaModHost() : impl_(std::make_unique<Impl>()) {}

LuaModHost::~LuaModHost() = default;

const std::string& LuaModHost::last_error() const noexcept {
  return impl_->last_error;
}

bool LuaModHost::load_mod(std::string_view path) {
  Impl& impl = *impl_;
  impl.last_error.clear();
  if (impl.state == nullptr) {
    impl.last_error = "lua: cannot create VM";
    return false;
  }
  if (path.empty()) {
    impl.last_error = "lua: empty mod path";
    return false;
  }

  std::error_code ec;
  fs::path target{std::string(path)};
  const bool is_directory = fs::is_directory(target, ec);
  std::string id = is_directory ? target.filename().string() : target.stem().string();
  if (is_directory) {
    target /= "init.lua";
  }
  if (id.empty()) {
    id = target.filename().string();
  }

  const std::string source = target.string();
  if (!fs::is_regular_file(target, ec)) {
    impl.last_error = "lua: mod not found: " + source;
    return false;
  }
  for (const Impl::ModEntry& mod : impl.mods) {
    if (mod.source == source) {
      return true; // уже загружен: хуки не дублируем
    }
  }

  lua_State* state = impl.state;
  const int stack_top = lua_gettop(state);
  if (luaL_loadfilex(state, source.c_str(), "t") != LUA_OK) {
    impl.last_error = "lua: " + source + ": " + pop_error(state);
    lua_settop(state, stack_top);
    return false;
  }

  // _ENV мода: ссылка в registry + установка как upvalue главного чанка.
  push_new_sandbox(state);
  const int env_ref = luaL_ref(state, LUA_REGISTRYINDEX);
  lua_rawgeti(state, LUA_REGISTRYINDEX, env_ref);
  if (lua_setupvalue(state, -2, 1) == nullptr) {
    lua_pop(state, 2); // env и чанк
    luaL_unref(state, LUA_REGISTRYINDEX, env_ref);
    impl.last_error = "lua: " + source + ": chunk has no _ENV upvalue";
    lua_settop(state, stack_top);
    return false;
  }

  arm_budget_hook(state, impl.budget);
  const int status = lua_pcall(state, 0, 0, 0);
  disarm_budget_hook(state);
  if (status != LUA_OK) {
    impl.last_error = "lua: " + source + ": " + pop_error(state);
    luaL_unref(state, LUA_REGISTRYINDEX, env_ref);
    lua_settop(state, stack_top);
    return false;
  }
  lua_settop(state, stack_top);

  impl.mods.push_back(Impl::ModEntry{std::move(id), source, env_ref});
  const std::size_t mod_index = impl.mods.size() - 1;

  // Таблица хуков: функции известных имён из _ENV мода, взятого в registry.
  lua_rawgeti(state, LUA_REGISTRYINDEX, env_ref);
  for (const char* hook_name : kHookNames) {
    lua_getfield(state, -1, hook_name);
    if (lua_isfunction(state, -1)) {
      const int ref = luaL_ref(state, LUA_REGISTRYINDEX); // снимает функцию со стека
      impl.hooks[hook_name].push_back(Impl::HookRef{mod_index, ref});
    } else {
      lua_pop(state, 1);
    }
  }
  lua_pop(state, 1); // env
  return true;
}

void LuaModHost::call_hook(std::string_view name, const LuaArgs& args) {
  Impl& impl = *impl_;
  if (impl.state == nullptr) {
    return;
  }
  const auto found = impl.hooks.find(std::string(name));
  if (found == impl.hooks.end()) {
    return;
  }

  lua_State* state = impl.state;
  impl.last_error.clear();
  const int stack_top = lua_gettop(state);
  for (const Impl::HookRef& hook : found->second) {
    lua_rawgeti(state, LUA_REGISTRYINDEX, hook.ref);
    for (const LuaValue& arg : args) {
      push_lua_value(state, arg);
    }

    arm_budget_hook(state, impl.budget);
    const int status = lua_pcall(state, static_cast<int>(args.size()), 0, 0);
    disarm_budget_hook(state);
    if (status != LUA_OK) {
      impl.last_error = pop_error(state);
      log_mod_error(impl.mods[hook.mod].id, impl.last_error);
    }
    lua_settop(state, stack_top);
  }
}

void LuaModHost::set_instruction_budget(std::uint64_t budget) {
  // Взводится перед следующим хуком/загрузкой; текущий вызов не меняется.
  impl_->budget = budget;
}

} // namespace nd
