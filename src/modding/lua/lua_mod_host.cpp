// ---------------------------------------------------------------------------
// src/modding/lua/lua_mod_host.cpp — Lua 5.4 sandbox-хост модов (M10-LUA-01,
// hot reload и read-only API дефов — M10-MOD-03).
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
//   * print — штатный base-print, пишет в stdout;
//   * `defs` — read-only view реестра дефов (set_def_registry), копии полей.
//
// Лимит инструкций: lua_sethook(LUA_MASKCOUNT) взводится перед каждым хуком и
// снимается после. Срабатывание хука — luaL_error, ошибка ловится pcall'ом
// хоста, поэтому мод не может зациклить тик. Бюджет живёт в хосте и
// применяется и к перезагрузке init.lua, и к хукам после неё.
//
// Hot reload: у каждого загруженного мода хранится mtime исходника.
// reload_changed() перезагружает изменившиеся. Новый чанк исполняется в
// свежем _ENV до снятия старых ссылок, поэтому ошибка компиляции/исполнения
// оставляет прежнюю версию рабочей; после успеха старые hook-ссылки и _ENV
// освобождаются и хуки регистрируются заново — дублей нет.
// ---------------------------------------------------------------------------

#include "lua_mod_host.hpp"

#include <algorithm>
#include <array>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

#include "contracts/data.hpp"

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

// --- read-only API дефов (`defs` в _ENV мода) ------------------------------
//
// Upvalue каждой функции — lightuserdata с адресом DefView внутри Impl.
// Registry — borrowed view (указатель на состояние data), поэтому копии
// скалярных полей в Lua не могут изменить реестр: мутаторов нет. enabled
// отделяет «registry не подключён» от «подключён пустой реестр»: у Registry
// нет публичного признака валидности, а адрес view всегда непустой.

struct DefView {
  Registry registry{}; // borrowed view; копия дешёвая (один указатель)
  bool enabled = false;
};

const Registry* def_registry(lua_State* state) {
  const auto* view = static_cast<const DefView*>(lua_touserdata(state, lua_upvalueindex(1)));
  return view != nullptr && view->enabled ? &view->registry : nullptr;
}

std::optional<DefKind> def_kind_from_name(std::string_view name) {
  for (std::uint8_t index = 0; index < static_cast<std::uint8_t>(DefKind::Count); ++index) {
    const auto kind = static_cast<DefKind>(index);
    if (name == def_kind_prefix(kind)) {
      return kind;
    }
  }
  return std::nullopt;
}

bool is_valid_def_id(lua_Integer value) {
  return value > 0 && value <= static_cast<lua_Integer>(std::numeric_limits<DefId>::max());
}

int defs_available(lua_State* state) {
  lua_pushboolean(state, def_registry(state) != nullptr ? 1 : 0);
  return 1;
}

int defs_find(lua_State* state) {
  const char* kind_name = luaL_checkstring(state, 1);
  std::size_t length = 0;
  const char* name = luaL_checklstring(state, 2, &length);
  const Registry* registry = def_registry(state);
  const std::optional<DefKind> kind = def_kind_from_name(kind_name);
  if (registry == nullptr || !kind.has_value()) {
    lua_pushnil(state);
    return 1;
  }
  const DefId id = registry->find(*kind, std::string_view(name, length));
  if (id == kInvalidDef) {
    lua_pushnil(state);
  } else {
    lua_pushinteger(state, static_cast<lua_Integer>(id));
  }
  return 1;
}

int defs_key(lua_State* state) {
  const char* kind_name = luaL_checkstring(state, 1);
  const lua_Integer raw_id = luaL_checkinteger(state, 2);
  const Registry* registry = def_registry(state);
  const std::optional<DefKind> kind = def_kind_from_name(kind_name);
  if (registry == nullptr || !kind.has_value() || !is_valid_def_id(raw_id)) {
    lua_pushnil(state);
    return 1;
  }
  const std::optional<DefRef> def = registry->def(*kind, static_cast<DefId>(raw_id));
  if (!def.has_value()) {
    lua_pushnil(state);
    return 1;
  }
  std::visit(
      [state](const auto* pointer) {
        lua_pushlstring(state, pointer->key.data(), pointer->key.size());
      },
      *def);
  return 1;
}

