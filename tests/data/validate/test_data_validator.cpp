// tests/data/validate — тесты ссылочной целостности, reachability и
// диагностики (M2-VAL-01, M2-VAL-02).
//
// Зона: tests/data/validate/** (AGENTS.md §2). Файл подключается автоматически
// через tests/CMakeLists.txt (GLOB tests/*/*/CMakeLists.txt).
//
// Покрытие:
//   * реальный data/**: все def-файлы загружены (ожидание считается по
//     каталогу data/, а не хардкодится числом), 0 unresolved; warnings/orphans
//     пусты; полный конвейер укладывается в перф-бюджет (250 мс Debug);
//   * висячая ссылка -> error с кодом, файлом и полем (через loader warnings);
//   * недостижимый предмет -> warning/orphan с кодом unreachable-item; item с
//     тегом tag:raw/tag:debug не считается сиротой; orphans отсортированы;
//   * recipe с machine_tags без соответствующего machine -> error с кодом;
//   * ошибка загрузчика -> load-error с файлом;
//   * незафинализированный store -> store-not-finalized;
//   * сводка по категориям (categories/format_summary) и код в format();
//   * пустой набор -> пустой отчёт без ошибок.
//
// Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии,
// иначе встроенный mini-раннер.
//
// Собирать: cmake --build build/tasks/M2-VAL-02 --target data_validate_tests
// Тест:     ctest --test-dir build/tasks/M2-VAL-02 -R data_validate

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include "data_validator.hpp"
#include "registry_store.hpp"
#include "tag_table.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

#ifndef NEON_PROJECT_SOURCE_DIR
#define NEON_PROJECT_SOURCE_DIR "."
#endif
#ifndef NEON_VALIDATE_FIXTURES
#define NEON_VALIDATE_FIXTURES "tests/data/validate/fixtures"
#endif

namespace {

namespace fs = std::filesystem;
using nd::data::validate_data;
using nd::data::ValidationCode;
using nd::data::ValidationIssue;
using nd::data::ValidationReport;

fs::path project_root() {
  return fs::path(NEON_PROJECT_SOURCE_DIR);
}

fs::path fixtures() {
  return fs::path(NEON_VALIDATE_FIXTURES);
}

fs::path shipped_data() {
  return project_root() / "data";
}

// Минимальный размер shipped-набора: защищает от «валидатор молча вернул
// пустой отчёт». Точное число не хардкодим — новый def в data/** не должен
// ломать тест (M46-DATA-01 review, п.2).
constexpr std::size_t kMinShippedDefs = 332u;

// Каталоги дефов из data/ — те же, что сканирует validate_data()
// (src/data/validate/validate_data.cpp, kDirectories). Считаем файлы, чтобы
// тест ловил молчаливую потерю дефа загрузчиком без фиксации числа.
constexpr const char* kDefDirectories[] = {
    "materials", "items",      "recipes",   "machines",     "creatures", "bodies",
    "factions",  "conditions", "thoughts",  "skills",       "fluids",    "gases",
    "tools",     "events",     "syndromes", "interactions", "plants",
};

std::size_t count_shipped_def_files() {
  std::size_t count = 0;
  for (const char* directory : kDefDirectories) {
    std::error_code error;
    const fs::path dir = shipped_data() / directory;
    if (!fs::is_directory(dir, error) || error) {
      continue;
    }
    for (const fs::directory_entry& entry : fs::directory_iterator(dir, error)) {
      if (error) {
        break;
      }
      std::error_code entry_error;
      if (entry.is_regular_file(entry_error) && !entry_error &&
          entry.path().extension() == ".json") {
        ++count;
      }
    }
  }
  return count;
}

const ValidationIssue* find_issue(const std::vector<ValidationIssue>& issues,
                                  std::string_view file_part, std::string_view field) {
  for (const ValidationIssue& issue : issues) {
    if (std::string_view(issue.file).find(file_part) == std::string_view::npos) {
      continue;
    }
    if (!field.empty() && std::string_view(issue.field) != field) {
      continue;
    }
    return &issue;
  }
  return nullptr;
}

const ValidationIssue* find_issue_any(const ValidationReport& report, std::string_view file_part,
                                      std::string_view field) {
  if (const ValidationIssue* issue = find_issue(report.errors, file_part, field)) {
    return issue;
  }
  return find_issue(report.warnings, file_part, field);
}

bool has_orphan(const ValidationReport& report, std::string_view key) {
  for (const std::string& orphan : report.orphans) {
    if (orphan == key) {
      return true;
    }
  }
  return false;
}

void print_report(const char* label, const ValidationReport& report) {
  std::printf("%s: %zu defs, %zu errors, %zu warnings, %zu orphans (%.1f ms)\n", label,
              report.defs_checked, report.errors.size(), report.warnings.size(),
              report.orphans.size(), report.elapsed_ms);
  std::printf("%s summary: %s\n", label, report.format_summary().c_str());
  if (!report.errors.empty()) {
    std::fprintf(stderr, "%s errors:\n%s\n", label, report.format_errors().c_str());
  }
  if (!report.warnings.empty()) {
    std::fprintf(stderr, "%s warnings:\n%s\n", label, report.format_warnings().c_str());
  }
  for (const std::string& orphan : report.orphans) {
    std::printf("%s orphan: %s\n", label, orphan.c_str());
  }
}

} // namespace

