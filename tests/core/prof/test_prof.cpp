// tests/core/prof/test_prof.cpp — тесты задачи M1-PROF-01 (зона tests/core/prof/**).
//
// Покрытие:
//   * ScopedTimer измеряет busy-loop и sleep в разумных пределах и пишет замер
//     в Profiler;
//   * процентили монотонны (p50 <= p95 <= p99), пустые данные дают нули;
//   * кольцо фиксированной ёмкости вытесняет старые замеры, но считает total;
//   * бюджеты: превышен / не превышен, система без бюджета помечается;
//   * begin/end пишет замер;
//   * CSV и JSON содержат имя, p50/p95/p99 и budget_ms (и RSS);
//   * 1000 записей проходят без потери (и без утечек под ASan).
//
// Тесты не зависят от порядка запуска и не делят состояние между собой.

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <thread>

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
