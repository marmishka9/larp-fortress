// tests/sim/justice/test_theft.cpp — тесты задач M41-JUSTICE-06 / M44-JUSTICE-07
// (зона tests/sim/justice/**).
//
// Покрытие (acceptance tasks/M44/justice_theft_fix.yaml):
//   * report_theft(thief, victim, witnesses, evidence, tick) по образцу
//     report_assault: заводит дело Theft без телесного урона (damage = 0) со
//     свидетелями, уликами и тиком; невалидные записи отвергаются целиком;
//   * один свидетель делает кражу Guilty (15 + 35 = 50) -> Fine;
//   * для Theft повторяющиеся DefId в evidence допустимы и считаются каждое
//     вхождение (3 одинаковые улики -> дело, 15 + 60 = 75, Guilty);
//   * 9+ улик для Theft отвергаются (kNoCase), как и для остальных типов;
//     restore_case с таким делом тоже возвращает kNoCase;
//   * recommended_verdict/evaluate_case для Theft: Guilty -> Fine, недостаток
//     улик -> Acquit; штраф fine_value > 0;
//   * 1000 краж разбираются меньше чем за 2 мс Debug.
//
// Общее поведение M5-JUSTICE-01 проверяется в test_justice.cpp; нападения и
// убийства — в test_report.cpp / test_murder.cpp; restore — в test_restore.cpp.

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

void check_same_result(const nd::CaseResult& lhs, const nd::CaseResult& rhs) {
  REQUIRE(lhs.investigation.suspicion == rhs.investigation.suspicion);
  REQUIRE(lhs.investigation.witness_count == rhs.investigation.witness_count);
  REQUIRE(lhs.investigation.evidence_count == rhs.investigation.evidence_count);
  REQUIRE(lhs.investigation.outcome == rhs.investigation.outcome);
  REQUIRE(lhs.verdict == rhs.verdict);
  REQUIRE(lhs.judged == rhs.judged);
  REQUIRE(lhs.just == rhs.just);
  REQUIRE(lhs.effects.opinion_delta == rhs.effects.opinion_delta);
  REQUIRE(lhs.effects.prison_days == rhs.effects.prison_days);
  REQUIRE(lhs.effects.health_damage == rhs.effects.health_damage);
  REQUIRE(lhs.effects.fine_value == rhs.effects.fine_value);
  REQUIRE(lhs.effects.colony_opinion_delta == rhs.effects.colony_opinion_delta);
}

} // namespace

TEST_CASE("sim_justice: report_theft opens a case with witnesses", "[sim_justice]") {
  nd::JusticeSystem system;
  const std::vector<nd::EntityId> witnesses{entity(20)};
  const std::vector<nd::DefId> evidence{7, 8};

  const nd::CaseId id = system.report_theft(entity(10), entity(11), witnesses, evidence, 555);
  REQUIRE(id != nd::JusticeSystem::kNoCase);
  REQUIRE(id == 0);
  REQUIRE(system.case_count() == 1);

  const nd::CrimeRecord* crime = system.crime(id);
  REQUIRE(crime != nullptr);
  REQUIRE(crime->type == nd::CrimeType::Theft);
  REQUIRE(crime->accused == entity(10));
  REQUIRE(crime->victim == entity(11));
  REQUIRE(crime->witnesses.size() == 1);
  REQUIRE(crime->witnesses[0] == entity(20));
  REQUIRE(crime->evidence.size() == 2);
  REQUIRE(crime->evidence[0] == 7);
  REQUIRE(crime->evidence[1] == 8);
  REQUIRE(crime->damage == 0.0f);
  REQUIRE(crime->tick == 555);

  // Нет обвиняемого или обвиняемый совпадает с жертвой — дело не заводится.
  REQUIRE(system.report_theft(nd::kNoEntity, entity(11), {}, {}, 1) == nd::JusticeSystem::kNoCase);
  REQUIRE(system.report_theft(entity(10), entity(10), {}, {}, 1) == nd::JusticeSystem::kNoCase);

  // kInvalidDef среди улик отвергается целиком.
  REQUIRE(system.report_theft(entity(10), entity(11), {}, {nd::kInvalidDef}, 1) ==
          nd::JusticeSystem::kNoCase);

  // Слишком много свидетелей — невалидная запись.
  std::vector<nd::EntityId> too_many_witnesses;
  for (std::size_t i = 0; i <= nd::kMaxWitnesses; ++i) {
    too_many_witnesses.push_back(entity(static_cast<std::uint32_t>(100 + i)));
  }
  REQUIRE(system.report_theft(entity(10), entity(11), too_many_witnesses, {}, 1) ==
          nd::JusticeSystem::kNoCase);

  // Повторяющиеся улики для Theft допустимы: каждое вхождение — отдельная
  // улика. Дело создаётся, а не отвергается.
  const nd::CaseId repeated = system.report_theft(entity(30), entity(31), {}, {5, 5, 5}, 2);
  REQUIRE(repeated != nd::JusticeSystem::kNoCase);
  const nd::CrimeRecord* repeated_crime = system.crime(repeated);
  REQUIRE(repeated_crime != nullptr);
  REQUIRE(repeated_crime->evidence.size() == 3);
  REQUIRE(nd::is_valid_crime(*repeated_crime));

  REQUIRE(system.case_count() == 2);
}

