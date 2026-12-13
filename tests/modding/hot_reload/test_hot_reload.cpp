// tests/modding/hot_reload/test_hot_reload.cpp — тесты задачи M10-MOD-03.
//
// Зона: tests/modding/hot_reload/** (AGENTS.md §2). Моды пишутся во временный
// каталог (std::filesystem::temp_directory_path), репозиторий не меняется.
//
// Покрытие:
//   * hot reload по mtime: изменённый init.lua перезагружается без рестарта,
//     старые hook-ссылки снимаются (ошибка старого хука больше не срабатывает),
//     новые хуки регистрируются; повторный опрос без изменений — 0;
//   * ошибка Lua при перезагрузке: last_error с путём, прежняя версия мода
//     остаётся рабочей, после исправления reload снова проходит;
//   * instruction budget сохраняется после reload: зацикленный хук обрывается
//     и после перезагрузки, снятие лимита возвращает работу;
//   * демо-мод из fixtures копируется, загружается, правится, перезагружается
//     и снова вызывает hook;
//   * read-only API дефов: defs.available/find/key/get/exists, id/полный ключ/
//     имя, неизвестный kind/id -> nil, мутаторов нет, get() отдаёт копию;
//   * без set_def_registry: defs.available() == false, find() -> nil;
//     API подключается и после загрузки мода (upvalue видит новый registry).
//
// Сборка/запуск:
//   cmake --build build/tasks/M10-MOD-03 --target modding modding_tests -j
//   ctest --test-dir build/tasks/M10-MOD-03 -R modding --output-on-failure

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include "lua_mod_host.hpp"
#include "registry_store.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

#ifndef NEON_MODS_FIXTURES
#define NEON_MODS_FIXTURES "tests/modding/hot_reload/fixtures"
#endif

namespace {

namespace fs = std::filesystem;

// Временный каталог мода; убирается в деструкторе даже после REQUIRE-провала.
struct TempModDir {
  fs::path path;

  explicit TempModDir(std::string_view name) {
    path = fs::temp_directory_path() / (std::string("neon_modding_reload_") + std::string(name));
    std::error_code ec;
    fs::remove_all(path, ec);
    fs::create_directories(path, ec);
  }

  ~TempModDir() {
    std::error_code ec;
    fs::remove_all(path, ec);
  }

