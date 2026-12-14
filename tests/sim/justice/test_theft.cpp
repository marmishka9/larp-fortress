// tests/sim/justice/test_theft.cpp — тесты задачи M41-JUSTICE-06
// (зона tests/sim/justice/**).
//
// Покрытие (acceptance tasks/M41/justice_theft.yaml):
//   * report_theft() заводит дело типа Theft без телесного урона (damage = 0)
//     с уликами и тиком; невалидные записи отвергаются целиком;
//   * recommended_verdict/evaluate_case для Theft: при доказанной вине —
//     Fine, при недостатке улик — Acquit; штраф fine_value > 0;
//   * эффект Fine: штраф, без срока и урона, справедливо — колония довольно;
//   * 1000 краж разбираются меньше чем за 2 мс Debug.
//
// Общее поведение M5-JUSTICE-01 проверяется в test_justice.cpp; нападения и
// убийства — в test_report.cpp / test_murder.cpp.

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

namespace {

nd::EntityId entity(std::uint32_t raw) {
  return static_cast<nd::EntityId>(raw);
}

} // namespace

TEST_CASE("sim_justice: report_theft opens a case without damage", "[sim_justice]") {
  nd::JusticeSystem system;
  const std::vector<nd::DefId> evidence{7, 8};

  const nd::CaseId id = system.report_theft(entity(10), entity(11), evidence, 555);
  REQUIRE(id != nd::JusticeSystem::kNoCase);
  REQUIRE(id == 0);
  REQUIRE(system.case_count() == 1);

  const nd::CrimeRecord* crime = system.crime(id);
  REQUIRE(crime != nullptr);
  REQUIRE(crime->type == nd::CrimeType::Theft);
  REQUIRE(crime->accused == entity(10));
  REQUIRE(crime->victim == entity(11));
  REQUIRE(crime->witnesses.empty());
  REQUIRE(crime->evidence.size() == 2);
  REQUIRE(crime->evidence[0] == 7);
  REQUIRE(crime->evidence[1] == 8);
  REQUIRE(crime->damage == 0.0f);
  REQUIRE(crime->tick == 555);

  // Нет обвиняемого или обвиняемый совпадает с жертвой — дело не заводится.
  REQUIRE(system.report_theft(nd::kNoEntity, entity(11), {}, 1) == nd::JusticeSystem::kNoCase);
  REQUIRE(system.report_theft(entity(10), entity(10), {}, 1) == nd::JusticeSystem::kNoCase);

  // Дубликат и kInvalidDef среди улик отвергаются целиком.
  REQUIRE(system.report_theft(entity(10), entity(11), {5, 5}, 1) == nd::JusticeSystem::kNoCase);
  REQUIRE(system.report_theft(entity(10), entity(11), {nd::kInvalidDef}, 1) ==
          nd::JusticeSystem::kNoCase);

  // Переполнение лимита улик тоже не создаёт дело.
  std::vector<nd::DefId> too_many;
  for (std::size_t i = 0; i <= nd::kMaxEvidence; ++i) {
    too_many.push_back(static_cast<nd::DefId>(100 + i));
  }
  REQUIRE(system.report_theft(entity(10), entity(11), too_many, 1) == nd::JusticeSystem::kNoCase);

  REQUIRE(system.case_count() == 1);
}

TEST_CASE("sim_justice: theft convicts to fine and acquits without evidence", "[sim_justice]") {
  nd::JusticeSystem system;

  // Две улики: 15 + 2 * 20 = 55, Guilty -> рекомендован Fine.
  const nd::CaseId guilty = system.report_theft(entity(10), entity(11), {3, 4}, 100);
  REQUIRE(guilty != nd::JusticeSystem::kNoCase);
  const nd::Investigation investigation = system.investigate(guilty);
  REQUIRE(investigation.suspicion == 55);
  REQUIRE(investigation.witness_count == 0);
  REQUIRE(investigation.evidence_count == 2);
  REQUIRE(investigation.outcome == nd::InvestigationOutcome::Guilty);
  REQUIRE(nd::recommended_verdict(nd::CrimeType::Theft, investigation) == nd::Verdict::Fine);

  const nd::CaseResult trial = system.auto_trial(guilty);
  REQUIRE(trial.judged);
  REQUIRE(trial.just);
  REQUIRE(trial.verdict == nd::Verdict::Fine);

  // Одна улика: 15 + 20 = 35, Insufficient -> Acquit.
  const nd::CaseId thin = system.report_theft(entity(30), entity(31), {5}, 101);
  REQUIRE(thin != nd::JusticeSystem::kNoCase);
  const nd::Investigation thin_investigation = system.investigate(thin);
  REQUIRE(thin_investigation.suspicion == 35);
  REQUIRE(thin_investigation.outcome == nd::InvestigationOutcome::Insufficient);
  REQUIRE(nd::recommended_verdict(nd::CrimeType::Theft, thin_investigation) == nd::Verdict::Acquit);

  const nd::CaseResult acquittal = system.auto_trial(thin);
  REQUIRE(acquittal.judged);
  REQUIRE(acquittal.just);
  REQUIRE(acquittal.verdict == nd::Verdict::Acquit);

  // Без улик: подозрение 15, Insufficient -> Acquit.
  const nd::CaseId empty = system.report_theft(entity(40), entity(41), {}, 102);
  REQUIRE(empty != nd::JusticeSystem::kNoCase);
  const nd::CaseResult empty_result = system.auto_trial(empty);
  REQUIRE(empty_result.just);
  REQUIRE(empty_result.verdict == nd::Verdict::Acquit);

  // Неизвестный номер: приговор не выносится.
  REQUIRE_FALSE(system.auto_trial(99).judged);
}

