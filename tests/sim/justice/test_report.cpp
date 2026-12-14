// tests/sim/justice/test_report.cpp — тесты задачи M29-JUSTICE-02
// (зона tests/sim/justice/**).
//
// Покрытие (acceptance tasks/M29/justice_report.yaml):
//   * report_assault() заводит дело типа Assault с обвиняемым, жертвой,
//     свидетелями, уликами, уроном и тиком; невалидные записи отвергаются;
//   * auto_trial() выносит детерминированный приговор по уликам, свидетелям и
//     тяжести: Acquit при недостатке доказательств, иначе Fine/Prison/Beating/
//     Exile с последствиями (штраф, срок, урон, мнение);
//   * tribunal() автоматически судит все неразобранные дела и не пересматривает
//     уже вынесенные (апелляции остаются в силе);
//   * 1000 зарегистрированных нападений разбираются меньше чем за 2 мс Debug.
//
// Существующее поведение M5-JUSTICE-01 проверяется в test_justice.cpp; бюджет
// разбора сохранённых дел — в test_perf.cpp.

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

TEST_CASE("sim_justice: report_assault opens a case", "[sim_justice]") {
  nd::JusticeSystem system;
  const std::uint32_t witnesses[] = {20, 21};
  const std::vector<nd::EntityId> witness_list{entity(witnesses[0]), entity(witnesses[1])};
  const std::vector<nd::DefId> evidence{3, 4};

  const nd::CaseId id =
      system.report_assault(entity(10), entity(11), witness_list, evidence, 0.25f, 777);
  REQUIRE(id != nd::JusticeSystem::kNoCase);
  REQUIRE(id == 0);
  REQUIRE(system.case_count() == 1);

  const nd::CrimeRecord* crime = system.crime(id);
  REQUIRE(crime != nullptr);
  REQUIRE(crime->type == nd::CrimeType::Assault);
  REQUIRE(crime->accused == entity(10));
  REQUIRE(crime->victim == entity(11));
  REQUIRE(crime->witnesses.size() == 2);
  REQUIRE(crime->witnesses[0] == entity(20));
  REQUIRE(crime->witnesses[1] == entity(21));
  REQUIRE(crime->evidence.size() == 2);
  REQUIRE(crime->evidence[0] == 3);
  REQUIRE(crime->evidence[1] == 4);
  REQUIRE(crime->damage == 0.25f);
  REQUIRE(crime->tick == 777);

  // Нет обвиняемого или обвиняемый совпадает с жертвой — дело не заводится.
  REQUIRE(system.report_assault(nd::kNoEntity, entity(11), {}, {}, 0.1f, 1) ==
          nd::JusticeSystem::kNoCase);
  REQUIRE(system.report_assault(entity(10), entity(10), {}, {}, 0.1f, 1) ==
          nd::JusticeSystem::kNoCase);
  REQUIRE(system.case_count() == 1);

  // Слишком много свидетелей и дубликат улики отвергаются целиком.
  std::vector<nd::EntityId> too_many;
  for (std::size_t i = 0; i <= nd::kMaxWitnesses; ++i) {
    too_many.push_back(entity(static_cast<std::uint32_t>(100 + i)));
  }
  REQUIRE(system.report_assault(entity(10), entity(11), too_many, {}, 0.1f, 1) ==
          nd::JusticeSystem::kNoCase);
  REQUIRE(system.report_assault(entity(10), entity(11), {}, {5, 5}, 0.1f, 1) ==
          nd::JusticeSystem::kNoCase);
  REQUIRE(system.case_count() == 1);

  // Урон зажимается в 0..1 и не ломает дел/приговор.
  const nd::CaseId high = system.report_assault(entity(30), entity(31), {}, {}, 2.0f, 2);
  REQUIRE(high != nd::JusticeSystem::kNoCase);
  REQUIRE(system.crime(high)->damage == 1.0f);

  const nd::CaseId negative = system.report_assault(entity(40), entity(41), {}, {}, -1.0f, 3);
  REQUIRE(negative != nd::JusticeSystem::kNoCase);
  REQUIRE(system.crime(negative)->damage == 0.0f);
}

