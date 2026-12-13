// tests/data/loader/test_hot_reload.cpp — hot reload дефов (M2-DATA-03).
//
// Зона: tests/data/loader/** (AGENTS.md §2).
//
// Покрытие:
//   * первый poll() грузит набор, повторный без изменений не перезагружает;
//   * изменённый файл перезагружается, DefId/размер набора не ломаются;
//   * touch (mtime без изменения содержимого) не вызывает перезагрузку;
//   * битый JSON откатывается: live store/tags и прежний Registry остаются
//     валидными, возвращается ошибка; после исправления reload проходит;
//   * добавление и удаление файла подхватываются;
//   * 245+ дефов грузятся и перезагружаются в бюджете <250 мс Debug.
//
// Фреймворк тот же, что у остальных тестов зоны: Catch2 при наличии, иначе
// встроенный mini-раннер.
//
// Собирать: cmake --build build/tasks/M2-DATA-03 --target data_loader_tests
// Тест:     ctest --test-dir build/tasks/M2-DATA-03 -R data_loader
// Формат:   clang-format

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include "hot_reloader.hpp"
#include "registry_store.hpp"
#include "tag_table.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

#ifndef NEON_LOADER_FIXTURES
#define NEON_LOADER_FIXTURES "tests/data/loader/fixtures"
#endif

namespace {

namespace fs = std::filesystem;
using nd::DefId;
using nd::DefKind;
using nd::kInvalidDef;
using nd::Registry;
using nd::RegistryStore;
using nd::data::HotReloader;
using nd::data::HotReloadResult;
using nd::data::LoadResult;
using nd::data::TagTable;

fs::path fixtures() {
  return fs::path(NEON_LOADER_FIXTURES);
}

// Временный каталог: уникальный на процесс/тест, удаляется в деструкторе.
class TempDir {
public:
  TempDir() {
    static std::atomic<unsigned> counter{0};
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    path_ = fs::temp_directory_path() /
            ("nd_hotreload_" + std::to_string(stamp) + "_" + std::to_string(counter++));
    std::error_code error;
    fs::remove_all(path_, error);
    fs::create_directories(path_, error);
    REQUIRE_FALSE(static_cast<bool>(error));
  }

  ~TempDir() {
    std::error_code error;
    fs::remove_all(path_, error);
  }

  TempDir(const TempDir&) = delete;
  TempDir& operator=(const TempDir&) = delete;

  [[nodiscard]] const fs::path& path() const noexcept {
    return path_;
  }

private:
  fs::path path_;
};

void copy_good_fixture(const fs::path& target) {
  std::error_code error;
  fs::copy(fixtures() / "good", target, fs::copy_options::recursive, error);
  REQUIRE_FALSE(static_cast<bool>(error));
}

void write_text(const fs::path& path, std::string_view text) {
  fs::create_directories(path.parent_path());
  std::ofstream stream(path, std::ios::binary | std::ios::trunc);
  stream.write(text.data(), static_cast<std::streamsize>(text.size()));
  stream.close();
  REQUIRE_FALSE(stream.fail());
}

void bump_mtime(const fs::path& path) {
  std::error_code error;
  const fs::file_time_type current = fs::last_write_time(path, error);
  REQUIRE_FALSE(static_cast<bool>(error));
  fs::last_write_time(path, current + std::chrono::seconds(2), error);
  REQUIRE_FALSE(static_cast<bool>(error));
}

void check_ok(const LoadResult& result) {
  if (!result.ok()) {
    std::fprintf(stderr, "load failed:\n%s\n", result.format_errors().c_str());
  }
  REQUIRE(result.ok());
}

} // namespace

TEST_CASE("data_loader_hot: unchanged files do not reload", "[data_loader]") {
  TempDir temp;
  copy_good_fixture(temp.path());

  RegistryStore store;
  TagTable tags;
  HotReloader reloader(temp.path());

  const HotReloadResult first = reloader.poll(store, tags);
  check_ok(first.load);
  CHECK(first.changed);
  CHECK(first.reloaded);
  CHECK(first.ok());
  CHECK(reloader.has_snapshot());
  CHECK(reloader.tracked_files() == first.load.files_seen);
  CHECK(store.size() == first.load.defs_loaded);

  const std::size_t defs = store.size();
  const DefId berry = store.view().find("item:berry");
  REQUIRE(berry != kInvalidDef);

  const HotReloadResult second = reloader.poll(store, tags);
  CHECK_FALSE(second.changed);
  CHECK_FALSE(second.reloaded);
  CHECK(second.ok());
  CHECK(second.load.defs_loaded == 0u); // загрузка не запускалась
  CHECK(store.size() == defs);
  CHECK(store.view().find("item:berry") == berry);
}

