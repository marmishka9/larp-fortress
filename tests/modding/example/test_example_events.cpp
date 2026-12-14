// tests/modding/example/test_example_events.cpp — тесты второго примера мода
// (M41-MODDING-03).
//
// Зона: tests/modding/example/** (AGENTS.md §2). Пример лежит в
// mods/example_events; тест копирует оба примера во временный каталог, чтобы
// hot reload не менял репозиторий.
//
// Покрытие:
//   * манифест: discover видит id/name/version, data/ прикреплён;
//   * ModLoader::load_with_base(data, mods) с example_crops + example_events
//     добавляет def'ы обоих модов поверх базы без дублей (+2 и +3);
//   * Lua: scripts/init.lua грузится в sandbox, on_load исполняется при
//     загрузке, on_tick и on_event зарегистрированы и вызываются;
//   * hot reload одного мода не ломает второй: хуки перезагруженного мода
//     заменяются, хуки соседа продолжают работать, JSON обоих грузится;
//
// Сборка/запуск:
//   cmake --build build/tasks/M41-MODDING-03 --target modding modding_tests -j 2
//   ctest --test-dir build/tasks/M41-MODDING-03 -R modding --output-on-failure

#include <chrono>
#include <cstddef>
#include <cstdint>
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

#ifndef NEON_EXAMPLE_EVENTS_ROOT
#define NEON_EXAMPLE_EVENTS_ROOT "mods/example_events"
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
    path = fs::temp_directory_path() / (std::string("neon_example_events_") + std::string(name));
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

TEST_CASE("example_events: manifest and base+two mods add defs without duplicates",
          "[modding][example]") {
  const fs::path base_root(NEON_BASE_DATA_ROOT);
  const fs::path crops_root(NEON_EXAMPLE_MOD_ROOT);
  const fs::path events_root(NEON_EXAMPLE_EVENTS_ROOT);
  REQUIRE(fs::is_directory(events_root));

  // Три изолированных корня: каждый мод отдельно и оба вместе.
  TempModDir crops_dir("crops_only");
  TempModDir events_dir("events_only");
  TempModDir both_dir("both");
  REQUIRE(copy_tree(crops_root, crops_dir.path / "example_crops"));
  REQUIRE(copy_tree(events_root, events_dir.path / "example_events"));
  REQUIRE(copy_tree(crops_root, both_dir.path / "example_crops"));
  REQUIRE(copy_tree(events_root, both_dir.path / "example_events"));

  const auto discovered = ModLoader::discover(both_dir.path);
  REQUIRE(discovered.ok());
  REQUIRE(discovered.mods.size() == 2);
  CHECK(discovered.mods[0].id == "example_crops");
  CHECK(discovered.mods[1].id == "example_events");
  CHECK(discovered.mods[1].name == "Example Events");
  CHECK(discovered.mods[1].version == "1.0.0");
  CHECK(discovered.mods[1].data_dir.filename() == "data");

  RegistryStore base_store;
  TagTable base_tags;
  const auto base = ModLoader::load_with_base(base_root, fs::path{}, base_store, base_tags);
  REQUIRE(base.ok());

  RegistryStore crops_store;
  TagTable crops_tags;
  const auto crops = ModLoader::load_with_base(base_root, crops_dir.path, crops_store, crops_tags);
  REQUIRE(crops.ok());
  CHECK(crops.order.size() == 1);
  CHECK(crops.order[0] == "example_crops");
  CHECK(crops.defs_loaded == base.defs_loaded + 2); // item + recipe
  CHECK(crops_store.size(DefKind::Item) == base_store.size(DefKind::Item) + 1);
  CHECK(crops_store.size(DefKind::Recipe) == base_store.size(DefKind::Recipe) + 1);

  RegistryStore events_store;
  TagTable events_tags;
  const auto events =
      ModLoader::load_with_base(base_root, events_dir.path, events_store, events_tags);
  REQUIRE(events.ok());
  CHECK(events.order.size() == 1);
  CHECK(events.order[0] == "example_events");
  CHECK(events.defs_loaded == base.defs_loaded + 3); // item + recipe + event
  CHECK(events_store.size(DefKind::Item) == base_store.size(DefKind::Item) + 1);
  CHECK(events_store.size(DefKind::Recipe) == base_store.size(DefKind::Recipe) + 1);
  CHECK(events_store.size(DefKind::Event) == base_store.size(DefKind::Event) + 1);

  RegistryStore both_store;
  TagTable both_tags;
  const auto both = ModLoader::load_with_base(base_root, both_dir.path, both_store, both_tags);
  REQUIRE(both.ok());
  REQUIRE(both.order.size() == 2);
  CHECK(both.order[0] == "example_crops");
  CHECK(both.order[1] == "example_events");
  CHECK(both.mods_loaded == 2);
  CHECK(both.data_dirs_loaded == 2);

  // +2 от example_crops и +3 от example_events, без пересечений и дублей.
  CHECK(both.defs_loaded == base.defs_loaded + 5);
  CHECK(both_store.size(DefKind::Item) == base_store.size(DefKind::Item) + 2);
  CHECK(both_store.size(DefKind::Recipe) == base_store.size(DefKind::Recipe) + 2);
  CHECK(both_store.size(DefKind::Event) == base_store.size(DefKind::Event) + 1);

  const nd::Registry registry = both_store.view();
  CHECK(registry.find("item:mod_wheat_bread") != kInvalidDef);
  CHECK(registry.find("recipe:mod_wheat_bread") != kInvalidDef);
  CHECK(registry.find("item:mod_signal_flare") != kInvalidDef);
  CHECK(registry.find("recipe:mod_signal_flare") != kInvalidDef);
  CHECK(registry.find("event:mod_signal_flare") != kInvalidDef);
}

