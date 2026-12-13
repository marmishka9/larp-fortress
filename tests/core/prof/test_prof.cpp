// tests/core/prof/test_prof.cpp — тесты задач M1-PROF-01/02 (зона tests/core/prof/**).
//
// Покрытие:
//   * ScopedTimer измеряет busy-loop и sleep в разумных пределах и пишет замер
//     в Profiler;
//   * процентили монотонны (p50 <= p95 <= p99), пустые данные дают нули;
//   * кольцо фиксированной ёмкости вытесняет старые замеры, но считает total;
//   * бюджеты: превышен / не превышен, система без бюджета помечается;
//   * begin/end пишет замер;
//   * CSV и JSON содержат имя, p50/p95/p99 и budget_ms (и RSS);
//   * 1000 записей проходят без потери (и без утечек под ASan);
//   * вложенные зоны: inclusive total_ms, exclusive self_ms, глубина стека;
//   * пути зон "tick/system.needs" создают родителей и идемпотентны;
//   * zones_to_csv()/zones_to_json() парсятся, пустой отчёт валиден;
//   * накладные пары zone_begin/zone_end сверх двух чтений часов укладываются
//     в nd::kScopeOverheadBudgetNs.
//
// Тесты не зависят от порядка запуска и не делят состояние между собой.

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

#include "prof.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

// Запись в volatile не даёт компилятору выбросить busy-loop.
volatile std::uint64_t g_busy_sink = 0;

// Крутится ~`ms` миллисекунд на steady_clock, чтобы таймер было что мерить.
void busy_for_ms(int ms) {
  const auto start = std::chrono::steady_clock::now();
  const auto budget = std::chrono::milliseconds(ms);
  std::uint64_t accumulator = 0;
  std::uint64_t counter = 0;
  while (std::chrono::steady_clock::now() - start < budget) {
    accumulator = accumulator * 6364136223846793005ull + 1442695040888963407ull;
    ++counter;
  }
  g_busy_sink = g_busy_sink ^ accumulator ^ counter;
}

bool contains(const std::string& haystack, const std::string& needle) {
  return haystack.find(needle) != std::string::npos;
}

bool is_digit(char c) {
  return c >= '0' && c <= '9';
}

// Минимальный валидатор JSON: проверяет синтаксис документа целиком, без
// построения дерева. Нужен, чтобы «экспорт парсится» проверялся, а не только
// совпадение подстрок.
class JsonValidator {
public:
  explicit JsonValidator(const std::string& text) : text_(text) {}

  bool run() {
    skip_ws();
    if (!parse_value()) {
      return false;
    }
    skip_ws();
    return pos_ == text_.size();
  }

private:
  void skip_ws() {
    while (pos_ < text_.size()) {
      const char c = text_[pos_];
      if (c != ' ' && c != '\t' && c != '\n' && c != '\r') {
        break;
      }
      ++pos_;
    }
  }

  bool parse_value() {
    if (pos_ >= text_.size()) {
      return false;
    }
    switch (text_[pos_]) {
    case '{':
      return parse_object();
    case '[':
      return parse_array();
    case '"':
      return parse_string();
    case 't':
      return parse_literal("true");
    case 'f':
      return parse_literal("false");
    case 'n':
      return parse_literal("null");
    default:
      return parse_number();
    }
  }

  bool parse_object() {
    ++pos_;
    skip_ws();
    if (pos_ < text_.size() && text_[pos_] == '}') {
      ++pos_;
      return true;
    }
    for (;;) {
      skip_ws();
      if (!parse_string()) {
        return false;
      }
      skip_ws();
      if (pos_ >= text_.size() || text_[pos_] != ':') {
        return false;
      }
      ++pos_;
      skip_ws();
      if (!parse_value()) {
        return false;
      }
      skip_ws();
      if (pos_ >= text_.size()) {
        return false;
      }
      if (text_[pos_] == ',') {
        ++pos_;
        continue;
      }
      if (text_[pos_] == '}') {
        ++pos_;
        return true;
      }
      return false;
    }
  }