TEST_CASE("data_loader_hot: modified file reloads without changing ids", "[data_loader]") {
  TempDir temp;
  copy_good_fixture(temp.path());

  RegistryStore store;
  TagTable tags;
  HotReloader reloader(temp.path());
  check_ok(reloader.poll(store, tags).load);

  const std::size_t defs = store.size();
  const DefId berry = store.view().find("item:berry");
  REQUIRE(berry != kInvalidDef);
  const nd::ItemDef* before = store.view().item(berry);
  REQUIRE(before != nullptr);
  CHECK(std::abs(before->mass_kg - 0.01f) < 1e-6f);

  const fs::path berry_file = temp.path() / "items" / "berry.json";
  write_text(berry_file, R"({
  "schema_version": 1,
  "id": "item:berry",
  "name_key": "item.berry",
  "category": "food",
  "mass_kg": 0.42,
  "volume_l": 0.01,
  "stack_max": 100,
  "tags": ["tag:food"]
})");
  bump_mtime(berry_file);

  const HotReloadResult result = reloader.poll(store, tags);
  check_ok(result.load);
  CHECK(result.changed);
  CHECK(result.reloaded);
  CHECK(result.ok());
  CHECK(store.size() == defs);
  CHECK(store.view().find("item:berry") == berry);
  const nd::ItemDef* after = store.view().item(berry);
  REQUIRE(after != nullptr);
  CHECK(std::abs(after->mass_kg - 0.42f) < 1e-6f);
}

TEST_CASE("data_loader_hot: mtime-only change does not reload", "[data_loader]") {
  TempDir temp;
  copy_good_fixture(temp.path());

  RegistryStore store;
  TagTable tags;
  HotReloader reloader(temp.path());
  check_ok(reloader.poll(store, tags).load);

  const std::size_t defs = store.size();
  bump_mtime(temp.path() / "items" / "berry.json");

  const HotReloadResult result = reloader.poll(store, tags);
  CHECK_FALSE(result.changed);
  CHECK_FALSE(result.reloaded);
  CHECK(result.ok());
  CHECK(store.size() == defs);
}

TEST_CASE("data_loader_hot: invalid JSON rolls back and keeps the old Registry", "[data_loader]") {
  TempDir temp;
  copy_good_fixture(temp.path());

  RegistryStore store;
  TagTable tags;
  HotReloader reloader(temp.path());
  check_ok(reloader.poll(store, tags).load);

  const std::size_t defs = store.size();
  const std::size_t files = reloader.tracked_files();
  const Registry old_view = store.view();
  const DefId berry = old_view.find("item:berry");
  REQUIRE(berry != kInvalidDef);
  const nd::ItemDef* old_berry = old_view.item(berry);
  REQUIRE(old_berry != nullptr);
  const float old_mass = old_berry->mass_kg;

  const fs::path berry_file = temp.path() / "items" / "berry.json";
  write_text(berry_file, "{ this is not json ");
  bump_mtime(berry_file);

  const HotReloadResult broken = reloader.poll(store, tags);
  CHECK(broken.changed);
  CHECK_FALSE(broken.reloaded);
  CHECK_FALSE(broken.ok());
  CHECK_FALSE(broken.load.ok());
  CHECK_FALSE(broken.load.errors.empty());

  // Откат: live-набор и прежний borrowed Registry не тронуты.
  CHECK(store.size() == defs);
  CHECK(old_view.find("item:berry") == berry);
  CHECK(old_view.item(berry) == old_berry);
  CHECK(std::abs(old_view.item(berry)->mass_kg - old_mass) < 1e-6f);
  CHECK(reloader.has_snapshot());
  CHECK(reloader.tracked_files() == files);

  // Исправление: файл снова валиден, reload проходит.
  write_text(berry_file, R"({
  "schema_version": 1,
  "id": "item:berry",
  "name_key": "item.berry",
  "category": "food",
  "mass_kg": 0.77,
  "volume_l": 0.01,
  "stack_max": 100,
  "tags": ["tag:food"]
})");
  bump_mtime(berry_file);

  const HotReloadResult fixed = reloader.poll(store, tags);
  check_ok(fixed.load);
  CHECK(fixed.changed);
  CHECK(fixed.reloaded);
  CHECK(fixed.ok());
  CHECK(store.size() == defs);
  const nd::ItemDef* reloaded = store.view().item(store.view().find("item:berry"));
  REQUIRE(reloaded != nullptr);
  CHECK(std::abs(reloaded->mass_kg - 0.77f) < 1e-6f);
}

