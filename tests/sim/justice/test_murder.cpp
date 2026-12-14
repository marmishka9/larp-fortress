// tests/sim/justice/test_murder.cpp — тесты задачи M33-JUSTICE-03
// (зона tests/sim/justice/**).
//
// Покрытие (acceptance tasks/M33/justice_murder.yaml):
//   * CrimeType::Murder добавлен перед Count, старые значения и имена не
//     сдвинуты; crime_type_name/crime_severity/is_valid_crime_type учитывают
//     убийство;
//   * report_murder() заводит дело типа Murder с уроном 1.0; невалидные записи
//     отвергаются целиком;
//   * при доказанной вине рекомендован Exile, при недостатке улик — Acquit;
//   * эффекты убийства: полный урон здоровью, без тюремного срока, отрицательный
//     сдвиг мнения колонии;
//   * 1000 убийств разбираются меньше чем за 2 мс Debug.
//
// Остальное поведение M5-JUSTICE-01/M29-JUSTICE-02 — в test_justice.cpp и
// test_report.cpp.

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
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

// Дело об убийстве без свидетелей и улик: `base` — обвиняемый, `base + 1` —
// жертва.
nd::CrimeRecord make_murder(std::uint32_t base) {
  nd::CrimeRecord crime;
  crime.type = nd::CrimeType::Murder;
  crime.accused = entity(base);
  crime.victim = entity(base + 1);
  crime.damage = 1.0f;
  return crime;
}

} // namespace

TEST_CASE("sim_justice: murder crime type is stable and valid", "[sim_justice]") {
  // Старые значения не сдвинуты: Murder вставлен перед Count.
  REQUIRE(static_cast<std::uint8_t>(nd::CrimeType::Assault) == 0);
  REQUIRE(static_cast<std::uint8_t>(nd::CrimeType::Theft) == 1);
  REQUIRE(static_cast<std::uint8_t>(nd::CrimeType::Trespass) == 2);
  REQUIRE(static_cast<std::uint8_t>(nd::CrimeType::Disobedience) == 3);
  REQUIRE(static_cast<std::uint8_t>(nd::CrimeType::Murder) == 4);
  REQUIRE(static_cast<std::uint8_t>(nd::CrimeType::Count) == 5);

  // Имя стабильно и не пустое; Count по-прежнему невалиден.
  REQUIRE(std::strcmp(nd::crime_type_name(nd::CrimeType::Murder), "murder") == 0);
  REQUIRE(std::strcmp(nd::crime_type_name(nd::CrimeType::Assault), "assault") == 0);
  REQUIRE(std::strcmp(nd::crime_type_name(nd::CrimeType::Count), "unknown") == 0);
  REQUIRE(nd::is_valid_crime_type(nd::CrimeType::Murder));
  REQUIRE_FALSE(nd::is_valid_crime_type(nd::CrimeType::Count));

  // Тяжесть убийства — максимальная в шкале 1..3 и не ниже прочих типов.
  REQUIRE(nd::crime_severity(nd::CrimeType::Murder) == 3);
  REQUIRE(nd::crime_severity(nd::CrimeType::Murder) >= nd::crime_severity(nd::CrimeType::Assault));
  REQUIRE(nd::crime_severity(nd::CrimeType::Murder) >= nd::crime_severity(nd::CrimeType::Theft));
  REQUIRE(nd::crime_severity(nd::CrimeType::Murder) >=
          nd::crime_severity(nd::CrimeType::Disobedience));

  // Дело с новым типом проходит общую валидацию.
  REQUIRE(nd::is_valid_crime(make_murder(10)));
}

