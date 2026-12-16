// tests/sim/justice/test_justice.cpp — тесты задачи M5-JUSTICE-01
// (зона tests/sim/justice/**).
//
// Покрытие (acceptance tasks/M5/justice.yaml):
//   * дело фиксирует обвиняемого, жертву, свидетелей, улики и тик; невалидные
//     записи отвергаются целиком (нет участников, дубликаты, лимиты);
//   * следствие детерминировано: свидетели и улики поднимают подозрение,
//     порог вины отделяет Guilty от Insufficient;
//   * приговор даёт последствия: штраф, срок, урон от порки, изгнание, Acquit;
//   * несправедливый приговор (осуждение невиновного, избыточная или
//     недостаточная строгость) снижает мнение колонии и повышает обиду
//     обвиняемого;
//   * повторный разбор (апелляция) и одинаковые сценарии дают одинаковый
//     результат — скрытого состояния нет.
//
// Бюджет 1000 дел < 2 мс Debug — в tests/sim/justice/test_perf.cpp.

#include <cstddef>
#include <cstdint>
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

// Дело без свидетелей и улик: `base` — обвиняемый, `base + 1` — жертва.
nd::CrimeRecord make_crime(nd::CrimeType type, std::uint32_t base) {
  nd::CrimeRecord crime;
  crime.type = type;
  crime.accused = entity(base);
  crime.victim = entity(base + 1);
  return crime;
}