TEST_CASE("data_validate: shipped data/** loads all defs, no unresolved refs, under 250 ms",
          "[data_validate]") {
  const std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
  const ValidationReport report = validate_data(shipped_data());
  const double measured_ms =
      std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
  print_report("data_validate", report);

  const std::size_t def_files = count_shipped_def_files();
  REQUIRE(report.ok());
  CHECK(report.errors.empty());
  CHECK(report.defs_checked >= kMinShippedDefs);
  // Все def-файлы из data/ должны быть загружены: если файлов больше, чем
  // загружено дефов, загрузчик молча что-то пропустил.
  CHECK(report.defs_checked >= def_files);
  CHECK(report.orphans.empty());
  CHECK(report.warnings.empty());
  // Бюджет M2-VAL-02: полный конвейер data/** в Debug < 250 мс.
  CHECK(measured_ms < 250.0);
  CHECK(report.elapsed_ms > 0.0);
  CHECK(report.elapsed_ms < 250.0);

  const std::string summary = report.format_summary();
  CHECK(summary.find("defs: " + std::to_string(report.defs_checked)) != std::string::npos);
  CHECK(summary.find("errors: 0") != std::string::npos);
  CHECK(summary.find("warnings: 0") != std::string::npos);
  CHECK(report.categories().empty());
}

TEST_CASE("data_validate: a dangling reference is an error with file and field",
          "[data_validate]") {
  const ValidationReport report = validate_data(fixtures() / "dangling");
  print_report("dangling", report);

  CHECK_FALSE(report.ok());
  const ValidationIssue* issue =
      find_issue(report.errors, "materials/leaky.json", "phase_links.liquid");
  REQUIRE(issue != nullptr);
  CHECK(issue->code == ValidationCode::UnresolvedReference);
  CHECK(issue->file == "materials/leaky.json");
  CHECK(issue->field == "phase_links.liquid");
  CHECK(issue->format().find("[unresolved-reference]") != std::string::npos);
  CHECK(issue->message.find("unknown reference 'fluid:missing'") != std::string::npos);
  CHECK(report.format_summary().find("unresolved-reference=") != std::string::npos);

  const std::vector<nd::data::ValidationCategory> categories = report.categories();
  REQUIRE(categories.size() == 1);
  CHECK(categories[0].code == ValidationCode::UnresolvedReference);
  CHECK(categories[0].errors >= 1);
}

TEST_CASE("data_validate: unreachable item warns, raw/debug items do not", "[data_validate]") {
  const ValidationReport report = validate_data(fixtures() / "unreachable");
  print_report("unreachable", report);

  CHECK(report.ok());
  CHECK(has_orphan(report, "item:orphan_item"));
  CHECK_FALSE(has_orphan(report, "item:raw_item"));
  CHECK_FALSE(has_orphan(report, "item:debug_item"));
  CHECK_FALSE(has_orphan(report, "item:made_item"));

  const ValidationIssue* warning = find_issue(report.warnings, "items/orphan_item.json", "");
  REQUIRE(warning != nullptr);
  CHECK(warning->code == ValidationCode::UnreachableItem);
  CHECK(warning->message.find("unreachable item 'item:orphan_item'") != std::string::npos);
  CHECK(std::is_sorted(report.orphans.begin(), report.orphans.end()));

  const std::string summary = report.format_summary();
  CHECK(summary.find("unreachable-item=1") != std::string::npos);
  CHECK(summary.find("orphans: 1") != std::string::npos);
}

TEST_CASE("data_validate: a recipe without a matching machine is reported", "[data_validate]") {
  const ValidationReport report = validate_data(fixtures() / "recipe_without_machine");
  print_report("recipe_without_machine", report);

  CHECK_FALSE(report.ok());
  const ValidationIssue* issue =
      find_issue_any(report, "recipes/orphan_recipe.json", "machine_tags");
  REQUIRE(issue != nullptr);
  CHECK(issue->code == ValidationCode::RecipeWithoutMachine);
  CHECK(issue->format().find("[recipe-without-machine]") != std::string::npos);
  CHECK(issue->message.find("no machine") != std::string::npos);
}

TEST_CASE("data_validate: a broken JSON file becomes a coded load-error", "[data_validate]") {
  const ValidationReport report = validate_data(fixtures() / "bad_json");
  print_report("bad_json", report);

  CHECK_FALSE(report.ok());
  REQUIRE(!report.errors.empty());
  const ValidationIssue& error = report.errors.front();
  CHECK(error.code == ValidationCode::LoadError);
  CHECK_FALSE(error.file.empty());
  CHECK(error.format().find("[load-error]") != std::string::npos);
  CHECK(report.format_summary().find("load-error=") != std::string::npos);
}

TEST_CASE("data_validate: unfinalized store with defs yields store-not-finalized",
          "[data_validate]") {
  nd::RegistryStore store;
  nd::SkillDef skill;
  skill.key = "skill:test";
  store.add_skill(skill);
  const nd::data::TagTable tags;
  const ValidationReport report = nd::data::DataValidator{}.validate(store, tags);

  CHECK_FALSE(report.ok());
  REQUIRE(report.errors.size() == 1);
  CHECK(report.errors[0].code == ValidationCode::StoreNotFinalized);
  CHECK(report.errors[0].format().find("[store-not-finalized]") != std::string::npos);
}

TEST_CASE("data_validate: an empty data set passes cleanly", "[data_validate]") {
  const ValidationReport report = validate_data(fixtures() / "empty");
  print_report("empty", report);

  CHECK(report.ok());
  CHECK(report.defs_checked == 0u);
  CHECK(report.errors.empty());
  CHECK(report.warnings.empty());
  CHECK(report.orphans.empty());
  CHECK(report.categories().empty());
  CHECK(report.format_summary().find("defs: 0, errors: 0, warnings: 0") != std::string::npos);
}