TEST_CASE("sim_justice: one theft witness is enough for a guilty verdict", "[sim_justice]") {
  nd::JusticeSystem system;

  // Один свидетель без улик: 15 + 35 = 50 — ровно порог вины.
  const nd::CaseId id = system.report_theft(entity(10), entity(11), {entity(20)}, {}, 100);
  REQUIRE(id != nd::JusticeSystem::kNoCase);

  const nd::Investigation investigation = system.investigate(id);
  REQUIRE(investigation.suspicion == 50);
  REQUIRE(investigation.witness_count == 1);
  REQUIRE(investigation.evidence_count == 0);
  REQUIRE(investigation.outcome == nd::InvestigationOutcome::Guilty);
  REQUIRE(nd::recommended_verdict(nd::CrimeType::Theft, investigation) == nd::Verdict::Fine);

  const nd::CaseResult trial = system.auto_trial(id);
  REQUIRE(trial.judged);
  REQUIRE(trial.just);
  REQUIRE(trial.verdict == nd::Verdict::Fine);
  REQUIRE(trial.effects.fine_value > 0);
  REQUIRE(trial.effects.health_damage == 0.0f);
}

TEST_CASE("sim_justice: theft evidence repeats count", "[sim_justice]") {
  nd::JusticeSystem system;

  // 3 одинаковые улики: 15 + 3 * 20 = 75, Guilty -> Fine.
  const nd::CaseId repeated = system.report_theft(entity(10), entity(11), {}, {7, 7, 7}, 100);
  REQUIRE(repeated != nd::JusticeSystem::kNoCase);
  const nd::Investigation repeated_investigation = system.investigate(repeated);
  REQUIRE(repeated_investigation.evidence_count == 3);
  REQUIRE(repeated_investigation.suspicion == 75);
  REQUIRE(repeated_investigation.outcome == nd::InvestigationOutcome::Guilty);
  REQUIRE(system.auto_trial(repeated).verdict == nd::Verdict::Fine);

  // Старое поведение для уникальных улик в пределах лимита сохранено:
  // две улики — 55 Guilty, одна — 35 Insufficient -> Acquit.
  const nd::CaseId two = system.report_theft(entity(30), entity(31), {}, {3, 4}, 102);
  REQUIRE(system.investigate(two).suspicion == 55);
  REQUIRE(system.investigate(two).outcome == nd::InvestigationOutcome::Guilty);
  const nd::CaseId one = system.report_theft(entity(40), entity(41), {}, {5}, 103);
  REQUIRE(system.investigate(one).suspicion == 35);
  REQUIRE(system.investigate(one).outcome == nd::InvestigationOutcome::Insufficient);
  REQUIRE(system.auto_trial(one).verdict == nd::Verdict::Acquit);

  // Без улик: 15, Insufficient -> Acquit.
  const nd::CaseId empty = system.report_theft(entity(50), entity(51), {}, {}, 104);
  REQUIRE(system.auto_trial(empty).verdict == nd::Verdict::Acquit);
}