  bool parse_array() {
    ++pos_;
    skip_ws();
    if (pos_ < text_.size() && text_[pos_] == ']') {
      ++pos_;
      return true;
    }
    for (;;) {
      skip_ws();
      if (!parse_value()) {
        return false;
      }
      skip_ws();
      if (pos_ >= text_.size()) {
        return false;
      }
      if (text_[pos_] == ',') {
        ++pos_;
        continue;
      }
      if (text_[pos_] == ']') {
        ++pos_;
        return true;
      }
      return false;
    }
  }

  bool parse_string() {
    if (pos_ >= text_.size() || text_[pos_] != '"') {
      return false;
    }
    ++pos_;
    while (pos_ < text_.size()) {
      const char c = text_[pos_++];
      if (c == '"') {
        return true;
      }
      if (static_cast<unsigned char>(c) < 0x20u) {
        return false;
      }
      if (c != '\\') {
        continue;
      }
      if (pos_ >= text_.size()) {
        return false;
      }
      const char escape = text_[pos_++];
      if (escape == 'u') {
        for (int i = 0; i < 4; ++i) {
          if (pos_ >= text_.size()) {
            return false;
          }
          const char hex = text_[pos_++];
          const bool ok = (hex >= '0' && hex <= '9') || (hex >= 'a' && hex <= 'f') ||
                          (hex >= 'A' && hex <= 'F');
          if (!ok) {
            return false;
          }
        }
        continue;
      }
      if (escape != '"' && escape != '\\' && escape != '/' && escape != 'b' && escape != 'f' &&
          escape != 'n' && escape != 'r' && escape != 't') {
        return false;
      }
    }
    return false;
  }

  bool parse_number() {
    if (pos_ < text_.size() && text_[pos_] == '-') {
      ++pos_;
    }
    if (pos_ >= text_.size()) {
      return false;
    }
    if (text_[pos_] == '0') {
      ++pos_;
    } else if (is_digit(text_[pos_])) {
      while (pos_ < text_.size() && is_digit(text_[pos_])) {
        ++pos_;
      }
    } else {
      return false;
    }
    if (pos_ < text_.size() && text_[pos_] == '.') {
      ++pos_;
      if (pos_ >= text_.size() || !is_digit(text_[pos_])) {
        return false;
      }
      while (pos_ < text_.size() && is_digit(text_[pos_])) {
        ++pos_;
      }
    }
    if (pos_ < text_.size() && (text_[pos_] == 'e' || text_[pos_] == 'E')) {
      ++pos_;
      if (pos_ < text_.size() && (text_[pos_] == '+' || text_[pos_] == '-')) {
        ++pos_;
      }
      if (pos_ >= text_.size() || !is_digit(text_[pos_])) {
        return false;
      }
      while (pos_ < text_.size() && is_digit(text_[pos_])) {
        ++pos_;
      }
    }
    return true;
  }

  bool parse_literal(const char* literal) {
    const std::string expected(literal);
    if (text_.compare(pos_, expected.size(), expected) != 0) {
      return false;
    }
    pos_ += expected.size();
    return true;
  }

  const std::string& text_;
  std::size_t pos_ = 0;
};

bool json_is_valid(const std::string& text) {
  return JsonValidator(text).run();
}

std::vector<std::string> split_lines(const std::string& text) {
  std::vector<std::string> lines;
  std::string line;
  for (char c : text) {
    if (c == '\n') {
      lines.push_back(line);
      line.clear();
    } else {
      line += c;
    }
  }
  if (!line.empty()) {
    lines.push_back(line);
  }
  return lines;
}

// Разбор одной CSV-строки с поддержкой кавычек и удвоенных кавычек. Наши
// имена простые, но экспорт обязан оставаться корректным и с запятой в имени.
std::vector<std::string> split_csv_line(const std::string& line) {
  std::vector<std::string> fields;
  std::string field;
  bool quoted = false;
  for (std::size_t i = 0; i < line.size(); ++i) {
    const char c = line[i];
    if (quoted) {
      if (c == '"') {
        if (i + 1 < line.size() && line[i + 1] == '"') {
          field += '"';
          ++i;
        } else {
          quoted = false;
        }
      } else {
        field += c;
      }
    } else if (c == '"') {
      quoted = true;
    } else if (c == ',') {
      fields.push_back(field);
      field.clear();
    } else {
      field += c;
    }
  }
  fields.push_back(field);
  return fields;
}