int defs_get(lua_State* state) {
  const char* kind_name = luaL_checkstring(state, 1);
  const Registry* registry = def_registry(state);
  const std::optional<DefKind> kind = def_kind_from_name(kind_name);

  DefId id = kInvalidDef;
  if (registry != nullptr && kind.has_value()) {
    if (lua_type(state, 2) == LUA_TNUMBER) {
      const lua_Integer raw_id = lua_tointeger(state, 2);
      if (is_valid_def_id(raw_id)) {
        id = static_cast<DefId>(raw_id);
      }
    } else if (lua_type(state, 2) == LUA_TSTRING) {
      std::size_t length = 0;
      const char* name = lua_tolstring(state, 2, &length);
      id = registry->find(*kind, std::string_view(name, length));
    }
  }

  std::optional<DefRef> def;
  if (registry != nullptr && kind.has_value() && id != kInvalidDef) {
    def = registry->def(*kind, id);
  }
  if (!def.has_value()) {
    lua_pushnil(state);
    return 1;
  }

  lua_createtable(state, 0, 4);
  std::visit(
      [state, kind](const auto* pointer) {
        const int table = lua_absindex(state, -1);
        lua_pushlstring(state, pointer->key.data(), pointer->key.size());
        lua_setfield(state, table, "key");
        lua_pushlstring(state, pointer->name_key.data(), pointer->name_key.size());
        lua_setfield(state, table, "name_key");
        lua_pushinteger(state, static_cast<lua_Integer>(pointer->id));
        lua_setfield(state, table, "id");
        lua_pushstring(state, def_kind_prefix(*kind));
        lua_setfield(state, table, "kind");
      },
      *def);
  return 1;
}

int defs_exists(lua_State* state) {
  const char* kind_name = luaL_checkstring(state, 1);
  std::size_t length = 0;
  const char* name = luaL_checklstring(state, 2, &length);
  const Registry* registry = def_registry(state);
  const std::optional<DefKind> kind = def_kind_from_name(kind_name);
  const bool exists = registry != nullptr && kind.has_value() &&
                      registry->find(*kind, std::string_view(name, length)) != kInvalidDef;
  lua_pushboolean(state, exists ? 1 : 0);
  return 1;
}

// Ставит в env таблицу `defs`. Функции получают DefView как upvalue, поэтому
// set_def_registry() после загрузки модов тоже виден без перезагрузки.
void install_def_api(lua_State* state, int env, const DefView* view) {
  void* upvalue = const_cast<DefView*>(view);
  lua_newtable(state);
  const int table = lua_absindex(state, -1);

  lua_pushlightuserdata(state, upvalue);
  lua_pushcclosure(state, defs_available, 1);
  lua_setfield(state, table, "available");

  lua_pushlightuserdata(state, upvalue);
  lua_pushcclosure(state, defs_find, 1);
  lua_setfield(state, table, "find");

  lua_pushlightuserdata(state, upvalue);
  lua_pushcclosure(state, defs_key, 1);
  lua_setfield(state, table, "key");

  lua_pushlightuserdata(state, upvalue);
  lua_pushcclosure(state, defs_get, 1);
  lua_setfield(state, table, "get");

  lua_pushlightuserdata(state, upvalue);
  lua_pushcclosure(state, defs_exists, 1);
  lua_setfield(state, table, "exists");

  lua_setfield(state, env, "defs");
}