void add_witnesses(nd::CrimeRecord& crime, std::size_t count, std::uint32_t first) {
  crime.witnesses.clear();
  for (std::size_t i = 0; i < count; ++i) {
    crime.witnesses.push_back(entity(first + static_cast<std::uint32_t>(i)));
  }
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

TEST_CASE("sim_justice: crime record keeps participants and validates", "[sim_justice]") {
  nd::CrimeRecord crime = make_crime(nd::CrimeType::Theft, 10);
  add_witnesses(crime, 2, 20);
  crime.evidence.push_back(7);
  crime.tick = 1234;

  REQUIRE(nd::is_valid_crime(crime));
  REQUIRE(nd::crime_type_name(crime.type)[0] != '\0');

  nd::JusticeSystem system;
  const std::uint32_t id = system.record_crime(crime);
  REQUIRE(id != nd::JusticeSystem::kNoCase);
  REQUIRE(system.case_count() == 1);

  const nd::CrimeRecord* stored = system.crime(id);
  REQUIRE(stored != nullptr);
  REQUIRE(stored->type == nd::CrimeType::Theft);
  REQUIRE(stored->accused == entity(10));
  REQUIRE(stored->victim == entity(11));
  REQUIRE(stored->witnesses.size() == 2);
  REQUIRE(stored->witnesses[0] == entity(20));
  REQUIRE(stored->witnesses[1] == entity(21));
  REQUIRE(stored->evidence.size() == 1);
  REQUIRE(stored->evidence[0] == 7);
  REQUIRE(stored->tick == 1234);
  REQUIRE(system.crime(99) == nullptr);

  // Нет обвиняемого.
  nd::CrimeRecord bad = make_crime(nd::CrimeType::Theft, 10);
  bad.accused = nd::kNoEntity;
  REQUIRE_FALSE(nd::is_valid_crime(bad));

  // Обвиняемый и жертва — одно лицо.
  bad = make_crime(nd::CrimeType::Theft, 10);
  bad.victim = bad.accused;
  REQUIRE_FALSE(nd::is_valid_crime(bad));

  // Свидетель не может быть обвиняемым; дубликаты свидетелей запрещены.
  bad = make_crime(nd::CrimeType::Theft, 10);
  bad.witnesses.push_back(bad.accused);
  REQUIRE_FALSE(nd::is_valid_crime(bad));
  bad = make_crime(nd::CrimeType::Theft, 10);
  add_witnesses(bad, 2, 20);
  bad.witnesses[1] = bad.witnesses[0];
  REQUIRE_FALSE(nd::is_valid_crime(bad));

  // Слишком много свидетелей.
  bad = make_crime(nd::CrimeType::Theft, 10);
  add_witnesses(bad, nd::kMaxWitnesses + 1, 20);
  REQUIRE_FALSE(nd::is_valid_crime(bad));

  // Слишком много улик (> kMaxEvidence) — невалидно для любого типа.
  bad = make_crime(nd::CrimeType::Assault, 10);
  for (std::size_t i = 0; i <= nd::kMaxEvidence; ++i) {
    bad.evidence.push_back(static_cast<nd::DefId>(i + 1));
  }
  REQUIRE_FALSE(nd::is_valid_crime(bad));

  // Нулевая улика (kInvalidDef) недопустима для любого типа.
  bad = make_crime(nd::CrimeType::Theft, 10);
  bad.evidence.push_back(nd::kInvalidDef);
  REQUIRE_FALSE(nd::is_valid_crime(bad));

  // Для Theft повтор улики допустим (M44-JUSTICE-07): каждое вхождение
  // считается отдельной уликой. Для остальных типов повтор по-прежнему
  // невалиден.
  bad = make_crime(nd::CrimeType::Theft, 10);
  bad.evidence.push_back(5);
  bad.evidence.push_back(5);
  REQUIRE(nd::is_valid_crime(bad));
  nd::CrimeRecord duplicate_assault = make_crime(nd::CrimeType::Assault, 10);
  duplicate_assault.evidence.push_back(5);
  duplicate_assault.evidence.push_back(5);
  REQUIRE_FALSE(nd::is_valid_crime(duplicate_assault));

  // Неизвестный тип преступления.
  bad = make_crime(nd::CrimeType::Count, 10);
  REQUIRE_FALSE(nd::is_valid_crime(bad));

  // Ни одно невалидное дело не сохраняется.
  REQUIRE(system.record_crime(bad) == nd::JusticeSystem::kNoCase);
  REQUIRE(system.case_count() == 1);
}

TEST_CASE("sim_justice: witnesses and evidence raise suspicion", "[sim_justice]") {
  // Assault: базовое подозрение 20 — драки без доказательств мало.
  nd::CrimeRecord crime = make_crime(nd::CrimeType::Assault, 100);
  nd::Investigation investigation = nd::investigate_crime(crime);
  REQUIRE(investigation.suspicion == 20);
  REQUIRE(investigation.witness_count == 0);
  REQUIRE(investigation.evidence_count == 0);
  REQUIRE(investigation.outcome == nd::InvestigationOutcome::Insufficient);
  REQUIRE(nd::investigation_outcome_name(investigation.outcome)[0] != '\0');

  // Один свидетель (32) и два (44) — всё ещё ниже порога 50.
  add_witnesses(crime, 1, 200);
  investigation = nd::investigate_crime(crime);
  REQUIRE(investigation.witness_count == 1);
  REQUIRE(investigation.suspicion == 20 + nd::kWitnessWeight);
  REQUIRE(investigation.outcome == nd::InvestigationOutcome::Insufficient);

  add_witnesses(crime, 2, 200);
  investigation = nd::investigate_crime(crime);
  REQUIRE(investigation.suspicion == 20 + 2 * nd::kWitnessWeight);
  REQUIRE(investigation.suspicion < nd::kGuiltThreshold);

  // Улика добавляет вес и переводит дело в Guilty.
  crime.evidence.push_back(42);
  investigation = nd::investigate_crime(crime);
  REQUIRE(investigation.evidence_count == 1);
  REQUIRE(investigation.suspicion == 20 + 2 * nd::kWitnessWeight + nd::kEvidenceWeight);
  REQUIRE(investigation.suspicion >= nd::kGuiltThreshold);
  REQUIRE(investigation.outcome == nd::InvestigationOutcome::Guilty);

  // Подозрение зажато в 100 даже на переполненном списке валидных улик.
  nd::CrimeRecord heavy = make_crime(nd::CrimeType::Assault, 300);
  add_witnesses(heavy, nd::kMaxWitnesses, 400);
  for (std::uint16_t i = 1; i <= nd::kMaxEvidence; ++i) {
    heavy.evidence.push_back(i);
  }
  REQUIRE(nd::is_valid_crime(heavy));
  investigation = nd::investigate_crime(heavy);
  REQUIRE(investigation.suspicion == nd::kMaxSuspicion);
  REQUIRE(investigation.outcome == nd::InvestigationOutcome::Guilty);

  // Следствие не падает на «сырой» записи: дубликаты, kNoEntity и обвиняемый
  // в свидетелях не считаются, невалидные аргументы дают Insufficient.
  nd::CrimeRecord raw = make_crime(nd::CrimeType::Theft, 500);
  raw.witnesses.push_back(entity(600));
  raw.witnesses.push_back(entity(600));
  raw.witnesses.push_back(nd::kNoEntity);
  raw.witnesses.push_back(raw.accused);
  investigation = nd::investigate_crime(raw);
  REQUIRE(investigation.witness_count == 1);

  nd::CrimeRecord empty;
  investigation = nd::investigate_crime(empty);
  REQUIRE(investigation.suspicion == 0);
  REQUIRE(investigation.outcome == nd::InvestigationOutcome::Insufficient);
}

TEST_CASE("sim_justice: verdicts produce consequences", "[sim_justice]") {
  // Assault с одним свидетелем и одной уликой: 20 + 12 + 20 = 52, Guilty,
  // рекомендован Beating (подозрение ниже kExileSuspicion).
  nd::CrimeRecord assault = make_crime(nd::CrimeType::Assault, 10);
  add_witnesses(assault, 1, 20);
  assault.evidence.push_back(3);

  nd::CaseResult result = nd::evaluate_case(assault, nd::Verdict::Beating);
  REQUIRE(result.judged);
  REQUIRE(result.just);
  REQUIRE(result.verdict == nd::Verdict::Beating);
  REQUIRE(result.investigation.suspicion == 52);
  REQUIRE(result.effects.opinion_delta == nd::kOpinionBeating);
  REQUIRE(result.effects.health_damage > 0.17f);
  REQUIRE(result.effects.health_damage < 0.19f);
  REQUIRE(result.effects.prison_days == 0);
  REQUIRE(result.effects.fine_value == 0);
  REQUIRE(result.effects.colony_opinion_delta == nd::kJustColonyOpinion);

  // Theft, 1 свидетель + 2 улики: 15 + 35 + 40 = 90, рекомендован Fine.
  // Тяжесть Theft = 2 -> штраф 240.
  nd::CrimeRecord theft = make_crime(nd::CrimeType::Theft, 100);
  add_witnesses(theft, 1, 110);
  theft.evidence.push_back(5);
  theft.evidence.push_back(6);
  result = nd::evaluate_case(theft, nd::Verdict::Fine);
  REQUIRE(result.judged);
  REQUIRE(result.just);
  REQUIRE(result.investigation.outcome == nd::InvestigationOutcome::Guilty);
  REQUIRE(result.effects.fine_value == 2 * nd::kFinePerSeverity);
  REQUIRE(result.effects.opinion_delta == nd::kOpinionFine);
  REQUIRE(result.effects.prison_days == 0);
  REQUIRE(result.effects.health_damage == 0.0f);

  // Disobedience, 4 свидетеля: 5 + 48 = 53, рекомендован Prison. Тяжесть 1 ->
  // срок 4 дня.
  nd::CrimeRecord disobedience = make_crime(nd::CrimeType::Disobedience, 200);
  add_witnesses(disobedience, 4, 210);
  result = nd::evaluate_case(disobedience, nd::Verdict::Prison);
  REQUIRE(result.judged);
  REQUIRE(result.just);
  REQUIRE(result.effects.prison_days == nd::kPrisonDaysPerSeverity);
  REQUIRE(result.effects.opinion_delta == nd::kOpinionPrison);
  REQUIRE(result.effects.fine_value == 0);

  // Тяжёлый Assault на потолке подозрения: рекомендован Exile.
  nd::CrimeRecord grave = make_crime(nd::CrimeType::Assault, 300);
  add_witnesses(grave, nd::kMaxWitnesses, 310);
  grave.evidence.push_back(9);
  const nd::Investigation grave_investigation = nd::investigate_crime(grave);
  REQUIRE(grave_investigation.suspicion == nd::kMaxSuspicion);
  REQUIRE(nd::recommended_verdict(grave.type, grave_investigation) == nd::Verdict::Exile);

  result = nd::evaluate_case(grave, nd::Verdict::Exile);
  REQUIRE(result.judged);
  REQUIRE(result.just);
  REQUIRE(result.effects.opinion_delta == nd::kOpinionExile);
  REQUIRE(result.effects.prison_days == 0);
  REQUIRE(result.effects.health_damage == 0.0f);

  // Acquit на недоказанном деле ничего не наказывает и устраивает колонию.
  nd::CrimeRecord thin = make_crime(nd::CrimeType::Theft, 400);
  result = nd::evaluate_case(thin, nd::Verdict::Acquit);
  REQUIRE(result.judged);
  REQUIRE(result.just);
  REQUIRE(result.effects.opinion_delta == nd::kOpinionAcquit);
  REQUIRE(result.effects.fine_value == 0);
  REQUIRE(result.effects.prison_days == 0);
  REQUIRE(result.effects.health_damage == 0.0f);
  REQUIRE(result.effects.colony_opinion_delta == nd::kJustColonyOpinion);

  // Невалидный приговор и невалидное дело не считаются вынесенными.
  result = nd::evaluate_case(theft, nd::Verdict::Count);
  REQUIRE_FALSE(result.judged);
  REQUIRE(result.effects.opinion_delta == 0);
  REQUIRE(result.effects.colony_opinion_delta == 0);
  result = nd::evaluate_case(nd::CrimeRecord{}, nd::Verdict::Prison);
  REQUIRE_FALSE(result.judged);
}

TEST_CASE("sim_justice: unjust verdicts lower colony opinion", "[sim_justice]") {
  // Осуждение невиновного: следствие нашло только 20 подозрения, а суд дал
  // тюрьму. Худший сдвиг мнения колонии и обида обвиняемого.
  nd::CrimeRecord innocent = make_crime(nd::CrimeType::Assault, 500);
  const nd::CaseResult unjust_conviction = nd::evaluate_case(innocent, nd::Verdict::Prison);
  REQUIRE(unjust_conviction.judged);
  REQUIRE_FALSE(unjust_conviction.just);
  REQUIRE(unjust_conviction.investigation.outcome == nd::InvestigationOutcome::Insufficient);
  REQUIRE(unjust_conviction.effects.colony_opinion_delta == nd::kUnjustColonyOpinionInnocent);
  REQUIRE(unjust_conviction.effects.colony_opinion_delta < 0);
  REQUIRE(unjust_conviction.effects.opinion_delta == nd::kOpinionPrison + nd::kUnjustGrievance);

  // Тот же случай с Acquit — справедливо, мнение колонии положительное.
  const nd::CaseResult fair_acquittal = nd::evaluate_case(innocent, nd::Verdict::Acquit);
  REQUIRE(fair_acquittal.just);
  REQUIRE(fair_acquittal.effects.colony_opinion_delta == nd::kJustColonyOpinion);
  REQUIRE(unjust_conviction.effects.colony_opinion_delta <
          fair_acquittal.effects.colony_opinion_delta);

  // Доказанная кража: справедливый штраф, затем слишком мягкий и слишком
  // строгий приговоры.
  nd::CrimeRecord theft = make_crime(nd::CrimeType::Theft, 600);
  add_witnesses(theft, 1, 610);
  theft.evidence.push_back(3);
  theft.evidence.push_back(4);
  const nd::Investigation guilty = nd::investigate_crime(theft);
  REQUIRE(guilty.outcome == nd::InvestigationOutcome::Guilty);

  const nd::CaseResult just_fine = nd::evaluate_case(theft, nd::Verdict::Fine);
  REQUIRE(just_fine.just);
  REQUIRE(just_fine.effects.colony_opinion_delta > 0);

  const nd::CaseResult lenient = nd::evaluate_case(theft, nd::Verdict::Acquit);
  REQUIRE_FALSE(lenient.just);
  REQUIRE(lenient.effects.colony_opinion_delta == nd::kUnjustColonyOpinionLenient);
  REQUIRE(lenient.effects.colony_opinion_delta < just_fine.effects.colony_opinion_delta);

  const nd::CaseResult harsh = nd::evaluate_case(theft, nd::Verdict::Exile);
  REQUIRE_FALSE(harsh.just);
  REQUIRE(harsh.effects.colony_opinion_delta == nd::kUnjustColonyOpinionHarsh);
  REQUIRE(harsh.effects.colony_opinion_delta < lenient.effects.colony_opinion_delta);

  // Несправедливость — это свойство приговора, а не истории: повторный разбор
  // с другим приговором полностью пересчитывает последствия (апелляция).
  nd::JusticeSystem system;
  const std::uint32_t id = system.record_crime(theft);
  REQUIRE(id != nd::JusticeSystem::kNoCase);
  REQUIRE(system.result(id) == nullptr);

  const nd::CaseResult first = system.apply_verdict(id, nd::Verdict::Exile);
  check_same_result(first, harsh);
  REQUIRE(system.result(id) != nullptr);
  REQUIRE(system.result(id)->just == harsh.just);

  const nd::CaseResult appeal = system.apply_verdict(id, nd::Verdict::Fine);
  check_same_result(appeal, just_fine);
  REQUIRE(system.result(id)->just);

  // Неизвестный номер дела: приговор не выносится, результата нет.
  REQUIRE_FALSE(system.apply_verdict(99, nd::Verdict::Fine).judged);
  REQUIRE(system.result(99) == nullptr);
  REQUIRE(system.investigate(99).outcome == nd::InvestigationOutcome::Insufficient);

  system.clear();
  REQUIRE(system.case_count() == 0);
  REQUIRE(system.crime(id) == nullptr);
}

TEST_CASE("sim_justice: identical cases produce identical verdicts", "[sim_justice]") {
  auto run = [](nd::JusticeSystem& system) {
    for (std::uint32_t i = 0; i < 40; ++i) {
      const nd::CrimeType type = static_cast<nd::CrimeType>(i % 4);
      nd::CrimeRecord crime = make_crime(type, 1000 + i * 8);
      add_witnesses(crime, static_cast<std::size_t>(i % (nd::kMaxWitnesses + 1)), 2000 + i * 8);
      // Улики только валидные и уникальные, не больше лимита.
      const std::size_t evidence_count = static_cast<std::size_t>(i % 3);
      for (std::size_t e = 0; e < evidence_count; ++e) {
        crime.evidence.push_back(static_cast<nd::DefId>(1 + i * 3 + e));
      }
      crime.tick = 100 + i;
      const std::uint32_t id = system.record_crime(crime);
      REQUIRE(id != nd::JusticeSystem::kNoCase);
      REQUIRE(system.investigate(id).outcome == nd::investigate_crime(crime).outcome);
      const nd::Verdict verdict = nd::recommended_verdict(type, system.investigate(id));
      system.apply_verdict(id, verdict);
    }
  };

  nd::JusticeSystem lhs;
  nd::JusticeSystem rhs;
  run(lhs);
  run(rhs);

  REQUIRE(lhs.case_count() == rhs.case_count());
  REQUIRE(lhs.case_count() == 40);
  for (std::uint32_t i = 0; i < 40; ++i) {
    const nd::CaseResult* left = lhs.result(i);
    const nd::CaseResult* right = rhs.result(i);
    REQUIRE(left != nullptr);
    REQUIRE(right != nullptr);
    check_same_result(*left, *right);
  }

  // Чистая функция от того же самого дела повторяема побайтово.
  const nd::CrimeRecord* crime = lhs.crime(7);
  REQUIRE(crime != nullptr);
  check_same_result(nd::evaluate_case(*crime, nd::Verdict::Prison),
                    nd::evaluate_case(*crime, nd::Verdict::Prison));
}