TEST_CASE("sim_justice: theft with 9 evidence is rejected", "[sim_justice]") {
  nd::JusticeSystem system;

  // Граница: 8 улик (kMaxEvidence) ещё валидны.
  std::vector<nd::DefId> eight;
  for (std::size_t i = 0; i < nd::kMaxEvidence; ++i) {
    eight.push_back(static_cast<nd::DefId>(100 + i));
  }
  REQUIRE(system.report_theft(entity(10), entity(11), {}, eight, 100) !=
          nd::JusticeSystem::kNoCase);
  REQUIRE(system.case_count() == 1);

  // 9 разных улик: предел kMaxEvidence действует и для Theft.
  std::vector<nd::DefId> nine;
  for (std::size_t i = 0; i < nd::kMaxEvidence + 1; ++i) {
    nine.push_back(static_cast<nd::DefId>(100 + i));
  }
  REQUIRE(nine.size() > nd::kMaxEvidence);
  REQUIRE(system.report_theft(entity(20), entity(21), {}, nine, 101) == nd::JusticeSystem::kNoCase);
  REQUIRE(system.case_count() == 1);

  nd::CrimeRecord crime;
  crime.type = nd::CrimeType::Theft;
  crime.accused = entity(30);
  crime.victim = entity(31);
  crime.evidence = nine;
  crime.tick = 102;
  REQUIRE_FALSE(nd::is_valid_crime(crime));
  REQUIRE(system.record_crime(crime) == nd::JusticeSystem::kNoCase);
  REQUIRE(system.restore_case(crime, nd::Verdict::Fine) == nd::JusticeSystem::kNoCase);
  REQUIRE(system.case_count() == 1);
}

TEST_CASE("sim_justice: theft with 300 evidence does not create a case", "[sim_justice]") {
  nd::JusticeSystem system;

  // 300 улик (в том числе повторы одного DefId) не должны ни создавать дело,
  // ни проходить restore/record: список ограничен kMaxEvidence целиком.
  std::vector<nd::DefId> many(300, static_cast<nd::DefId>(7));
  REQUIRE(many.size() > nd::kMaxEvidence);
  REQUIRE(system.report_theft(entity(10), entity(11), {entity(20)}, many, 200) ==
          nd::JusticeSystem::kNoCase);
  REQUIRE(system.case_count() == 0);

  nd::CrimeRecord crime;
  crime.type = nd::CrimeType::Theft;
  crime.accused = entity(10);
  crime.victim = entity(11);
  crime.witnesses.push_back(entity(20));
  crime.evidence = many;
  crime.tick = 201;
  REQUIRE_FALSE(nd::is_valid_crime(crime));
  REQUIRE(system.record_crime(crime) == nd::JusticeSystem::kNoCase);
  REQUIRE(system.restore_case(crime, nd::Verdict::Fine) == nd::JusticeSystem::kNoCase);
  REQUIRE(system.case_count() == 0);
}

TEST_CASE("sim_justice: restore_case preserves repeated theft evidence", "[sim_justice]") {
  nd::JusticeSystem system;

  // 8 записей улик, три из них повторяются: restore_case не должен ни
  // отвергать дело, ни терять повторы (лимит kMaxEvidence соблюдён).
  nd::CrimeRecord theft;
  theft.type = nd::CrimeType::Theft;
  theft.accused = entity(10);
  theft.victim = entity(11);
  theft.witnesses.push_back(entity(20));
  theft.evidence = {7, 7, 7, 8, 9, 10, 11, 12};
  theft.tick = 777;

  REQUIRE(nd::is_valid_crime(theft));
  const nd::CaseId id = system.restore_case(theft, nd::Verdict::Fine);
  REQUIRE(id != nd::JusticeSystem::kNoCase);
  REQUIRE(system.case_count() == 1);

  const nd::CrimeRecord* stored = system.crime(id);
  REQUIRE(stored != nullptr);
  REQUIRE(stored->evidence.size() == 8);
  REQUIRE(stored->evidence[0] == 7);
  REQUIRE(stored->evidence[1] == 7);
  REQUIRE(stored->evidence[2] == 7);
  REQUIRE(stored->witnesses.size() == 1);
  REQUIRE(stored->witnesses[0] == entity(20));
  REQUIRE(stored->damage == 0.0f);
  REQUIRE(stored->tick == 777);

  const nd::CaseResult* result = system.result(id);
  REQUIRE(result != nullptr);
  REQUIRE(result->judged);
  REQUIRE(result->verdict == nd::Verdict::Fine);
  check_same_result(*result, nd::evaluate_case(theft, nd::Verdict::Fine));

  // Идемпотентный повтор того же дела не создаёт новое.
  REQUIRE(system.restore_case(theft, nd::Verdict::Fine) == id);
  REQUIRE(system.case_count() == 1);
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
      const nd::CaseId id = system.report_theft(entity(1000 + i * 4), entity(1001 + i * 4), {},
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