// Кладёт на стек новую таблицу _ENV мода.
void push_new_sandbox(lua_State* state, const DefView* defs) {
  lua_newtable(state);
  const int env = lua_absindex(state, -1);

  copy_allowed_globals(state, env);

  lua_pushvalue(state, env);
  lua_pushcclosure(state, sandbox_load, 1);
  lua_setfield(state, env, "load");

  lua_pushvalue(state, env);
  lua_setfield(state, env, "_G");

  install_def_api(state, env, defs);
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

// Нормализует путь мода в id и путь к исполняемому .lua (каталог -> init.lua).
// false — ошибка записана в error (вызывающий кладёт её в last_error).
bool resolve_mod_path(std::string_view path, std::string& id, std::string& source,
                      std::string& error) {
  if (path.empty()) {
    error = "lua: empty mod path";
    return false;
  }

  std::error_code ec;
  fs::path target{std::string(path)};
  const bool is_directory = fs::is_directory(target, ec);
  id = is_directory ? target.filename().string() : target.stem().string();
  if (is_directory) {
    target /= "init.lua";
  }
  if (id.empty()) {
    id = target.filename().string();
  }

  source = target.string();
  if (!fs::is_regular_file(target, ec)) {
    error = "lua: mod not found: " + source;
    return false;
  }
  return true;
}

} // namespace

struct LuaModHost::Impl {
  struct ModEntry {
    std::string id;     // имя каталога/файла — для логов
    std::string source; // путь к init.lua/.lua (дедупликация)
    int env_ref = LUA_NOREF;
    fs::file_time_type mtime{}; // mtime исходника на момент загрузки
  };

  struct HookRef {
    std::size_t mod = 0;
    int ref = LUA_NOREF;
  };

  lua_State* state = nullptr;
  std::uint64_t budget = kDefaultInstructionBudget;
  std::string last_error;
  DefView def_view; // read-only view дефов для Lua; borrowed, не владеет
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

  // Исполняет source в свежем _ENV и возвращает registry-ref окружения либо
  // LUA_NOREF. Стек восстанавливается, last_error заполняется только на ошибке.
  int execute_source(const std::string& source) {
    if (state == nullptr) {
      last_error = "lua: cannot create VM";
      return LUA_NOREF;
    }
    const int stack_top = lua_gettop(state);
    if (luaL_loadfilex(state, source.c_str(), "t") != LUA_OK) {
      last_error = "lua: " + source + ": " + pop_error(state);
      lua_settop(state, stack_top);
      return LUA_NOREF;
    }

    push_new_sandbox(state, &def_view);
    const int env_ref = luaL_ref(state, LUA_REGISTRYINDEX);
    lua_rawgeti(state, LUA_REGISTRYINDEX, env_ref);
    if (lua_setupvalue(state, -2, 1) == nullptr) {
      luaL_unref(state, LUA_REGISTRYINDEX, env_ref);
      last_error = "lua: " + source + ": chunk has no _ENV upvalue";
      lua_settop(state, stack_top);
      return LUA_NOREF;
    }

    // Бюджет действует и на init.lua, и на хуки после перезагрузки.
    arm_budget_hook(state, budget);
    const int status = lua_pcall(state, 0, 0, 0);
    disarm_budget_hook(state);
    if (status != LUA_OK) {
      last_error = "lua: " + source + ": " + pop_error(state);
      luaL_unref(state, LUA_REGISTRYINDEX, env_ref);
      lua_settop(state, stack_top);
      return LUA_NOREF;
    }
    lua_settop(state, stack_top);
    return env_ref;
  }

  // Регистрирует функции хуков из _ENV мода (env_ref уже установлен).
  void register_hooks(std::size_t mod_index) {
    if (state == nullptr || mod_index >= mods.size() || mods[mod_index].env_ref == LUA_NOREF) {
      return;
    }
    lua_rawgeti(state, LUA_REGISTRYINDEX, mods[mod_index].env_ref);
    for (const char* hook_name : kHookNames) {
      lua_getfield(state, -1, hook_name);
      if (lua_isfunction(state, -1)) {
        const int ref = luaL_ref(state, LUA_REGISTRYINDEX); // снимает функцию со стека
        hooks[hook_name].push_back(HookRef{mod_index, ref});
      } else {
        lua_pop(state, 1);
      }
    }
    lua_pop(state, 1); // env
  }