TEST_CASE("sim_justice: auto_trial convicts the guilty and acquits the rest", "[sim_justice]") {
  nd::JusticeSystem system;

  // 1 свидетель + 1 улика: 20 + 12 + 20 = 52, Guilty, урон мал -> Beating.
  const nd::CaseId beating =
      system.report_assault(entity(10), entity(11), {entity(20)}, {3}, 0.1f, 100);
  REQUIRE(beating != nd::JusticeSystem::kNoCase);
  REQUIRE(system.result(beating) == nullptr);
  const nd::CaseResult beating_result = system.auto_trial(beating);
  REQUIRE(beating_result.judged);
  REQUIRE(beating_result.just);
  REQUIRE(beating_result.investigation.outcome == nd::InvestigationOutcome::Guilty);
  REQUIRE(beating_result.verdict == nd::Verdict::Beating);
  REQUIRE(beating_result.effects.opinion_delta == nd::kOpinionBeating);
  REQUIRE(beating_result.effects.health_damage > 0.17f);
  REQUIRE(beating_result.effects.health_damage < 0.19f);
  REQUIRE(beating_result.effects.prison_days == 0);
  REQUIRE(beating_result.effects.fine_value == 0);
  REQUIRE(beating_result.effects.colony_opinion_delta == nd::kJustColonyOpinion);
  REQUIRE(system.result(beating) != nullptr);

  // Повторный авторазбор детерминирован и не зависит от истории.
  check_same_result(beating_result, system.auto_trial(beating));

  // Улики есть, но урон тяжёлый -> Exile, несмотря на подозрение 52.
  const nd::CaseId grave =
      system.report_assault(entity(30), entity(31), {entity(40)}, {7}, 0.75f, 101);
  const nd::CaseResult grave_result = system.auto_trial(grave);
  REQUIRE(grave_result.judged);
  REQUIRE(grave_result.just);
  REQUIRE(grave_result.verdict == nd::Verdict::Exile);
  REQUIRE(grave_result.effects.opinion_delta == nd::kOpinionExile);
  REQUIRE(grave_result.effects.health_damage == 0.0f);
  REQUIRE(grave_result.effects.prison_days == 0);

  // Подозрение на потолке (8 свидетелей) -> Exile даже без урона.
  std::vector<nd::EntityId> many_witnesses;
  for (std::uint32_t i = 0; i < nd::kMaxWitnesses; ++i) {
    many_witnesses.push_back(entity(200 + i));
  }
  const nd::CaseId proven =
      system.report_assault(entity(50), entity(51), many_witnesses, {}, 0.0f, 102);
  const nd::CaseResult proven_result = system.auto_trial(proven);
  REQUIRE(proven_result.judged);
  REQUIRE(proven_result.just);
  REQUIRE(proven_result.investigation.suspicion == nd::kMaxSuspicion);
  REQUIRE(proven_result.verdict == nd::Verdict::Exile);

  // Мало улик: подозрение 20, Insufficient -> Acquit, даже если урон огромен.
  const nd::CaseId innocent = system.report_assault(entity(60), entity(61), {}, {}, 1.0f, 103);
  const nd::CaseResult innocent_result = system.auto_trial(innocent);
  REQUIRE(innocent_result.judged);
  REQUIRE(innocent_result.just);
  REQUIRE(innocent_result.investigation.outcome == nd::InvestigationOutcome::Insufficient);
  REQUIRE(innocent_result.verdict == nd::Verdict::Acquit);
  REQUIRE(innocent_result.effects.opinion_delta == nd::kOpinionAcquit);
  REQUIRE(innocent_result.effects.colony_opinion_delta == nd::kJustColonyOpinion);
  REQUIRE(innocent_result.effects.fine_value == 0);
  REQUIRE(innocent_result.effects.prison_days == 0);
  REQUIRE(innocent_result.effects.health_damage == 0.0f);

  // Неизвестный номер: приговор не выносится.
  REQUIRE_FALSE(system.auto_trial(99).judged);
}