bool parse_double_field(const std::string& text, double& value) {
  if (text.empty()) {
    return false;
  }
  char* end = nullptr;
  value = std::strtod(text.c_str(), &end);
  return end != text.c_str() && *end == '\0' && std::isfinite(value);
}

bool parse_uint_field(const std::string& text, std::uint64_t& value) {
  if (text.empty()) {
    return false;
  }
  char* end = nullptr;
  value = std::strtoull(text.c_str(), &end, 10);
  return end != text.c_str() && *end == '\0';
}

double measure_scope_ns(nd::Profiler& profiler, nd::Profiler::ZoneIndex zone, int iterations) {
  const auto start = std::chrono::steady_clock::now();
  for (int i = 0; i < iterations; ++i) {
    nd::ScopedZone scope(profiler, zone);
  }
  const auto end = std::chrono::steady_clock::now();
  return std::chrono::duration<double, std::nano>(end - start).count() /
         static_cast<double>(iterations);
}

double measure_clock_pair_ns(int iterations) {
  std::uint64_t accumulator = 0;
  const auto start = std::chrono::steady_clock::now();
  for (int i = 0; i < iterations; ++i) {
    const auto a = std::chrono::steady_clock::now();
    const auto b = std::chrono::steady_clock::now();
    accumulator += static_cast<std::uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(b - a).count());
  }
  const auto end = std::chrono::steady_clock::now();
  g_busy_sink = g_busy_sink ^ accumulator;
  return std::chrono::duration<double, std::nano>(end - start).count() /
         static_cast<double>(iterations);
}

} // namespace

TEST_CASE("core_prof: ScopedTimer measures a busy loop", "[core_prof]") {
  nd::ScopedTimer timer;
  busy_for_ms(2);
  const double elapsed = timer.stop();

  REQUIRE(timer.stopped());
  REQUIRE(elapsed >= 1.0);
  REQUIRE(elapsed < 5000.0);
  // Повторный stop() не меняет результат и не перезапускает таймер.
  REQUIRE(timer.stop() == elapsed);
}

TEST_CASE("core_prof: ScopedTimer measures a sleep", "[core_prof]") {
  nd::ScopedTimer timer;
  std::this_thread::sleep_for(std::chrono::milliseconds(2));
  const double elapsed = timer.stop();

  REQUIRE(elapsed >= 1.0);
  REQUIRE(elapsed < 5000.0);
}

TEST_CASE("core_prof: ScopedTimer records into the profiler", "[core_prof]") {
  nd::Profiler profiler;
  const auto index = profiler.register_system("timer_system", nd::SystemBudget{100.0f, 100.0f});

  {
    nd::ScopedTimer timer(profiler, "timer_system");
    busy_for_ms(1);
  }

  const nd::SystemReport report = profiler.report(index);
  REQUIRE(report.samples == 1u);
  REQUIRE(report.total == 1u);
  REQUIRE(report.last_ms > 0.0);
  REQUIRE_FALSE(report.budget_exceeded);
}

TEST_CASE("core_prof: empty data reports zeros", "[core_prof]") {
  nd::Profiler profiler;
  const auto index = profiler.register_system("idle", nd::SystemBudget{3.0f, 2.0f});

  const nd::SystemReport report = profiler.report(index);
  REQUIRE(report.samples == 0u);
  REQUIRE(report.total == 0u);
  REQUIRE(report.p50_ms == 0.0);
  REQUIRE(report.p95_ms == 0.0);
  REQUIRE(report.p99_ms == 0.0);
  REQUIRE(report.max_ms == 0.0);
  REQUIRE(report.has_budget);
  REQUIRE_FALSE(report.budget_exceeded);

  // Невалидный индекс тоже даёт пустой отчёт, без падения.
  const nd::SystemReport missing = profiler.report(nd::Profiler::kInvalidSystem);
  REQUIRE(missing.samples == 0u);
  REQUIRE(missing.p50_ms == 0.0);
}