TEST_CASE("sim_justice: report_murder opens a case", "[sim_justice]") {
  nd::JusticeSystem system;
  const std::vector<nd::EntityId> witnesses{entity(20), entity(21)};
  const std::vector<nd::DefId> evidence{3, 4};

  const nd::CaseId id = system.report_murder(entity(10), entity(11), witnesses, evidence, 777);
  REQUIRE(id != nd::JusticeSystem::kNoCase);
  REQUIRE(id == 0);
  REQUIRE(system.case_count() == 1);

  const nd::CrimeRecord* crime = system.crime(id);
  REQUIRE(crime != nullptr);
  REQUIRE(crime->type == nd::CrimeType::Murder);
  REQUIRE(crime->accused == entity(10));
  REQUIRE(crime->victim == entity(11));
  REQUIRE(crime->witnesses.size() == 2);
  REQUIRE(crime->witnesses[0] == entity(20));
  REQUIRE(crime->witnesses[1] == entity(21));
  REQUIRE(crime->evidence.size() == 2);
  REQUIRE(crime->evidence[0] == 3);
  REQUIRE(crime->evidence[1] == 4);
  REQUIRE(crime->damage == 1.0f);
  REQUIRE(crime->tick == 777);

  // Нет обвиняемого или обвиняемый совпадает с жертвой — дело не заводится.
  REQUIRE(system.report_murder(nd::kNoEntity, entity(11), {}, {}, 1) == nd::JusticeSystem::kNoCase);
  REQUIRE(system.report_murder(entity(10), entity(10), {}, {}, 1) == nd::JusticeSystem::kNoCase);

  // Слишком много свидетелей и дубликат улики отвергаются целиком.
  std::vector<nd::EntityId> too_many;
  for (std::size_t i = 0; i <= nd::kMaxWitnesses; ++i) {
    too_many.push_back(entity(static_cast<std::uint32_t>(100 + i)));
  }
  REQUIRE(system.report_murder(entity(10), entity(11), too_many, {}, 1) ==
          nd::JusticeSystem::kNoCase);
  REQUIRE(system.report_murder(entity(10), entity(11), {}, {5, 5}, 1) ==
          nd::JusticeSystem::kNoCase);
  REQUIRE(system.case_count() == 1);
}

TEST_CASE("sim_justice: murder convicts to exile and acquits without evidence", "[sim_justice]") {
  nd::JusticeSystem system;

  // 1 свидетель + 1 улика: 25 + 12 + 20 = 57, Guilty.
  const nd::CaseId guilty = system.report_murder(entity(10), entity(11), {entity(20)}, {3}, 100);
  REQUIRE(guilty != nd::JusticeSystem::kNoCase);
  const nd::Investigation investigation = system.investigate(guilty);
  REQUIRE(investigation.suspicion == 57);
  REQUIRE(investigation.outcome == nd::InvestigationOutcome::Guilty);
  REQUIRE(nd::recommended_verdict(nd::CrimeType::Murder, investigation) == nd::Verdict::Exile);

  const nd::CaseResult trial = system.auto_trial(guilty);
  REQUIRE(trial.judged);
  REQUIRE(trial.just);
  REQUIRE(trial.verdict == nd::Verdict::Exile);

  // Без улик и свидетелей подозрение 25 -> Insufficient -> Acquit. Полный урон
  // сам по себе вину не доказывает.
  const nd::CaseId thin = system.report_murder(entity(30), entity(31), {}, {}, 101);
  REQUIRE(thin != nd::JusticeSystem::kNoCase);
  REQUIRE(system.crime(thin)->damage == 1.0f);
  const nd::Investigation thin_investigation = system.investigate(thin);
  REQUIRE(thin_investigation.outcome == nd::InvestigationOutcome::Insufficient);
  REQUIRE(nd::recommended_verdict(nd::CrimeType::Murder, thin_investigation) ==
          nd::Verdict::Acquit);

  const nd::CaseResult acquittal = system.auto_trial(thin);
  REQUIRE(acquittal.judged);
  REQUIRE(acquittal.just);
  REQUIRE(acquittal.verdict == nd::Verdict::Acquit);

  // Неизвестный номер: приговор не выносится.
  REQUIRE_FALSE(system.auto_trial(99).judged);
}