  // Снимает все hook-ссылки мода. Векторы остаются (ключи стабильны), пустые
  // безопасны: call_hook по ним ничего не вызывает.
  void unregister_hooks(std::size_t mod_index) {
    for (auto& entry : hooks) {
      std::vector<HookRef>& refs = entry.second;
      const auto removed =
          std::remove_if(refs.begin(), refs.end(), [this, mod_index](const HookRef& hook) {
            if (hook.mod != mod_index) {
              return false;
            }
            if (state != nullptr && hook.ref != LUA_NOREF) {
              luaL_unref(state, LUA_REGISTRYINDEX, hook.ref);
            }
            return true;
          });
      refs.erase(removed, refs.end());
    }
  }

  // Перезагружает мод из уже прочитанного mtime. Новый чанк исполняется до
  // снятия старых ссылок: при ошибке прежняя версия остаётся рабочей.
  bool reload_at(std::size_t mod_index, fs::file_time_type mtime) {
    ModEntry& entry = mods[mod_index];
    const int env_ref = execute_source(entry.source);
    if (env_ref == LUA_NOREF) {
      return false;
    }
    unregister_hooks(mod_index);
    if (entry.env_ref != LUA_NOREF) {
      luaL_unref(state, LUA_REGISTRYINDEX, entry.env_ref);
    }
    entry.env_ref = env_ref;
    entry.mtime = mtime;
    register_hooks(mod_index);
    return true;
  }
};

LuaModHost::LuaModHost() : impl_(std::make_unique<Impl>()) {}

LuaModHost::~LuaModHost() = default;

const std::string& LuaModHost::last_error() const noexcept {
  return impl_->last_error;
}

bool LuaModHost::load_mod(std::string_view path) {
  Impl& impl = *impl_;
  impl.last_error.clear();

  std::string id;
  std::string source;
  std::string error;
  if (!resolve_mod_path(path, id, source, error)) {
    impl.last_error = std::move(error);
    return false;
  }
  for (const Impl::ModEntry& mod : impl.mods) {
    if (mod.source == source) {
      return true; // уже загружен: хуки не дублируем
    }
  }

  const int env_ref = impl.execute_source(source);
  if (env_ref == LUA_NOREF) {
    return false;
  }

  std::error_code ec;
  const fs::file_time_type mtime = fs::last_write_time(source, ec);

  impl.mods.push_back(
      Impl::ModEntry{std::move(id), source, env_ref, ec ? fs::file_time_type{} : mtime});
  impl.register_hooks(impl.mods.size() - 1);
  return true;
}

std::size_t LuaModHost::reload_changed() {
  Impl& impl = *impl_;
  impl.last_error.clear();
  if (impl.state == nullptr) {
    return 0;
  }

  std::size_t reloaded = 0;
  for (std::size_t index = 0; index < impl.mods.size(); ++index) {
    std::error_code ec;
    const fs::file_time_type mtime = fs::last_write_time(impl.mods[index].source, ec);
    if (ec) {
      impl.last_error = "lua: cannot stat mod: " + impl.mods[index].source + ": " + ec.message();
      continue; // прежняя версия остаётся рабочей
    }
    if (mtime == impl.mods[index].mtime) {
      continue;
    }
    if (impl.reload_at(index, mtime)) {
      ++reloaded;
    }
  }
  return reloaded;
}

bool LuaModHost::reload_mod(std::string_view path) {
  Impl& impl = *impl_;
  impl.last_error.clear();

  std::string id;
  std::string source;
  std::string error;
  if (!resolve_mod_path(path, id, source, error)) {
    impl.last_error = std::move(error);
    return false;
  }

  for (std::size_t index = 0; index < impl.mods.size(); ++index) {
    if (impl.mods[index].source != source) {
      continue;
    }
    std::error_code ec;
    const fs::file_time_type mtime = fs::last_write_time(source, ec);
    if (ec) {
      impl.last_error = "lua: cannot stat mod: " + source + ": " + ec.message();
      return false;
    }
    return impl.reload_at(index, mtime);
  }

  impl.last_error = "lua: mod is not loaded: " + source;
  return false;
}

void LuaModHost::set_def_registry(const Registry& registry) {
  impl_->def_view.registry = registry;
  impl_->def_view.enabled = true;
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
