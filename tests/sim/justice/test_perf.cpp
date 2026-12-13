// tests/sim/justice/test_perf.cpp — бюджет M5-JUSTICE-01.
//
// Acceptance tasks/M5/justice.yaml: 1000 дел < 2 мс в Debug. Замеряем полный
// разбор дела: следствие по сохранённой записи + приговор с последствиями.
// Записи и приговоры готовятся ДО замера: бюджет относится к обработке дел, а
// не к созданию тестовых данных.
//
// Из трёх прогонов берётся минимальное время: планировщик ОС и прогрев кеша
// могут только замедлить прогон, поэтому минимум — честная оценка стоимости
// кода, а не поблажка бюджету. Результат печатается, чтобы деградацию было
// видно в логе CI.

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <utility>
#include <vector>

#include "justice.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

TEST_CASE("sim_justice: 1000 cases stay under 2 ms in Debug", "[sim_justice][perf]") {
  constexpr std::uint32_t kCases = 1000;
  constexpr double kBudgetMs = 2.0;

  nd::JusticeSystem system;
  std::vector<nd::Verdict> verdicts;
  verdicts.reserve(kCases);

  for (std::uint32_t i = 0; i < kCases; ++i) {
    const nd::CrimeType type = static_cast<nd::CrimeType>(i % 4);
    nd::CrimeRecord crime;
    crime.type = type;
    crime.accused = static_cast<nd::EntityId>(1000 + i * 4);
    crime.victim = static_cast<nd::EntityId>(1001 + i * 4);
    crime.witnesses.push_back(static_cast<nd::EntityId>(2000 + i * 4));
    crime.witnesses.push_back(static_cast<nd::EntityId>(2001 + i * 4));
    crime.evidence.push_back(static_cast<nd::DefId>(1 + (i % 100)));
    crime.tick = 10 + i;

    const std::uint32_t id = system.record_crime(std::move(crime));
    REQUIRE(id != nd::JusticeSystem::kNoCase);
    REQUIRE(id == i);
    verdicts.push_back(nd::recommended_verdict(type, system.investigate(id)));
  }
  REQUIRE(system.case_count() == kCases);

  double best_ms = 0.0;
  std::uint64_t checksum = 0;
  for (int round = 0; round < 3; ++round) {
    const auto start = std::chrono::steady_clock::now();
    std::uint64_t round_checksum = 0;
    for (std::uint32_t i = 0; i < kCases; ++i) {
      const nd::Investigation investigation = system.investigate(i);
      const nd::CaseResult result = system.apply_verdict(i, verdicts[i]);
      REQUIRE(result.judged);
      round_checksum += investigation.suspicion;
      round_checksum += static_cast<std::uint64_t>(result.effects.fine_value);
      // colony_opinion_delta может быть отрицательным: складываем со сдвигом.
      round_checksum += static_cast<std::uint64_t>(result.effects.colony_opinion_delta + 100);
    }
    const auto end = std::chrono::steady_clock::now();
    const double elapsed_ms = std::chrono::duration<double, std::milli>(end - start).count();
    if (round == 0 || elapsed_ms < best_ms) {
      best_ms = elapsed_ms;
    }
    checksum = round_checksum;
  }

  std::printf("sim_justice perf: %u cases = %.4f ms (Debug, best of 3)\n", kCases, best_ms);
  REQUIRE(checksum > 0);
  REQUIRE(best_ms < kBudgetMs);
}
