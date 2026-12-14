// tests/modding/example/test_example_mod.cpp — тесты примера мода (M29-MOD-02).
//
// Зона: tests/modding/example/** (AGENTS.md §2). Пример лежит в
// mods/example_crops; тест копирует его во временный каталог, чтобы hot
// reload не менял репозиторий.
//
// Покрытие:
//   * манифест: discover видит id/name/version, data/ прикреплён;
//   * ModLoader::load_with_base(data, mods) даёт новый item и recipe поверх
//     базы, счётчики растут ровно на 2, без дублей;
//   * Lua: scripts/init.lua грузится в sandbox, on_load исполняется при
//     загрузке, on_tick зарегистрирован и вызывается;
//   * hot reload: изменённый scripts/init.lua перезагружается через
//     reload_changed(), старый хук снимается, новые вызовы идут в новую
//     версию, повторный опрос без изменений — 0;
//   * после reload JSON примера по-прежнему грузится поверх базы.
//
// Сборка/запуск:
//   cmake --build build/tasks/M29-MOD-02 --target modding modding_tests -j 2
//   ctest --test-dir build/tasks/M29-MOD-02 -R modding --output-on-failure

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>

#include "lua_mod_host.hpp"
#include "mod_loader.hpp"
#include "registry_store.hpp"
#include "tag_table.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

#ifndef NEON_EXAMPLE_MOD_ROOT
#define NEON_EXAMPLE_MOD_ROOT "mods/example_crops"
#endif

#ifndef NEON_BASE_DATA_ROOT
#define NEON_BASE_DATA_ROOT "data"
#endif

namespace {

namespace fs = std::filesystem;

using nd::DefKind;
using nd::kInvalidDef;
using nd::RegistryStore;
using nd::data::TagTable;
using nd::modding::ModLoader;

// Временный каталог; убирается в деструкторе даже после REQUIRE-провала.
struct TempModDir {
  fs::path path;

  explicit TempModDir(std::string_view name) {
    path = fs::temp_directory_path() / (std::string("neon_example_mod_") + std::string(name));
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

bool copy_tree(const fs::path& source, const fs::path& destination) {
  std::error_code ec;
  fs::copy(source, destination, fs::copy_options::recursive | fs::copy_options::overwrite_existing,
           ec);
  return !ec && fs::is_regular_file(destination / "mod.json");
}

void write_file(const fs::path& path, std::string_view text) {
  std::ofstream stream(path, std::ios::binary | std::ios::trunc);
  stream << text;
}

// Гарантирует смену mtime: грубое разрешение ФС иначе отдаст то же время.
void bump_mtime(const fs::path& path) {
  std::error_code ec;
  const fs::file_time_type current = fs::last_write_time(path, ec);
  REQUIRE_FALSE(ec);
  fs::last_write_time(path, current + std::chrono::seconds(2), ec);
  REQUIRE_FALSE(ec);
}

} // namespace

TEST_CASE("example_crops: manifest and base+mod load add one item and one recipe",
          "[modding][example]") {
  const fs::path base_root(NEON_BASE_DATA_ROOT);
  const fs::path example_root(NEON_EXAMPLE_MOD_ROOT);
  REQUIRE(fs::is_directory(example_root));

  // Изолированный корень модов: тест не зависит от других mods/*.
  TempModDir mods_dir("load");
  REQUIRE(copy_tree(example_root, mods_dir.path / "example_crops"));

  const auto discovered = ModLoader::discover(mods_dir.path);
  REQUIRE(discovered.ok());
  REQUIRE(discovered.mods.size() == 1);
  CHECK(discovered.mods[0].id == "example_crops");
  CHECK(discovered.mods[0].name == "Example Crops");
  CHECK(discovered.mods[0].version == "1.0.0");
  CHECK(discovered.mods[0].data_dir.filename() == "data");

  RegistryStore base_store;
  TagTable base_tags;
  const auto base = ModLoader::load_with_base(base_root, fs::path{}, base_store, base_tags);
  REQUIRE(base.ok());

  RegistryStore mod_store;
  TagTable mod_tags;
  const auto loaded = ModLoader::load_with_base(base_root, mods_dir.path, mod_store, mod_tags);
  REQUIRE(loaded.ok());
  REQUIRE(loaded.order.size() == 1);
  CHECK(loaded.order[0] == "example_crops");
  CHECK(loaded.mods_loaded == 1);
  CHECK(loaded.data_dirs_loaded == 1);

  // Ровно +2 дефа: новый item и новый recipe, без дублей базы.
  CHECK(loaded.defs_loaded == base.defs_loaded + 2);
  CHECK(mod_store.size(DefKind::Recipe) == base_store.size(DefKind::Recipe) + 1);
  CHECK(mod_store.size(DefKind::Item) == base_store.size(DefKind::Item) + 1);

  const nd::Registry registry = mod_store.view();
  CHECK(registry.find("item:mod_wheat_bread") != kInvalidDef);
  CHECK(registry.find("recipe:mod_wheat_bread") != kInvalidDef);
}

TEST_CASE("example_crops: on_load runs and on_tick is callable", "[modding][example]") {
  const fs::path init = fs::path(NEON_EXAMPLE_MOD_ROOT) / "scripts" / "init.lua";
  REQUIRE(fs::is_regular_file(init));

  nd::LuaModHost host;
  REQUIRE(host.load_mod(init.string()));
  CHECK(host.last_error().empty()); // on_load() в конце чанка не упал

  // dt необязателен, затем обычный числовой тик.
  host.call_hook("on_tick", {});
  CHECK(host.last_error().empty());
  host.call_hook("on_tick", nd::LuaArgs{nd::LuaValue{0.05}});
  CHECK(host.last_error().empty());

  // Неверный тип доказывает, что вызов доходит именно до хука примера.
  host.call_hook("on_tick", nd::LuaArgs{nd::LuaValue{std::string("bad")}});
  CHECK(host.last_error().find("numeric dt") != std::string::npos);
}

TEST_CASE("example_crops: hot reload replaces the tick hook without duplicates",
          "[modding][example]") {
  TempModDir temp("reload");
  const fs::path mod_copy = temp.path / "example_crops";
  REQUIRE(copy_tree(fs::path(NEON_EXAMPLE_MOD_ROOT), mod_copy));
  const fs::path init = mod_copy / "scripts" / "init.lua";
  REQUIRE(fs::is_regular_file(init));

  nd::LuaModHost host;
  REQUIRE(host.load_mod(init.string()));
  host.call_hook("on_tick", nd::LuaArgs{nd::LuaValue{0.05}});
  CHECK(host.last_error().empty());
  CHECK(host.reload_changed() == 0);

  write_file(init, "function on_tick()\n  error(\"example_crops: reloaded hook\")\nend\n");
  bump_mtime(init);
  CHECK(host.reload_changed() == 1);
  CHECK(host.last_error().empty());

  // Старый on_tick снят: вызывается только новая версия.
  host.call_hook("on_tick", {});
  CHECK(host.last_error().find("reloaded hook") != std::string::npos);
  CHECK(host.reload_changed() == 0);

  // JSON примера по-прежнему грузится поверх базы: reload затронул только Lua.
  RegistryStore store;
  TagTable tags;
  const auto loaded =
      ModLoader::load_with_base(fs::path(NEON_BASE_DATA_ROOT), temp.path, store, tags);
  REQUIRE(loaded.ok());
  CHECK(store.view().find("recipe:mod_wheat_bread") != kInvalidDef);
}