TEST_CASE("core_prof: percentiles are monotonic", "[core_prof]") {
  nd::Profiler profiler;
  const auto index = profiler.register_system("needs", nd::SystemBudget{3.0f, 3.0f});

  for (int i = 0; i < 100; ++i) {
    profiler.record(index, static_cast<double>(i));
  }

  const nd::SystemReport report = profiler.report(index);
  REQUIRE(report.samples == 100u);
  REQUIRE(report.p50_ms <= report.p95_ms);
  REQUIRE(report.p95_ms <= report.p99_ms);
  // Данные 0..99: медиана ~49.5, p95 ~94, p99 ~98.
  REQUIRE(report.p50_ms > 40.0);
  REQUIRE(report.p50_ms < 60.0);
  REQUIRE(report.p95_ms > 85.0);
  REQUIRE(report.p95_ms < 100.0);
  REQUIRE(report.p99_ms > 90.0);
  REQUIRE(report.p99_ms <= 99.0);
  REQUIRE(report.mean_ms > 49.0);
  REQUIRE(report.mean_ms < 50.0);
  REQUIRE(report.max_ms == 99.0);
}

TEST_CASE("core_prof: ring evicts old samples but keeps totals", "[core_prof]") {
  nd::Profiler profiler(10);
  REQUIRE(profiler.ring_capacity() == 10u);
  const auto index = profiler.register_system("ring", nd::SystemBudget{1.0f, 1.0f});

  for (int i = 0; i < 100; ++i) {
    profiler.record(index, static_cast<double>(i));
  }

  const nd::SystemReport report = profiler.report(index);
  REQUIRE(report.samples == 10u); // только ёмкость кольца
  REQUIRE(report.total == 100u);  // всего записей
  REQUIRE(report.p50_ms <= report.p95_ms);
  REQUIRE(report.p95_ms <= report.p99_ms);
  // В кольце остались 90..99 — все замеры больше 80.
  REQUIRE(report.p50_ms > 80.0);
  REQUIRE(report.max_ms == 99.0);
}

TEST_CASE("core_prof: budget exceeded is detected", "[core_prof]") {
  nd::Profiler profiler;
  const auto fast = profiler.register_system("fast", nd::SystemBudget{10.0f, 10.0f});
  const auto slow = profiler.register_system("slow", nd::SystemBudget{1.0f, 1.0f});

  profiler.record(fast, 0.5);
  profiler.record(slow, 5.0);

  REQUIRE_FALSE(profiler.budget_exceeded(fast));
  REQUIRE(profiler.budget_exceeded(slow));
  REQUIRE(profiler.budget_exceeded("slow"));
  REQUIRE_FALSE(profiler.budget_exceeded("fast"));
  REQUIRE_FALSE(profiler.budget_exceeded("unknown"));
  REQUIRE_FALSE(profiler.report(fast).budget_exceeded);
  REQUIRE(profiler.report(slow).budget_exceeded);
  REQUIRE(profiler.any_budget_exceeded());
}

TEST_CASE("core_prof: system without a budget is flagged", "[core_prof]") {
  nd::Profiler profiler;
  const auto no_budget = profiler.register_system("no_budget", nd::SystemBudget{});
  profiler.register_system("with_budget", nd::SystemBudget{3.0f, 2.0f});

  REQUIRE_FALSE(profiler.has_budget(no_budget));
  REQUIRE_FALSE(profiler.all_budgets_present());

  const auto missing = profiler.systems_missing_budget();
  REQUIRE(missing.size() == 1u);
  REQUIRE(missing[0] == "no_budget");

  // Без бюджета превышение не вычисляется, даже если замер большой.
  profiler.record(no_budget, 1000.0);
  REQUIRE_FALSE(profiler.budget_exceeded(no_budget));

  // После выдачи бюджета гейт проходит.
  profiler.register_system("no_budget", nd::SystemBudget{5.0f, 5.0f});
  REQUIRE(profiler.has_budget(no_budget));
  REQUIRE(profiler.all_budgets_present());
}