TEST_CASE("sim_justice: tribunal judges pending cases and keeps appeals", "[sim_justice]") {
  nd::JusticeSystem system;

  // 0: доказанное нападение с тяжёлым уроном -> Exile.
  const nd::CaseId grave =
      system.report_assault(entity(10), entity(11), {entity(20)}, {3}, 0.8f, 100);
  // 1: нет доказательств -> Acquit.
  const nd::CaseId thin = system.report_assault(entity(30), entity(31), {}, {}, 0.9f, 101);
  // 2: один свидетель без улик: 20 + 12 = 32, Insufficient -> Acquit.
  const nd::CaseId weak =
      system.report_assault(entity(40), entity(41), {entity(50)}, {}, 0.1f, 102);
  // 3: доказанная кража (не Assault): 15 + 12 + 40 = 67, Guilty -> Fine.
  nd::CrimeRecord theft;
  theft.type = nd::CrimeType::Theft;
  theft.accused = entity(60);
  theft.victim = entity(61);
  theft.witnesses.push_back(entity(62));
  theft.evidence.push_back(4);
  theft.evidence.push_back(5);
  theft.tick = 103;
  const nd::CaseId fine = system.record_crime(theft);
  REQUIRE(fine != nd::JusticeSystem::kNoCase);

  REQUIRE(system.tribunal() == 4);
  REQUIRE(system.result(grave)->verdict == nd::Verdict::Exile);
  REQUIRE(system.result(thin)->verdict == nd::Verdict::Acquit);
  REQUIRE(system.result(weak)->verdict == nd::Verdict::Acquit);
  REQUIRE(system.result(fine)->verdict == nd::Verdict::Fine);
  REQUIRE(system.result(fine)->effects.fine_value > 0);

  // Уже разобранные дела повторно не судятся.
  REQUIRE(system.tribunal() == 0);

  // Апелляция переживает tribunal(): автоматический суд не перетирает её.
  const nd::CaseResult appeal = system.apply_verdict(grave, nd::Verdict::Acquit);
  REQUIRE(appeal.judged);
  REQUIRE(appeal.verdict == nd::Verdict::Acquit);
  REQUIRE(system.tribunal() == 0);
  REQUIRE(system.result(grave)->verdict == nd::Verdict::Acquit);

  // Новое дело после tribunal() разбирается следующим вызовом.
  const nd::CaseId later =
      system.report_assault(entity(70), entity(71), {entity(72)}, {8}, 0.2f, 104);
  REQUIRE(later != nd::JusticeSystem::kNoCase);
  REQUIRE(system.result(later) == nullptr);
  REQUIRE(system.tribunal() == 1);
  REQUIRE(system.result(later)->verdict == nd::Verdict::Beating);
}

TEST_CASE("sim_justice: automatic trials are deterministic", "[sim_justice]") {
  auto run = [](nd::JusticeSystem& system) {
    for (std::uint32_t i = 0; i < 24; ++i) {
      std::vector<nd::EntityId> witnesses;
      const std::uint32_t witness_count = i % (nd::kMaxWitnesses + 1);
      for (std::uint32_t w = 0; w < witness_count; ++w) {
        witnesses.push_back(entity(2000 + i * 16 + w));
      }
      std::vector<nd::DefId> evidence;
      const std::uint32_t evidence_count = i % 3;
      for (std::uint32_t e = 0; e < evidence_count; ++e) {
        evidence.push_back(static_cast<nd::DefId>(1 + i * 3 + e));
      }
      const float damage = static_cast<float>(i % 5) * 0.2f;
      const nd::CaseId id =
          system.report_assault(entity(1000 + i * 16), entity(1001 + i * 16), std::move(witnesses),
                                std::move(evidence), damage, 100 + i);
      REQUIRE(id == i);
    }
    REQUIRE(system.tribunal() == 24);
  };

  nd::JusticeSystem lhs;
  nd::JusticeSystem rhs;
  run(lhs);
  run(rhs);

  REQUIRE(lhs.case_count() == rhs.case_count());
  REQUIRE(lhs.case_count() == 24);
  for (std::uint32_t i = 0; i < 24; ++i) {
    const nd::CaseResult* left = lhs.result(i);
    const nd::CaseResult* right = rhs.result(i);
    REQUIRE(left != nullptr);
    REQUIRE(right != nullptr);
    check_same_result(*left, *right);
  }
}

TEST_CASE("sim_justice: 1000 reported assaults are tried under 2 ms in Debug",
          "[sim_justice][perf]") {
  constexpr std::uint32_t kCases = 1000;
  constexpr std::size_t kRounds = 3;
  constexpr double kBudgetMs = 2.0;

  // Готовим три одинаковых набора заранее: бюджет относится к разбору дел, а
  // не к созданию тестовых данных.
  std::vector<nd::JusticeSystem> systems(kRounds);
  for (nd::JusticeSystem& system : systems) {
    for (std::uint32_t i = 0; i < kCases; ++i) {
      std::vector<nd::EntityId> witnesses{entity(2000 + i * 4), entity(2001 + i * 4)};
      std::vector<nd::DefId> evidence{static_cast<nd::DefId>(1 + (i % 100))};
      const float damage = (i % 3 == 0) ? 0.7f : 0.1f;
      const nd::CaseId id =
          system.report_assault(entity(1000 + i * 4), entity(1001 + i * 4), std::move(witnesses),
                                std::move(evidence), damage, 10 + i);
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
      round_checksum += static_cast<std::uint64_t>(result->verdict) + 1;
    }
    checksum = round_checksum;
  }

  std::printf("sim_justice report/tribunal perf: %u cases = %.4f ms (Debug, best of 3)\n", kCases,
              best_ms);
  REQUIRE(checksum > 0);
  REQUIRE(best_ms < kBudgetMs);
}
