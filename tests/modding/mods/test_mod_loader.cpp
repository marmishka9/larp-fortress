// tests/modding/mods — тесты загрузчика JSON-модов (M10-MODS-01).
//
// Зона: tests/modding/mods/** (AGENTS.md §2). Файл подключается автоматически
// через tests/CMakeLists.txt (GLOB tests/*/*/CMakeLists.txt).
//
// Покрытие:
//   * discover: два валидных манифеста, порядок по имени каталога;
//   * resolve_order: зависимость base <- extension, детерминированный порядок;
//   * ошибки: цикл, неизвестная зависимость, дубль id, битый JSON,
//     отсутствующее поле;
//   * load_all: def'ы обоих модов попадают в Registry (порядок и накопление);
//   * load_all: битый JSON в data/ мода -> ошибка с id мода, store не тронут;
//   * нет модов / нет каталога -> пустой результат без падения;
//   * непустой target store -> ошибка, store не меняется.
//
// Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии,
// иначе встроенный mini-раннер.
//
// Собирать: cmake --build build/tasks/M10-MODS-01 --target modding_mods_tests
// Тест:     ctest --test-dir build/tasks/M10-MODS-01 -R modding_mods

#include <algorithm>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "mod_loader.hpp"
#include "mod_manifest.hpp"
#include "registry_store.hpp"
#include "tag_table.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

#ifndef NEON_MODS_FIXTURES
#define NEON_MODS_FIXTURES "tests/modding/mods/fixtures"
#endif

namespace {

namespace fs = std::filesystem;
using nd::DefKind;
using nd::ItemDef;
using nd::kInvalidDef;
using nd::RegistryStore;
using nd::data::TagTable;
using nd::modding::ModIssue;
using nd::modding::ModLoader;

fs::path fixture(const char* name) {
  return fs::path(NEON_MODS_FIXTURES) / name;
}

bool has_error_field(const std::vector<ModIssue>& errors, const std::string& field) {
  return std::any_of(errors.begin(), errors.end(),
                     [&field](const ModIssue& issue) { return issue.field == field; });
}

bool any_message_contains(const std::vector<ModIssue>& errors, const std::string& needle) {
  return std::any_of(errors.begin(), errors.end(), [&needle](const ModIssue& issue) {
    return issue.message.find(needle) != std::string::npos;
  });
}

} // namespace

TEST_CASE("discover: два манифеста в порядке каталогов", "[modding][mods]") {
  const auto result = ModLoader::discover(fixture("two_mods/mods"));

  REQUIRE(result.ok());
  REQUIRE(result.errors.empty());
  REQUIRE(result.mods.size() == 2);

  CHECK(result.mods[0].id == "base");
  CHECK(result.mods[0].name == "Base Content");
  CHECK(result.mods[0].version == "1.0.0");
  CHECK(result.mods[0].dependencies.empty());
  CHECK(result.mods[0].data_dir.filename() == "data");

  CHECK(result.mods[1].id == "extension");
  CHECK(result.mods[1].version == "1.2.0");
  REQUIRE(result.mods[1].dependencies.size() == 1);
  CHECK(result.mods[1].dependencies[0] == "base");
}

TEST_CASE("resolve_order: зависимость ставит base перед extension", "[modding][mods]") {
  const auto discovered = ModLoader::discover(fixture("two_mods/mods"));
  REQUIRE(discovered.ok());

  const auto order = ModLoader::resolve_order(discovered.mods);

  REQUIRE(order.ok());
  REQUIRE(order.order.size() == 2);
  CHECK(order.order[0] == "base");
  CHECK(order.order[1] == "extension");
  REQUIRE(order.ordered.size() == 2);
  CHECK(order.ordered[0].id == "base");
  CHECK(order.ordered[1].id == "extension");
}

TEST_CASE("resolve_order: цикл зависимостей — ошибка", "[modding][mods]") {
  const auto discovered = ModLoader::discover(fixture("cycle/mods"));
  REQUIRE(discovered.ok()); // манифесты валидны, проблема только в графе

  const auto order = ModLoader::resolve_order(discovered.mods);

  REQUIRE_FALSE(order.ok());
  CHECK(order.order.empty());
  CHECK(order.ordered.empty());
  CHECK(any_message_contains(order.errors, "cycle"));
}