TEST_CASE("sim_justice: murder effects reflect the killing", "[sim_justice]") {
  // Доказанное убийство: изгнание, полный урон здоровью, без срока.
  nd::CrimeRecord murder = make_murder(10);
  murder.witnesses.push_back(entity(20));
  murder.evidence.push_back(3);

  const nd::CaseResult convict = nd::evaluate_case(murder, nd::Verdict::Exile);
  REQUIRE(convict.judged);
  REQUIRE(convict.just);
  REQUIRE(convict.effects.health_damage == 1.0f);
  REQUIRE(convict.effects.prison_days == 0);
  REQUIRE(convict.effects.opinion_delta == nd::kOpinionExile);
  REQUIRE(convict.effects.colony_opinion_delta < 0);
  REQUIRE(convict.effects.colony_opinion_delta == nd::kJustColonyOpinion + nd::kMurderColonyShock);

  // Несправедливо мягкий приговор убийце: урон и отсутствие срока сохраняются,
  // мнение колонии всё равно отрицательное (шок от убийства).
  const nd::CaseResult lenient = nd::evaluate_case(murder, nd::Verdict::Prison);
  REQUIRE(lenient.judged);
  REQUIRE_FALSE(lenient.just);
  REQUIRE(lenient.effects.health_damage == 1.0f);
  REQUIRE(lenient.effects.prison_days == 0);
  REQUIRE(lenient.effects.opinion_delta == nd::kOpinionPrison + nd::kUnjustGrievance);
  REQUIRE(lenient.effects.colony_opinion_delta < 0);
  REQUIRE(lenient.effects.colony_opinion_delta ==
          nd::kUnjustColonyOpinionLenient + nd::kMurderColonyShock);

  // Оправдание ничего не наносит обвиняемому: обычные последствия Acquit и
  // положительное мнение колонии о справедливом оправдании.
  nd::CrimeRecord thin = make_murder(30);
  const nd::CaseResult acquit = nd::evaluate_case(thin, nd::Verdict::Acquit);
  REQUIRE(acquit.judged);
  REQUIRE(acquit.just);
  REQUIRE(acquit.effects.health_damage == 0.0f);
  REQUIRE(acquit.effects.prison_days == 0);
  REQUIRE(acquit.effects.opinion_delta == nd::kOpinionAcquit);
  REQUIRE(acquit.effects.colony_opinion_delta == nd::kJustColonyOpinion);
  REQUIRE(acquit.effects.colony_opinion_delta > 0);
}

TEST_CASE("sim_justice: 1000 murders are tried under 2 ms in Debug", "[sim_justice][perf]") {
  constexpr std::uint32_t kCases = 1000;
  constexpr std::size_t kRounds = 3;
  constexpr double kBudgetMs = 2.0;

  // Наборы готовятся заранее: бюджет относится к разбору дел, а не к созданию
  // тестовых данных.
  std::vector<nd::JusticeSystem> systems(kRounds);
  for (nd::JusticeSystem& system : systems) {
    for (std::uint32_t i = 0; i < kCases; ++i) {
      std::vector<nd::EntityId> witnesses{entity(2000 + i * 4), entity(2001 + i * 4)};
      std::vector<nd::DefId> evidence{static_cast<nd::DefId>(1 + (i % 100))};
      const nd::CaseId id = system.report_murder(entity(1000 + i * 4), entity(1001 + i * 4),
                                                 std::move(witnesses), std::move(evidence), 10 + i);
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
      REQUIRE(result->verdict == nd::Verdict::Exile);
      round_checksum += static_cast<std::uint64_t>(result->verdict) + 1;
    }
    checksum = round_checksum;
  }

  std::printf("sim_justice murder perf: %u cases = %.4f ms (Debug, best of 3)\n", kCases, best_ms);
  REQUIRE(checksum > 0);
  REQUIRE(best_ms < kBudgetMs);
}
