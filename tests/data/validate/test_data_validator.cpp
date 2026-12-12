// tests/data/validate — тесты ссылочной целостности и reachability (M2-VAL-01).
//
// Зона: tests/data/validate/** (AGENTS.md §2). Файл подключается автоматически
// через tests/CMakeLists.txt (GLOB tests/*/*/CMakeLists.txt).
//
// Покрытие:
//   * реальный data/**: 245 дефов, 0 unresolved; warnings/orphans пусты;
//   * висячая ссылка -> error с файлом и полем (через loader warnings);
//   * недостижимый предмет -> warning/orphan; item с тегом tag:raw/tag:debug
//     не считается сиротой;
//   * recipe с machine_tags без соответствующего machine -> error/warning;
//   * пустой набор -> пустой отчёт без ошибок.
//
// Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии,
// иначе встроенный mini-раннер.
//
// Собирать: cmake --build build/tasks/M2-VAL-01 --target data_validate_tests
// Тест:     ctest --test-dir build/tasks/M2-VAL-01 -R data_validate

#include <cstdio>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "data_validator.hpp"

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
  std::printf("%s: %zu defs, %zu errors, %zu warnings, %zu orphans\n", label, report.defs_checked,
              report.errors.size(), report.warnings.size(), report.orphans.size());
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

TEST_CASE("data_validate: shipped data/** has 245 defs and no unresolved references",
          "[data_validate]") {
  const ValidationReport report = validate_data(shipped_data());
  print_report("data_validate", report);

  REQUIRE(report.ok());
  CHECK(report.errors.empty());
  CHECK(report.defs_checked == 245u);
  CHECK(report.orphans.empty());
}

TEST_CASE("data_validate: a dangling reference is an error with file and field",
          "[data_validate]") {
  const ValidationReport report = validate_data(fixtures() / "dangling");
  print_report("dangling", report);

  CHECK_FALSE(report.ok());
  const ValidationIssue* issue =
      find_issue(report.errors, "materials/leaky.json", "phase_links.liquid");
  REQUIRE(issue != nullptr);
  CHECK(issue->message.find("unknown reference 'fluid:missing'") != std::string::npos);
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
  CHECK(warning->message.find("unreachable item 'item:orphan_item'") != std::string::npos);
}

TEST_CASE("data_validate: a recipe without a matching machine is reported", "[data_validate]") {
  const ValidationReport report = validate_data(fixtures() / "recipe_without_machine");
  print_report("recipe_without_machine", report);

  CHECK_FALSE(report.ok());
  const ValidationIssue* issue =
      find_issue_any(report, "recipes/orphan_recipe.json", "machine_tags");
  REQUIRE(issue != nullptr);
  CHECK(issue->message.find("no machine") != std::string::npos);
}

TEST_CASE("data_validate: an empty data set passes cleanly", "[data_validate]") {
  const ValidationReport report = validate_data(fixtures() / "empty");
  print_report("empty", report);

  CHECK(report.ok());
  CHECK(report.defs_checked == 0u);
  CHECK(report.errors.empty());
  CHECK(report.warnings.empty());
  CHECK(report.orphans.empty());
}