TEST_CASE("example_events: on_load runs and on_tick/on_event are callable", "[modding][example]") {
  const fs::path init = fs::path(NEON_EXAMPLE_EVENTS_ROOT) / "scripts" / "init.lua";
  REQUIRE(fs::is_regular_file(init));

  nd::LuaModHost host;
  REQUIRE(host.load_mod(init.string()));
  CHECK(host.last_error().empty()); // on_load() в конце чанка не упал

  // dt необязателен, затем обычный числовой тик.
  host.call_hook("on_tick", {});
  CHECK(host.last_error().empty());
  host.call_hook("on_tick", nd::LuaArgs{nd::LuaValue{0.05}});
  CHECK(host.last_error().empty());

  // Событие с полным id проходит, неверный тип доказывает вызов хука.
  host.call_hook("on_event", nd::LuaArgs{nd::LuaValue{std::string("event:mod_signal_flare")}});
  CHECK(host.last_error().empty());
  host.call_hook("on_event", nd::LuaArgs{nd::LuaValue{std::int64_t{7}}});
  CHECK(host.last_error().find("example_events: on_event") != std::string::npos);

  // Неверный тип dt доказывает, что вызов доходит именно до on_tick примера.
  host.call_hook("on_tick", nd::LuaArgs{nd::LuaValue{std::string("bad")}});
  CHECK(host.last_error().find("example_events: on_tick") != std::string::npos);
}

TEST_CASE("example_events: hot reload of one mod keeps the other alive", "[modding][example]") {
  const fs::path base_root(NEON_BASE_DATA_ROOT);
  TempModDir temp("reload_both");
  const fs::path mods_root = temp.path / "mods";
  std::error_code ec;
  fs::create_directories(mods_root, ec);
  REQUIRE_FALSE(ec);
  REQUIRE(copy_tree(fs::path(NEON_EXAMPLE_MOD_ROOT), mods_root / "example_crops"));
  REQUIRE(copy_tree(fs::path(NEON_EXAMPLE_EVENTS_ROOT), mods_root / "example_events"));

  const fs::path crops_init = mods_root / "example_crops" / "scripts" / "init.lua";
  const fs::path events_init = mods_root / "example_events" / "scripts" / "init.lua";
  REQUIRE(fs::is_regular_file(crops_init));
  REQUIRE(fs::is_regular_file(events_init));

  nd::LuaModHost host;
  REQUIRE(host.load_mod(crops_init.string()));
  REQUIRE(host.load_mod(events_init.string()));
  host.call_hook("on_tick", nd::LuaArgs{nd::LuaValue{0.05}});
  CHECK(host.last_error().empty());
  CHECK(host.reload_changed() == 0);

  // Перезагружаем только example_events: его on_tick исчезает, on_event новый.
  write_file(events_init, "function on_event()\n  error(\"example_events: reloaded hook\")\nend\n");
  bump_mtime(events_init);
  CHECK(host.reload_changed() == 1);
  CHECK(host.last_error().empty());

  // Сосед example_crops жив: его on_tick всё ещё ловит неверный dt.
  host.call_hook("on_tick", nd::LuaArgs{nd::LuaValue{std::string("bad")}});
  CHECK(host.last_error().find("example_crops: on_tick") != std::string::npos);

  // Новый хук example_events зарегистрирован, старый on_tick снят.
  host.call_hook("on_event", {});
  CHECK(host.last_error().find("example_events: reloaded hook") != std::string::npos);
  CHECK(host.reload_changed() == 0);

  // Обратное направление: перезагрузка example_crops не ломает example_events.
  write_file(crops_init, "function on_tick()\n  error(\"example_crops: reloaded hook\")\nend\n");
  bump_mtime(crops_init);
  CHECK(host.reload_changed() == 1);
  CHECK(host.last_error().empty());

  host.call_hook("on_tick", {});
  CHECK(host.last_error().find("example_crops: reloaded hook") != std::string::npos);
  host.call_hook("on_event", {});
  CHECK(host.last_error().find("example_events: reloaded hook") != std::string::npos);

  // JSON обоих модов по-прежнему грузится поверх базы после reload.
  RegistryStore store;
  TagTable tags;
  const auto loaded = ModLoader::load_with_base(base_root, mods_root, store, tags);
  REQUIRE(loaded.ok());
  CHECK(loaded.order.size() == 2);
  CHECK(store.view().find("item:mod_wheat_bread") != kInvalidDef);
  CHECK(store.view().find("item:mod_signal_flare") != kInvalidDef);
  CHECK(store.view().find("event:mod_signal_flare") != kInvalidDef);
}