TEST_CASE("core_prof: begin/end records a sample", "[core_prof]") {
  nd::Profiler profiler;
  const auto index = profiler.register_system("paths", nd::SystemBudget{6.0f, 6.0f});

  profiler.begin(index);
  busy_for_ms(1);
  profiler.end(index);

  const nd::SystemReport report = profiler.report(index);
  REQUIRE(report.samples == 1u);
  REQUIRE(report.last_ms > 0.0);

  // end() без begin() — no-op.
  profiler.end(index);
  REQUIRE(profiler.report(index).samples == 1u);
}

TEST_CASE("core_prof: CSV contains name, percentiles and budget", "[core_prof]") {
  nd::Profiler profiler;
  const auto index = profiler.register_system("needs", nd::SystemBudget{3.0f, 2.0f});
  profiler.record(index, 0.5);
  profiler.record(index, 1.5);

  const std::string csv = profiler.to_csv();
  REQUIRE(contains(csv, "name"));
  REQUIRE(contains(csv, "needs"));
  REQUIRE(contains(csv, "p50_ms"));
  REQUIRE(contains(csv, "p95_ms"));
  REQUIRE(contains(csv, "p99_ms"));
  REQUIRE(contains(csv, "budget_ms"));
  REQUIRE(contains(csv, "rss_kb"));
  // Значение бюджета попадает в строку системы.
  REQUIRE(contains(csv, "3.000000"));
}

TEST_CASE("core_prof: JSON contains name, percentiles and budget", "[core_prof]") {
  nd::Profiler profiler;
  const auto index = profiler.register_system("needs", nd::SystemBudget{3.0f, 2.0f});
  profiler.record(index, 0.5);
  profiler.record(index, 1.5);

  const std::string json = profiler.to_json();
  REQUIRE(contains(json, "\"systems\""));
  REQUIRE(contains(json, "\"name\":\"needs\""));
  REQUIRE(contains(json, "\"p50_ms\""));
  REQUIRE(contains(json, "\"p95_ms\""));
  REQUIRE(contains(json, "\"p99_ms\""));
  REQUIRE(contains(json, "\"budget_ms\":3.000000"));
  REQUIRE(contains(json, "\"rss_kb\""));
}

TEST_CASE("core_prof: 1000 records keep every sample", "[core_prof]") {
  nd::Profiler profiler; // ёмкость по умолчанию >= 1000
  const auto index = profiler.register_system("busy", nd::SystemBudget{5.0f, 5.0f});

  for (int i = 0; i < 1000; ++i) {
    profiler.record(index, static_cast<double>(i % 100) / 100.0);
  }

  const nd::SystemReport report = profiler.report(index);
  REQUIRE(report.samples == 1000u);
  REQUIRE(report.total == 1000u);
  REQUIRE(report.p50_ms <= report.p95_ms);
  REQUIRE(report.p95_ms <= report.p99_ms);
  REQUIRE_FALSE(profiler.to_csv().empty());
  REQUIRE_FALSE(profiler.to_json().empty());
}

TEST_CASE("core_prof: reports() snapshot matches per-system report", "[core_prof]") {
  nd::Profiler profiler;
  profiler.register_system("a", nd::SystemBudget{1.0f, 1.0f});
  profiler.register_system("b", nd::SystemBudget{2.0f, 2.0f});
  profiler.record("a", 0.25);
  profiler.record("b", 0.75);

  const auto all = profiler.reports();
  REQUIRE(all.size() == 2u);
  REQUIRE(all[0].name == "a");
  REQUIRE(all[1].name == "b");
  REQUIRE(all[0].samples == 1u);
  REQUIRE(all[1].samples == 1u);
}