TEST_CASE("sim_justice: theft fine has value and no bodily harm", "[sim_justice]") {
  nd::CrimeRecord theft;
  theft.type = nd::CrimeType::Theft;
  theft.accused = entity(10);
  theft.victim = entity(11);
  theft.evidence.push_back(3);
  theft.evidence.push_back(4);

  const nd::CaseResult fine = nd::evaluate_case(theft, nd::Verdict::Fine);
  REQUIRE(fine.judged);
  REQUIRE(fine.just);
  REQUIRE(fine.investigation.outcome == nd::InvestigationOutcome::Guilty);
  REQUIRE(fine.effects.fine_value > 0);
  REQUIRE(fine.effects.fine_value == nd::crime_severity(nd::CrimeType::Theft) *
                                         static_cast<std::uint32_t>(nd::kFinePerSeverity));
  REQUIRE(fine.effects.prison_days == 0);
  REQUIRE(fine.effects.health_damage == 0.0f);
  REQUIRE(fine.effects.opinion_delta == nd::kOpinionFine);
  REQUIRE(fine.effects.colony_opinion_delta == nd::kJustColonyOpinion);

  // Несправедливо строгий приговор кражe снижает мнение колонии, но штраф у
  // Fine остаётся: последствия зависят от приговора, а не от истории.
  const nd::CaseResult harsh = nd::evaluate_case(theft, nd::Verdict::Prison);
  REQUIRE(harsh.judged);
  REQUIRE_FALSE(harsh.just);
  REQUIRE(harsh.effects.fine_value == 0);
  REQUIRE(harsh.effects.prison_days > 0);
  REQUIRE(harsh.effects.colony_opinion_delta == nd::kUnjustColonyOpinionHarsh);
}

TEST_CASE("sim_justice: 1000 thefts are tried under 2 ms in Debug", "[sim_justice][perf]") {
  constexpr std::uint32_t kCases = 1000;
  constexpr std::size_t kRounds = 3;
  constexpr double kBudgetMs = 2.0;

  // Наборы готовятся заранее: бюджет относится к разбору дел, а не к созданию
  // тестовых данных.
  std::vector<nd::JusticeSystem> systems(kRounds);
  for (nd::JusticeSystem& system : systems) {
    for (std::uint32_t i = 0; i < kCases; ++i) {
      std::vector<nd::DefId> evidence{static_cast<nd::DefId>(1 + (i % 50)),
                                      static_cast<nd::DefId>(1000 + (i % 50))};
      const nd::CaseId id = system.report_theft(entity(1000 + i * 4), entity(1001 + i * 4),
                                                std::move(evidence), 10 + i);
      REQUIRE(id != nd::JusticeSystem::kNoCase);
      REQUIRE(id == i);
    }
  }

  double best_ms = 0.0;
  std::uint64_t checksum = 0;
  for (std::size_t round = 0; round < kRounds; ++round) {
    nd::JusticeSystem& system = systems[round];
    const auto start = std::chrono::steady_clock::now();
    const std::size_t judged = system.tribunal();
    const auto end = std::chrono::steady_clock::now();
    REQUIRE(judged == kCases);

    const double elapsed_ms = std::chrono::duration<double, std::milli>(end - start).count();
    if (round == 0 || elapsed_ms < best_ms) {
      best_ms = elapsed_ms;
    }

    std::uint64_t round_checksum = 0;
    for (std::uint32_t i = 0; i < kCases; ++i) {
      const nd::CaseResult* result = system.result(i);
      REQUIRE(result != nullptr);
      REQUIRE(result->judged);
      REQUIRE(result->verdict == nd::Verdict::Fine);
      round_checksum += static_cast<std::uint64_t>(result->effects.fine_value);
    }
    checksum = round_checksum;
  }

  std::printf("sim_justice theft perf: %u cases = %.4f ms (Debug, best of 3)\n", kCases, best_ms);
  REQUIRE(checksum > 0);
  REQUIRE(best_ms < kBudgetMs);
}