  TempModDir(const TempModDir&) = delete;
  TempModDir& operator=(const TempModDir&) = delete;
};

void write_file(const fs::path& path, std::string_view text) {
  std::ofstream stream(path, std::ios::binary | std::ios::trunc);
  stream << text;
}

// Гарантирует смену mtime: файловые системы с грубым разрешением иначе могут
// отдать то же время, что и при загрузке.
void bump_mtime(const fs::path& path) {
  std::error_code ec;
  const fs::file_time_type current = fs::last_write_time(path, ec);
  REQUIRE_FALSE(ec);
  fs::last_write_time(path, current + std::chrono::seconds(2), ec);
  REQUIRE_FALSE(ec);
}

bool copy_demo_mod(const fs::path& destination) {
  std::error_code ec;
  fs::copy(fs::path(NEON_MODS_FIXTURES) / "example_hot_reload", destination,
           fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
  return !ec;
}

} // namespace

TEST_CASE("modding hot reload: mtime change replaces hooks without duplicates",
          "[modding][hot_reload]") {
  TempModDir directory("hooks");
  const fs::path file = directory.path / "init.lua";
  write_file(file, R"LUA(
function on_tick()
  error("stale hook")
end
function on_event()
  events = (events or 0) + 1
end
)LUA");

  nd::LuaModHost host;
  REQUIRE(host.load_mod(directory.path.string()));
  REQUIRE(host.last_error().empty());

  host.call_hook("on_tick", {});
  REQUIRE(host.last_error().find("stale hook") != std::string::npos);

  // Ничего не менялось — reload_changed() не трогает мод и не копит ошибки.
  CHECK(host.reload_changed() == 0);
  CHECK(host.last_error().empty());

  write_file(file, R"LUA(
function on_job()
  error("fresh hook")
end
)LUA");
  bump_mtime(file);
  CHECK(host.reload_changed() == 1);
  CHECK(host.last_error().empty());

  // Старый on_tick снят: прежней ошибки больше нет. Новое _ENV дало on_job.
  host.call_hook("on_tick", {});
  CHECK(host.last_error().empty());
  host.call_hook("on_job", {});
  CHECK(host.last_error().find("fresh hook") != std::string::npos);

  // Повторный опрос без изменений — ноль перезагрузок (mtime обновлён).
  CHECK(host.reload_changed() == 0);
}

TEST_CASE("modding hot reload: lua error keeps the old mod alive", "[modding][hot_reload]") {
  TempModDir directory("broken");
  const fs::path file = directory.path / "init.lua";
  write_file(file, R"LUA(
function on_tick()
  error("old version alive")
end
)LUA");

  nd::LuaModHost host;
  REQUIRE(host.load_mod(directory.path.string()));
  host.call_hook("on_tick", {});
  REQUIRE(host.last_error().find("old version alive") != std::string::npos);

  // Синтаксическая ошибка: reload провалился с понятной ошибкой, старые хуки живы.
  write_file(file, "function on_tick( end\n");
  bump_mtime(file);
  CHECK(host.reload_changed() == 0);
  REQUIRE_FALSE(host.last_error().empty());
  CHECK(host.last_error().find("init.lua") != std::string::npos);

  host.call_hook("on_tick", {});
  CHECK(host.last_error().find("old version alive") != std::string::npos);

  CHECK_FALSE(host.reload_mod(directory.path.string()));
  CHECK_FALSE(host.last_error().empty());

  // Исправленный файл снова перезагружается и заменяет хук.
  write_file(file, R"LUA(
function on_tick()
  error("new version")
end
)LUA");
  bump_mtime(file);
  CHECK(host.reload_changed() == 1);
  CHECK(host.last_error().empty());

  host.call_hook("on_tick", {});
  CHECK(host.last_error().find("new version") != std::string::npos);
}

TEST_CASE("modding hot reload: instruction budget survives reload", "[modding][hot_reload]") {
  TempModDir directory("budget");
  const fs::path file = directory.path / "init.lua";
  write_file(file, R"LUA(
work = 0
function on_tick()
  work = work + 1
end
)LUA");

  nd::LuaModHost host;
  host.set_instruction_budget(1000);
  REQUIRE(host.load_mod(directory.path.string()));
  host.call_hook("on_tick", {});
  REQUIRE(host.last_error().empty());

  // После reload бюджет тот же: зацикленный хук обязан оборваться.
  write_file(file, R"LUA(
function on_tick()
  while true do end
end
)LUA");
  bump_mtime(file);
  CHECK(host.reload_changed() == 1);
  CHECK(host.last_error().empty());

  using SteadyClock = std::chrono::steady_clock;
  const SteadyClock::time_point started = SteadyClock::now();
  host.call_hook("on_tick", {});
  const auto elapsed_ms =
      std::chrono::duration_cast<std::chrono::milliseconds>(SteadyClock::now() - started).count();
  CHECK(host.last_error().find("instruction budget") != std::string::npos);
  CHECK(elapsed_ms < 5000);

  // Снятие лимита действует и на перезагруженный код.
  host.set_instruction_budget(1'000'000);
  write_file(file, R"LUA(
work = 0
function on_tick()
  for i = 1, 2000 do
    work = work + 1
  end
end
)LUA");
  bump_mtime(file);
  CHECK(host.reload_changed() == 1);
  host.call_hook("on_tick", {});
  CHECK(host.last_error().empty());

  // Малый бюджет, установленный до reload, снова применяется после него.
  host.set_instruction_budget(1000);
  write_file(file, R"LUA(
function on_tick()
  while true do end
end
)LUA");
  bump_mtime(file);
  CHECK(host.reload_changed() == 1);
  host.call_hook("on_tick", {});
  CHECK(host.last_error().find("instruction budget") != std::string::npos);
}

TEST_CASE("modding hot reload: demo mod reloads and fires hook again", "[modding][hot_reload]") {
  TempModDir directory("demo");
  REQUIRE(copy_demo_mod(directory.path));
  const fs::path file = directory.path / "init.lua";
  REQUIRE(fs::is_regular_file(file));

  nd::LuaModHost host;
  REQUIRE(host.load_mod(directory.path.string()));
  REQUIRE(host.last_error().empty());

  // Без set_def_registry демо-мод не падает: defs.available() == false.
  host.call_hook("on_tick", {});
  CHECK(host.last_error().empty());
  CHECK(host.reload_changed() == 0);

  write_file(file, R"LUA(
function on_event()
  error("demo hook after reload")
end
)LUA");
  bump_mtime(file);
  CHECK(host.reload_changed() == 1);
  CHECK(host.last_error().empty());

  host.call_hook("on_event", {});
  CHECK(host.last_error().find("demo hook after reload") != std::string::npos);
}

TEST_CASE("modding lua defs: read-only lookup by kind, id and name", "[modding][hot_reload]") {
  nd::RegistryStore store;
  nd::ItemDef item;
  item.key = "item:widget";
  item.name_key = "item.widget";
  store.add_item(std::move(item));

  nd::MaterialDef steel;
  steel.key = "material:steel";
  steel.name_key = "material.steel";
  steel.density_kg_m3 = 7850.0f;
  store.add_material(std::move(steel));
  store.finalize();

  TempModDir directory("defs");
  write_file(directory.path / "init.lua", R"LUA(
function on_event()
  if not defs.available() then error("defs unavailable") end

  local steel = defs.find("material", "steel")
  if steel == nil then error("find(steel) failed") end
  if defs.find("material", "material:steel") ~= steel then
    error("full key lookup failed")
  end
  if defs.key("material", steel) ~= "material:steel" then error("key failed") end

  local info = defs.get("material", steel)
  if info == nil then error("get(id) failed") end
  if info.key ~= "material:steel" then error("get key: " .. tostring(info.key)) end
  if info.name_key ~= "material.steel" then error("get name_key") end
  if info.kind ~= "material" then error("get kind") end
  if info.id ~= steel then error("get id") end

  local widget = defs.get("item", "widget")
  if widget == nil or widget.key ~= "item:widget" then error("get(item name) failed") end
  if defs.exists("item", "widget") ~= true then error("exists true failed") end
  if defs.exists("item", "missing") ~= false then error("exists false failed") end
  if defs.find("bogus", "x") ~= nil then error("unknown kind accepted") end
  if defs.get("material", 9999) ~= nil then error("unknown id accepted") end

  for _, name in ipairs({"add", "set", "remove", "save", "write", "reload"}) do
    if defs[name] ~= nil then error("mutator exposed: " .. name) end
  end

  -- get() отдаёт копию: правка таблицы не меняет реестр.
  info.key = "material:changed"
  if defs.key("material", steel) ~= "material:steel" then error("registry mutated") end
end
)LUA");

  nd::LuaModHost host;
  REQUIRE(host.load_mod(directory.path.string()));
  // API подключается после загрузки: defs-функции читают актуальный Registry.
  host.set_def_registry(store.view());

  host.call_hook("on_event", {});
  CHECK(host.last_error().empty());
}

TEST_CASE("modding lua defs: unavailable without a registry", "[modding][hot_reload]") {
  TempModDir directory("no_defs");
  write_file(directory.path / "init.lua", R"LUA(
function on_event()
  if defs.available() then error("defs unexpectedly available") end
  if defs.find("item", "widget") ~= nil then error("find returned a def") end
  if defs.exists("item", "widget") ~= false then error("exists returned true") end
end
)LUA");

  nd::LuaModHost host;
  REQUIRE(host.load_mod(directory.path.string()));
  host.call_hook("on_event", {});
  CHECK(host.last_error().empty());
}
