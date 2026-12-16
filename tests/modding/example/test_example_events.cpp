// tests/modding/example/test_example_events.cpp — тесты второго примера мода
// (M41-MODDING-03, M44-MODDING-04).
//
// Зона: tests/modding/example/** (AGENTS.md §2). Пример лежит в
// mods/example_events; тест копирует оба примера во временный каталог, чтобы
// не зависеть от остальных mods/* и не менять репозиторий.
//
// Покрытие:
//   * манифест: discover видит id/name/version, data/ прикреплён;
//   * ModLoader::load_with_base(data, mods) с example_crops + example_events
//     грузится и содержит def'ы обоих модов (loads + defs, без счёта дефов,
//     который ломался бы от правок data/);
//   * Lua: on_load строгий — без set_def_registry загрузка падает громко, с
//     подключённым реестром проходит; on_tick не дублирует проверку дефов;
//     on_event печатает событие;
//   * межмодовый hot reload: в один LuaModHost загружены оба примера; правка
//     init.lua одного перезагружает ровно его (reload_changed() == 1), новый
//     хук срабатывает, старый снят, хук соседа жив — в обе стороны;
//   * read-only defs API на fixtures/probe: exists(item/event) == true,
//     чужой вид и неизвестный kind == false;
//
// Сборка/запуск:
//   cmake --build build/tasks/M44-MODDING-04 --target modding modding_tests -j 2
//   ctest --test-dir build/tasks/M44-MODDING-04 -R modding --output-on-failure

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

#ifndef NEON_MODS_FIXTURES_ROOT
#define NEON_MODS_FIXTURES_ROOT "tests/modding/mods/fixtures"
#endif