TEST_CASE("core_prof: nested zones count inclusive and self time", "[core_prof]") {
  nd::Profiler profiler;
  const auto tick = profiler.register_zone_path("tick");
  const auto needs = profiler.register_zone_path("tick/needs");
  const auto paths = profiler.register_zone_path("tick/paths");

  REQUIRE(tick != nd::Profiler::kInvalidZone);
  REQUIRE(needs != nd::Profiler::kInvalidZone);
  REQUIRE(paths != nd::Profiler::kInvalidZone);
  REQUIRE(profiler.zone_count() == 3u);
  REQUIRE(profiler.zone_depth() == 0u);

  {
    nd::ScopedZone outer(profiler, tick);
    REQUIRE(profiler.zone_depth() == 1u);
    REQUIRE(profiler.peak_zone_depth() == 1u);
    {
      nd::ScopedZone child(profiler, needs);
      busy_for_ms(1);
      REQUIRE(profiler.zone_depth() == 2u);
      REQUIRE(profiler.peak_zone_depth() == 2u);
    }
    {
      nd::ScopedZone child(profiler, paths);
      busy_for_ms(1);
      REQUIRE(profiler.zone_depth() == 2u);
    }
    REQUIRE(profiler.zone_depth() == 1u);
  }
  REQUIRE(profiler.zone_depth() == 0u);
  REQUIRE(profiler.peak_zone_depth() == 2u);

  const nd::ZoneReport tick_report = profiler.zone_report(tick);
  const nd::ZoneReport needs_report = profiler.zone_report(needs);
  const nd::ZoneReport paths_report = profiler.zone_report(paths);

  REQUIRE(tick_report.calls == 1u);
  REQUIRE(needs_report.calls == 1u);
  REQUIRE(paths_report.calls == 1u);
  REQUIRE(needs_report.total_ms >= 0.5);
  REQUIRE(paths_report.total_ms >= 0.5);

  // inclusive родителя включает детей; self — ровно total минус сумма детей.
  REQUIRE(tick_report.total_ms + 1e-6 >= needs_report.total_ms + paths_report.total_ms);
  const double expected_self = tick_report.total_ms - needs_report.total_ms - paths_report.total_ms;
  REQUIRE(std::fabs(tick_report.self_ms - expected_self) < 1e-9);
  REQUIRE(tick_report.self_ms >= 0.0);
  REQUIRE(tick_report.total_ms >= tick_report.self_ms);
  REQUIRE(std::fabs(needs_report.self_ms - needs_report.total_ms) < 1e-12);
  REQUIRE(tick_report.mean_ms > 0.0);
  REQUIRE(tick_report.depth == 0u);
  REQUIRE(needs_report.depth == 1u);
  REQUIRE(needs_report.parent == tick);
  REQUIRE(needs_report.path == "tick/needs");
}

TEST_CASE("core_prof: zone paths create parents and are idempotent", "[core_prof]") {
  nd::Profiler profiler;
  // '/' разделяет уровни, а точка — часть имени листовой зоны.
  const auto leaf = profiler.register_zone_path("tick/system.needs");

  REQUIRE(leaf != nd::Profiler::kInvalidZone);
  REQUIRE(profiler.zone_count() == 2u);
  REQUIRE(std::string(profiler.zone_name(leaf)) == "system.needs");
  REQUIRE(std::string(profiler.zone_path(leaf)) == "tick/system.needs");

  // Повторная регистрация не создаёт дубликат.
  REQUIRE(profiler.register_zone_path("tick/system.needs") == leaf);
  REQUIRE(profiler.zone_count() == 2u);
  REQUIRE(profiler.find_zone("tick/system.needs") == leaf);

  const auto tick = profiler.find_zone("tick");
  REQUIRE(tick != nd::Profiler::kInvalidZone);
  REQUIRE(profiler.zone_report(leaf).parent == tick);
  REQUIRE(profiler.zone_report(leaf).depth == 1u);

  // Трёхуровневый путь создаёт всех родителей.
  const auto deep = profiler.register_zone_path("tick/system/needs");
  REQUIRE(deep != nd::Profiler::kInvalidZone);
  REQUIRE(profiler.zone_count() == 4u);
  REQUIRE(std::string(profiler.zone_path(deep)) == "tick/system/needs");
  REQUIRE(profiler.zone_report(deep).depth == 2u);
  REQUIRE(profiler.zone_report(deep).parent == profiler.find_zone("tick/system"));

  // Одиночный сегмент с явным родителем.
  const auto explicit_child = profiler.register_zone("jobs", leaf);
  REQUIRE(explicit_child != nd::Profiler::kInvalidZone);
  REQUIRE(profiler.zone_report(explicit_child).path == "tick/system.needs/jobs");
  REQUIRE(profiler.zone_report(explicit_child).parent == leaf);

  REQUIRE(profiler.register_zone(nullptr) == nd::Profiler::kInvalidZone);
  REQUIRE(profiler.register_zone("") == nd::Profiler::kInvalidZone);
  REQUIRE(profiler.register_zone_path(nullptr) == nd::Profiler::kInvalidZone);
  REQUIRE(profiler.register_zone_path("") == nd::Profiler::kInvalidZone);
  REQUIRE(profiler.find_zone("nope") == nd::Profiler::kInvalidZone);
  REQUIRE(profiler.find_zone(nullptr) == nd::Profiler::kInvalidZone);
}