TEST_CASE("resolve_order: неизвестная зависимость — ошибка", "[modding][mods]") {
  const auto discovered = ModLoader::discover(fixture("unknown_dep/mods"));
  REQUIRE(discovered.ok());

  const auto order = ModLoader::resolve_order(discovered.mods);

  REQUIRE_FALSE(order.ok());
  CHECK(any_message_contains(order.errors, "unknown dependency"));
  CHECK(has_error_field(order.errors, "dependencies"));
}

TEST_CASE("discover: дубль id — ошибка", "[modding][mods]") {
  const auto result = ModLoader::discover(fixture("duplicate_id/mods"));

  REQUIRE_FALSE(result.ok());
  REQUIRE(result.mods.size() == 1); // второй манифест с тем же id отброшен
  CHECK(result.mods[0].id == "shared");
  CHECK(any_message_contains(result.errors, "duplicate"));
  CHECK(has_error_field(result.errors, "id"));
}

TEST_CASE("discover: битый JSON и отсутствующее поле — ошибки", "[modding][mods]") {
  const auto broken = ModLoader::discover(fixture("broken_manifest/mods"));
  REQUIRE_FALSE(broken.ok());
  CHECK(broken.mods.empty());
  CHECK(any_message_contains(broken.errors, "invalid JSON"));

  const auto incomplete = ModLoader::discover(fixture("missing_field/mods"));
  REQUIRE_FALSE(incomplete.ok());
  CHECK(incomplete.mods.empty());
  CHECK(has_error_field(incomplete.errors, "name"));
}

TEST_CASE("load_all: def'ы двух модов накапливаются в Registry", "[modding][mods]") {
  RegistryStore store;
  TagTable tags;

  const auto result = ModLoader::load_all(fixture("two_mods/mods"), store, tags);

  REQUIRE(result.ok());
  REQUIRE(result.order.size() == 2);
  CHECK(result.order[0] == "base");
  CHECK(result.order[1] == "extension");
  CHECK(result.mods_loaded == 2);
  CHECK(result.data_dirs_loaded == 2);
  CHECK(result.defs_loaded == 2);

  const nd::Registry registry = store.view();
  CHECK(registry.find("item:base_widget") != kInvalidDef);
  CHECK(registry.find("item:ext_widget") != kInvalidDef);
  CHECK(store.size(DefKind::Item) == 2);
  CHECK(tags.find("tag:metal") != TagTable::kNoTag);
  CHECK(tags.find("tag:modded") != TagTable::kNoTag);
}

TEST_CASE("load_all: битый JSON в data/ мода — ошибка с id мода", "[modding][mods]") {
  RegistryStore store;
  TagTable tags;

  const auto result = ModLoader::load_all(fixture("bad_def/mods"), store, tags);

  REQUIRE_FALSE(result.ok());
  REQUIRE_FALSE(result.errors.empty());
  CHECK(result.errors[0].mod == "broken_data");
  CHECK(any_message_contains(result.errors, "invalid JSON"));
  CHECK(store.size() == 0); // store не тронут
}

TEST_CASE("load_all: нет модов — пустой результат без падения", "[modding][mods]") {
  const auto discovered = ModLoader::discover(fixture("empty/mods"));
  REQUIRE(discovered.ok());
  CHECK(discovered.mods.empty());

  const auto missing_root = ModLoader::discover(fixture("no_such_mods_root"));
  REQUIRE(missing_root.ok());
  CHECK(missing_root.mods.empty());

  RegistryStore store;
  TagTable tags;
  const auto result = ModLoader::load_all(fixture("empty/mods"), store, tags);
  REQUIRE(result.ok());
  CHECK(result.order.empty());
  CHECK(result.mods_loaded == 0);
  CHECK(result.defs_loaded == 0);
  CHECK(store.size() == 0);
}

TEST_CASE("load_into: непустой target store — ошибка, store не меняется", "[modding][mods]") {
  RegistryStore store;
  TagTable tags;
  ItemDef existing;
  existing.key = "item:existing";
  existing.name_key = "item.existing";
  store.add_item(std::move(existing));
  store.finalize();

  const auto result = ModLoader::load_all(fixture("two_mods/mods"), store, tags);

  REQUIRE_FALSE(result.ok());
  CHECK(any_message_contains(result.errors, "not empty"));
  CHECK(store.size() == 1);
}