namespace {

namespace fs = std::filesystem;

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

TEST_CASE("example_events: example mods load and their defs are present", "[modding][example]") {
  const fs::path base_root(NEON_BASE_DATA_ROOT);
  const fs::path events_root(NEON_EXAMPLE_EVENTS_ROOT);
  REQUIRE(fs::is_directory(events_root));

  // Изолированный корень модов: тест не зависит от других mods/*.
  TempModDir mods_dir("load");
  REQUIRE(copy_tree(fs::path(NEON_EXAMPLE_MOD_ROOT), mods_dir.path / "example_crops"));
  REQUIRE(copy_tree(events_root, mods_dir.path / "example_events"));

  const auto discovered = ModLoader::discover(mods_dir.path);
  REQUIRE(discovered.ok());
  REQUIRE(discovered.mods.size() == 2);
  CHECK(discovered.mods[0].id == "example_crops");
  CHECK(discovered.mods[1].id == "example_events");
  CHECK(discovered.mods[1].name == "Example Events");
  CHECK(discovered.mods[1].version == "1.0.0");
  CHECK(discovered.mods[1].data_dir.filename() == "data");

  RegistryStore store;
  TagTable tags;
  const auto loaded = ModLoader::load_with_base(base_root, mods_dir.path, store, tags);
  REQUIRE(loaded.ok());
  REQUIRE(loaded.order.size() == 2);
  CHECK(loaded.order[0] == "example_crops");
  CHECK(loaded.order[1] == "example_events");
  CHECK(loaded.mods_loaded == 2);
  CHECK(loaded.data_dirs_loaded == 2);

  // Def'ы обоих примеров на месте; счётчики не сравниваем с базой, чтобы
  // правка data/ не ломала тест.
  const nd::Registry registry = store.view();
  CHECK(registry.find("item:mod_wheat_bread") != kInvalidDef);
  CHECK(registry.find("recipe:mod_wheat_bread") != kInvalidDef);
  CHECK(registry.find("item:mod_signal_flare") != kInvalidDef);
  CHECK(registry.find("recipe:mod_signal_flare") != kInvalidDef);
  CHECK(registry.find("event:mod_signal_flare") != kInvalidDef);
}

TEST_CASE("example_events: strict on_load needs defs and hooks are callable",
          "[modding][example]") {
  const fs::path events_root(NEON_EXAMPLE_EVENTS_ROOT);
  const fs::path events_init = events_root / "scripts" / "init.lua";
  REQUIRE(fs::is_regular_file(events_init));

  // Без set_def_registry строгий on_load падает громко, а не молчит.
  nd::LuaModHost bare;
  CHECK_FALSE(bare.load_mod(events_init.string()));
  CHECK(bare.last_error().find("defs registry is not available") != std::string::npos);

  // С подключённым реестром и загруженной data/ мод проходит on_load.
  TempModDir mods_dir("strict");
  REQUIRE(copy_tree(events_root, mods_dir.path / "example_events"));
  RegistryStore store;
  TagTable tags;
  const auto loaded =
      ModLoader::load_with_base(fs::path(NEON_BASE_DATA_ROOT), mods_dir.path, store, tags);
  REQUIRE(loaded.ok());
  REQUIRE(store.view().find("item:mod_signal_flare") != kInvalidDef);
  REQUIRE(store.view().find("event:mod_signal_flare") != kInvalidDef);

  nd::LuaModHost host;
  host.set_def_registry(store.view());
  REQUIRE(host.load_mod(events_init.string()));
  CHECK(host.last_error().empty());

  // dt необязателен; проверка defs осталась в on_load и здесь не дублируется.
  host.call_hook("on_tick", {});
  CHECK(host.last_error().empty());
  host.call_hook("on_tick", nd::LuaArgs{nd::LuaValue{0.05}});
  CHECK(host.last_error().empty());

  // Неверный тип доказывает, что вызов доходит именно до on_tick примера.
  host.call_hook("on_tick", nd::LuaArgs{nd::LuaValue{std::string("bad")}});
  CHECK(host.last_error().find("example_events: on_tick") != std::string::npos);

  // on_event печатает событие и не падает на строках.
  host.call_hook("on_event", nd::LuaArgs{nd::LuaValue{std::string("event:mod_signal_flare")}});
  CHECK(host.last_error().empty());
  host.call_hook("on_event", nd::LuaArgs{nd::LuaValue{std::int64_t{7}}});
  CHECK(host.last_error().find("example_events: on_event") != std::string::npos);
}

TEST_CASE("example_events: hot reload of one mod keeps the other alive", "[modding][example]") {
  // В один LuaModHost загружены оба примера: reload одного не должен снимать
  // и не должен оставлять старые хуки. Проверяем оба направления.
  TempModDir temp("cross_reload");
  const fs::path crops_copy = temp.path / "example_crops";
  const fs::path events_copy = temp.path / "example_events";
  REQUIRE(copy_tree(fs::path(NEON_EXAMPLE_MOD_ROOT), crops_copy));
  REQUIRE(copy_tree(fs::path(NEON_EXAMPLE_EVENTS_ROOT), events_copy));

  RegistryStore store;
  TagTable tags;
  const auto loaded =
      ModLoader::load_with_base(fs::path(NEON_BASE_DATA_ROOT), temp.path, store, tags);
  REQUIRE(loaded.ok());

  const fs::path crops_init = crops_copy / "scripts" / "init.lua";
  const fs::path events_init = events_copy / "scripts" / "init.lua";
  REQUIRE(fs::is_regular_file(crops_init));
  REQUIRE(fs::is_regular_file(events_init));

  nd::LuaModHost host;
  host.set_def_registry(store.view());
  REQUIRE(host.load_mod(crops_init.string()));
  REQUIRE(host.load_mod(events_init.string()));
  CHECK(host.last_error().empty());
  CHECK(host.reload_changed() == 0);

  // Исходные хуки обоих примеров работают.
  host.call_hook("on_event", nd::LuaArgs{nd::LuaValue{std::string("event:mod_signal_flare")}});
  CHECK(host.last_error().empty());
  host.call_hook("on_tick", nd::LuaArgs{nd::LuaValue{0.05}});
  CHECK(host.last_error().empty());

  // Направление 1: правим example_events, сосед example_crops жив.
  // Новый чанк намеренно не определяет on_tick — так видно, что старый
  // on_tick снят, а не остался висеть рядом с новым окружением.
  write_file(events_init, R"LUA(
function on_event(name)
  if type(name) ~= "string" then
    error("example_events: on_event expects a string event id")
  end
  error("example_events: reloaded event")
end
)LUA");
  bump_mtime(events_init);
  CHECK(host.reload_changed() == 1);
  CHECK(host.last_error().empty());

  // Новый on_event срабатывает (старый молча печатал — теперь ошибка).
  host.call_hook("on_event", nd::LuaArgs{nd::LuaValue{std::string("event:mod_signal_flare")}});
  CHECK(host.last_error().find("reloaded event") != std::string::npos);

  // Старый on_tick events снят: нечисловой dt ловит только сосед crops,
  // и его последняя ошибка не перетирается сообщением events.
  host.call_hook("on_tick", nd::LuaArgs{nd::LuaValue{std::string("bad")}});
  CHECK(host.last_error().find("example_crops: on_tick expects a numeric dt") != std::string::npos);
  CHECK(host.last_error().find("example_events") == std::string::npos);

  // Обычный тик соседа после reload проходит без ошибок.
  host.call_hook("on_tick", nd::LuaArgs{nd::LuaValue{0.05}});
  CHECK(host.last_error().empty());
  CHECK(host.reload_changed() == 0);

  // Направление 2: правим example_crops, events жив.
  write_file(crops_init, R"LUA(
function on_tick(dt)
  if dt ~= nil and type(dt) ~= "number" then
    error("example_crops: on_tick expects a numeric dt")
  end
  error("example_crops: reloaded hook")
end
)LUA");
  bump_mtime(crops_init);
  CHECK(host.reload_changed() == 1);
  CHECK(host.last_error().empty());

  // Новый on_tick crops срабатывает.
  host.call_hook("on_tick", {});
  CHECK(host.last_error().find("example_crops: reloaded hook") != std::string::npos);

  // Сосед events не потерял свой on_event: ошибка новой версии events жива.
  host.call_hook("on_event", nd::LuaArgs{nd::LuaValue{std::string("event:mod_signal_flare")}});
  CHECK(host.last_error().find("reloaded event") != std::string::npos);
  CHECK(host.reload_changed() == 0);
}

TEST_CASE("example_events: defs API exposes items and events, not other kinds",
          "[modding][example]") {
  // Probe-мод живёт в fixtures: тест не зависит от редактируемых mods/*.
  const fs::path probe_root = fs::path(NEON_MODS_FIXTURES_ROOT) / "defs_probe" / "mods";
  RegistryStore store;
  TagTable tags;
  const auto loaded = ModLoader::load_all(probe_root, store, tags);
  REQUIRE(loaded.ok());
  CHECK(store.view().find("item:probe_widget") != kInvalidDef);
  CHECK(store.view().find("event:probe_event") != kInvalidDef);

  TempModDir directory("defs_probe");
  write_file(directory.path / "init.lua", R"LUA(
function on_tick()
  if defs.available() then error("defs available before set_def_registry") end
end

function on_event()
  if not defs.available() then error("defs unavailable after set_def_registry") end

  if not defs.exists("item", "probe_widget") then error("item not found") end
  if not defs.exists("event", "probe_event") then error("event not found") end
  if defs.exists("item", "probe_event") then error("event visible as item") end
  if defs.exists("event", "probe_widget") then error("item visible as event") end
  if defs.exists("creature", "probe_widget") then error("foreign kind matched") end
  if defs.exists("bogus", "probe_widget") then error("unknown kind matched") end

  local widget = defs.get("item", "probe_widget")
  if widget == nil or widget.key ~= "item:probe_widget" then error("get(item) failed") end
  local event = defs.get("event", "probe_event")
  if event == nil or event.kind ~= "event" then error("get(event) failed") end
  if defs.get("item", "probe_event") ~= nil then error("foreign kind get returned a def") end
end
)LUA");

  nd::LuaModHost host;
  REQUIRE(host.load_mod(directory.path.string()));

  // До set_def_registry API честно говорит «нет».
  host.call_hook("on_tick", {});
  CHECK(host.last_error().empty());

  // После подключения видны item и event, чужие виды — нет.
  host.set_def_registry(store.view());
  host.call_hook("on_event", {});
  CHECK(host.last_error().empty());
}