TEST_CASE("core_prof: broken LIFO zone_end is ignored", "[core_prof]") {
  nd::Profiler profiler;
  const auto root = profiler.register_zone("root");
  const auto child = profiler.register_zone("child", root);

  nd::ScopedZone outer(profiler, root);
  nd::ScopedZone inner(profiler, child);

  // end() не для верхней зоны не пишет замер и не ломает стек.
  profiler.zone_end(root);
  REQUIRE(profiler.zone_depth() == 2u);
  REQUIRE(profiler.zone_report(root).calls == 0u);

  inner.end();
  REQUIRE(profiler.zone_depth() == 1u);
  REQUIRE(profiler.zone_report(child).calls == 1u);

  // Повторный end() идемпотентен.
  inner.end();
  REQUIRE(profiler.zone_depth() == 1u);
  outer.end();
  REQUIRE(profiler.zone_depth() == 0u);
  REQUIRE(profiler.zone_report(root).calls == 1u);
}

TEST_CASE("core_prof: zone CSV export parses", "[core_prof]") {
  nd::Profiler profiler;
  const auto tick = profiler.register_zone_path("tick");
  const auto needs = profiler.register_zone_path("tick/needs");
  {
    nd::ScopedZone outer(profiler, tick);
    {
      nd::ScopedZone inner(profiler, needs);
      busy_for_ms(1);
    }
  }

  const std::vector<std::string> lines = split_lines(profiler.zones_to_csv());
  REQUIRE(lines.size() == 3u);

  const std::vector<std::string> header = split_csv_line(lines[0]);
  const std::array<const char*, 10> expected = {"path",   "name",     "parent",  "depth",
                                                "calls",  "total_ms", "self_ms", "mean_ms",
                                                "max_ms", "last_ms"};
  REQUIRE(header.size() == expected.size());
  for (std::size_t i = 0; i < expected.size(); ++i) {
    REQUIRE(header[i] == expected[i]);
  }

  bool found_needs = false;
  bool found_tick = false;
  for (std::size_t i = 1; i < lines.size(); ++i) {
    const std::vector<std::string> fields = split_csv_line(lines[i]);
    REQUIRE(fields.size() == expected.size());

    std::uint64_t depth = 0;
    std::uint64_t calls = 0;
    double total_ms = 0.0;
    double self_ms = 0.0;
    double mean_ms = 0.0;
    double max_ms = 0.0;
    double last_ms = 0.0;
    REQUIRE(parse_uint_field(fields[3], depth));
    REQUIRE(parse_uint_field(fields[4], calls));
    REQUIRE(parse_double_field(fields[5], total_ms));
    REQUIRE(parse_double_field(fields[6], self_ms));
    REQUIRE(parse_double_field(fields[7], mean_ms));
    REQUIRE(parse_double_field(fields[8], max_ms));
    REQUIRE(parse_double_field(fields[9], last_ms));
    REQUIRE(total_ms >= 0.0);
    REQUIRE(self_ms >= 0.0);
    REQUIRE(max_ms >= 0.0);
    REQUIRE(last_ms >= 0.0);

    if (fields[0] == "tick") {
      found_tick = true;
      REQUIRE(fields[2].empty());
      REQUIRE(depth == 0u);
      REQUIRE(calls == 1u);
    }
    if (fields[0] == "tick/needs") {
      found_needs = true;
      REQUIRE(fields[1] == "needs");
      REQUIRE(fields[2] == "tick");
      REQUIRE(depth == 1u);
      REQUIRE(calls == 1u);
      REQUIRE(total_ms >= 0.5);
      REQUIRE(mean_ms > 0.0);
      REQUIRE(max_ms >= total_ms - 1e-9);
    }
  }
  REQUIRE(found_tick);
  REQUIRE(found_needs);
}