TEST_CASE("data_loader_hot: added and removed files are picked up", "[data_loader]") {
  TempDir temp;
  copy_good_fixture(temp.path());

  RegistryStore store;
  TagTable tags;
  HotReloader reloader(temp.path());
  check_ok(reloader.poll(store, tags).load);

  const std::size_t defs = store.size();
  CHECK(store.view().find("item:extra") == kInvalidDef);

  write_text(temp.path() / "items" / "extra.json", R"({
  "schema_version": 1,
  "id": "item:extra",
  "name_key": "item.extra",
  "category": "misc"
})");

  const HotReloadResult added = reloader.poll(store, tags);
  check_ok(added.load);
  CHECK(added.reloaded);
  CHECK(store.size() == defs + 1);
  CHECK(store.view().find("item:extra") != kInvalidDef);

  std::error_code error;
  fs::remove(temp.path() / "items" / "berry.json", error);
  REQUIRE_FALSE(static_cast<bool>(error));

  const HotReloadResult removed = reloader.poll(store, tags);
  check_ok(removed.load);
  CHECK(removed.reloaded);
  CHECK(store.size() == defs);
  CHECK(store.view().find("item:extra") != kInvalidDef);
  CHECK(store.view().find("item:berry") == kInvalidDef);
}

TEST_CASE("data_loader_hot: invalidate forces a reload", "[data_loader]") {
  TempDir temp;
  copy_good_fixture(temp.path());

  RegistryStore store;
  TagTable tags;
  HotReloader reloader(temp.path());
  check_ok(reloader.poll(store, tags).load);

  reloader.invalidate();
  CHECK_FALSE(reloader.has_snapshot());
  CHECK(reloader.tracked_files() == 0u);

  const HotReloadResult result = reloader.poll(store, tags);
  check_ok(result.load);
  CHECK(result.changed);
  CHECK(result.reloaded);
}

TEST_CASE("data_loader_hot: 245 defs load and reload under the 250 ms Debug budget",
          "[data_loader]") {
  TempDir temp;
  constexpr int kDefCount = 245;
  const fs::path materials = temp.path() / "materials";
  fs::create_directories(materials);

  for (int index = 0; index < kDefCount; ++index) {
    char id[32];
    std::snprintf(id, sizeof(id), "material:hot_%03d", index);
    char name_key[32];
    std::snprintf(name_key, sizeof(name_key), "material.hot_%03d", index);
    std::string text = R"({"schema_version": 1, "id": ")";
    text += id;
    text += R"(", "name_key": ")";
    text += name_key;
    text += R"(", "density_kg_m3": 1000.0})";
    write_text(materials / (std::string("hot_") + std::to_string(index) + ".json"), text);
  }

  // Первичная загрузка: лучший из трёх прогонов (как в тесте DefLoader).
  double best_ms = 1e9;
  RegistryStore store;
  TagTable tags;
  HotReloader reloader(temp.path());
  for (int run = 0; run < 3; ++run) {
    RegistryStore run_store;
    TagTable run_tags;
    const LoadResult result = reloader.load(run_store, run_tags);
    check_ok(result);
    CHECK(result.defs_loaded == static_cast<std::size_t>(kDefCount));
    CHECK(result.count(DefKind::Material) == static_cast<std::size_t>(kDefCount));
    best_ms = std::min(best_ms, result.elapsed_ms);
    store = std::move(run_store);
    tags = std::move(run_tags);
  }
  std::printf("data_loader_hot: %d defs load best of 3 = %.2f ms\n", kDefCount, best_ms);
  CHECK(best_ms < 250.0);

  // Перезагрузка одного изменённого файла (имя файла: hot_<index>.json).
  const fs::path changed = materials / "hot_0.json";
  write_text(changed, R"({"schema_version": 1, "id": "material:hot_000",
    "name_key": "material.hot_", "density_kg_m3": 4242.0})");
  bump_mtime(changed);

  const HotReloadResult reload = reloader.poll(store, tags);
  check_ok(reload.load);
  CHECK(reload.changed);
  CHECK(reload.reloaded);
  CHECK(reload.load.defs_loaded == static_cast<std::size_t>(kDefCount));
  std::printf("data_loader_hot: reload of %d defs = %.2f ms\n", kDefCount, reload.load.elapsed_ms);
  CHECK(reload.load.elapsed_ms < 250.0);

  const nd::MaterialDef* material = store.view().material(store.view().find("material:hot_000"));
  REQUIRE(material != nullptr);
  CHECK(std::abs(material->density_kg_m3 - 4242.0f) < 1e-3f);
}