TEST_CASE("core_prof: zone JSON export parses", "[core_prof]") {
  nd::Profiler profiler;
  const auto tick = profiler.register_zone_path("tick");
  const auto needs = profiler.register_zone_path("tick/needs");
  {
    nd::ScopedZone outer(profiler, tick);
    {
      nd::ScopedZone inner(profiler, needs);
      busy_for_ms(1);
    }
  }

  const std::string full = profiler.to_json();
  REQUIRE(json_is_valid(full));
  REQUIRE(contains(full, "\"systems\""));
  REQUIRE(contains(full, "\"zones\":["));
  REQUIRE(contains(full, "\"path\":\"tick\""));
  REQUIRE(contains(full, "\"path\":\"tick/needs\""));
  REQUIRE(contains(full, "\"parent\":\"tick\""));
  REQUIRE(contains(full, "\"depth\":1"));
  REQUIRE(contains(full, "\"calls\":1"));

  const std::string zones_only = profiler.zones_to_json();
  REQUIRE(json_is_valid(zones_only));
  REQUIRE(contains(zones_only, "\"zones\":["));
  REQUIRE(contains(zones_only, "\"path\":\"tick/needs\""));

  nd::Profiler empty;
  REQUIRE(json_is_valid(empty.to_json()));
  REQUIRE(json_is_valid(empty.zones_to_json()));
  REQUIRE(contains(empty.zones_to_json(), "\"zones\":[]"));
  REQUIRE(contains(empty.zones_to_csv(), "path,name,parent"));
}

TEST_CASE("core_prof: zone scope overhead stays within budget", "[core_prof][perf]") {
  constexpr int kIterations = 200000;
  constexpr int kRuns = 5;

  nd::Profiler profiler;
  const auto zone = profiler.register_zone("hot");

  // Прогрев: стек зон и страницы уже выделены.
  for (int i = 0; i < 1000; ++i) {
    nd::ScopedZone scope(profiler, zone);
  }

  double scope_ns = 1e9;
  double clock_ns = 1e9;
  for (int run = 0; run < kRuns; ++run) {
    scope_ns = std::min(scope_ns, measure_scope_ns(profiler, zone, kIterations));
    clock_ns = std::min(clock_ns, measure_clock_pair_ns(kIterations));
  }
  const double overhead_ns = scope_ns > clock_ns ? scope_ns - clock_ns : 0.0;

  std::printf("core_prof scope: scope=%.1f ns, clock-pair=%.1f ns, overhead=%.1f ns\n", scope_ns,
              clock_ns, overhead_ns);

  // Накладные считаются сверх двух неизбежных чтений steady_clock. Debug
  // оставляет запас на неинлайненные вызовы; Release обязан уложиться в 50 нс.
#if defined(NDEBUG)
  constexpr double kBudgetNs = nd::kScopeOverheadBudgetNs;
#else
  constexpr double kBudgetNs = nd::kScopeOverheadBudgetNs * 8.0;
#endif
  REQUIRE(overhead_ns < kBudgetNs);
}
