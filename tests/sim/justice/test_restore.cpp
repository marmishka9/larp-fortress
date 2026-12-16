// tests/sim/justice/test_restore.cpp — тесты задачи M34-JUSTICE-05
// (зона tests/sim/justice/**).
//
// Покрытие (acceptance tasks/M34/justice_restore.yaml):
//   * restore_case() восстанавливает дело из сейва: CrimeRecord сохраняется как
//     есть, result = evaluate_case(crime, verdict), judged = true;
//   * Acquit и Exile восстанавливаются с правильными приговорами и эффектами,
//     case_count/crime/result совпадают с исходными;
//   * невалидный приговор и невалидная запись возвращают kNoCase и ничего не
//     сохраняют;
//   * дедупликация: точное совпадение CrimeRecord не создаёт второе дело —
//     тот же приговор возвращает существующий CaseId, другой приговор даёт
//     kNoCase без перезаписи;
//   * 1000 восстановленных дел укладываются в 2 мс Debug.
//
// Остальное поведение правосудия — в test_justice.cpp, test_report.cpp,
// test_murder.cpp и test_perf.cpp.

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

// Дело без свидетелей и улик: `base` — обвиняемый, `base + 1` — жертва.
nd::CrimeRecord make_crime(nd::CrimeType type, std::uint32_t base) {
  nd::CrimeRecord crime;
  crime.type = type;
  crime.accused = entity(base);
  crime.victim = entity(base + 1);
  return crime;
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

TEST_CASE("sim_justice: restore_case rebuilds a judged case", "[sim_justice]") {
  nd::JusticeSystem system;

  // Оправдание по недоказанной краже: crime переносится как есть, результат
  // совпадает с evaluate_case().
  nd::CrimeRecord acquit_crime = make_crime(nd::CrimeType::Theft, 10);
  acquit_crime.tick = 4242;

  const nd::CaseId acquit_id = system.restore_case(acquit_crime, nd::Verdict::Acquit);
  REQUIRE(acquit_id != nd::JusticeSystem::kNoCase);
  REQUIRE(acquit_id == 0);
  REQUIRE(system.case_count() == 1);

  const nd::CrimeRecord* stored = system.crime(acquit_id);
  REQUIRE(stored != nullptr);
  REQUIRE(stored->type == nd::CrimeType::Theft);
  REQUIRE(stored->accused == entity(10));
  REQUIRE(stored->victim == entity(11));
  REQUIRE(stored->witnesses.empty());
  REQUIRE(stored->evidence.empty());
  REQUIRE(stored->damage == 0.0f);
  REQUIRE(stored->tick == 4242);

  const nd::CaseResult* acquit_result = system.result(acquit_id);
  REQUIRE(acquit_result != nullptr);
  REQUIRE(acquit_result->judged);
  REQUIRE(acquit_result->verdict == nd::Verdict::Acquit);
  check_same_result(*acquit_result, nd::evaluate_case(acquit_crime, nd::Verdict::Acquit));

  // Доказанное нападение с тяжёлым уроном: рекомендован Exile, приговор
  // справедлив, эффекты совпадают с исходным разбором.
  nd::CrimeRecord exile_crime = make_crime(nd::CrimeType::Assault, 100);
  exile_crime.witnesses.push_back(entity(120));
  exile_crime.evidence.push_back(7);
  exile_crime.damage = 0.8f;
  exile_crime.tick = 4243;

  const nd::CaseId exile_id = system.restore_case(exile_crime, nd::Verdict::Exile);
  REQUIRE(exile_id == 1);
  REQUIRE(system.case_count() == 2);

  stored = system.crime(exile_id);
  REQUIRE(stored != nullptr);
  REQUIRE(stored->witnesses.size() == 1);
  REQUIRE(stored->witnesses[0] == entity(120));
  REQUIRE(stored->evidence.size() == 1);
  REQUIRE(stored->evidence[0] == 7);
  REQUIRE(stored->damage == 0.8f);
  REQUIRE(stored->tick == 4243);

  const nd::CaseResult* exile_result = system.result(exile_id);
  REQUIRE(exile_result != nullptr);
  REQUIRE(exile_result->judged);
  REQUIRE(exile_result->just);
  REQUIRE(exile_result->verdict == nd::Verdict::Exile);
  REQUIRE(exile_result->effects.opinion_delta == nd::kOpinionExile);
  check_same_result(*exile_result, nd::evaluate_case(exile_crime, nd::Verdict::Exile));
}

TEST_CASE("sim_justice: restore_case rejects invalid input", "[sim_justice]") {
  nd::JusticeSystem system;

  // Невалидная запись: нет обвиняемого.
  nd::CrimeRecord bad = make_crime(nd::CrimeType::Theft, 10);
  bad.accused = nd::kNoEntity;
  REQUIRE(system.restore_case(bad, nd::Verdict::Fine) == nd::JusticeSystem::kNoCase);

  // Неизвестный тип преступления.
  bad = make_crime(nd::CrimeType::Count, 10);
  REQUIRE(system.restore_case(bad, nd::Verdict::Fine) == nd::JusticeSystem::kNoCase);

  // Обвиняемый и жертва — одно лицо.
  bad = make_crime(nd::CrimeType::Theft, 10);
  bad.victim = bad.accused;
  REQUIRE(system.restore_case(bad, nd::Verdict::Fine) == nd::JusticeSystem::kNoCase);

  // Невалидный приговор: Count, сырое значение за пределами enum.
  const nd::CrimeRecord valid = make_crime(nd::CrimeType::Theft, 20);
  REQUIRE(system.restore_case(valid, nd::Verdict::Count) == nd::JusticeSystem::kNoCase);
  REQUIRE(system.restore_case(valid, static_cast<nd::Verdict>(200)) == nd::JusticeSystem::kNoCase);

  // Ни один отклонённый вход не сохранён.
  REQUIRE(system.case_count() == 0);

  // После отказа валидное восстановление работает и получает номер 0.
  const nd::CaseId id = system.restore_case(valid, nd::Verdict::Fine);
  REQUIRE(id == 0);
  REQUIRE(system.case_count() == 1);
}

TEST_CASE("sim_justice: restore_case does not duplicate cases", "[sim_justice]") {
  nd::JusticeSystem system;

  nd::CrimeRecord crime = make_crime(nd::CrimeType::Theft, 10);
  crime.witnesses.push_back(entity(20));
  crime.evidence.push_back(4);
  crime.tick = 555;

  const nd::CaseId id = system.restore_case(crime, nd::Verdict::Fine);
  REQUIRE(id == 0);
  REQUIRE(system.case_count() == 1);

  // Точный повтор того же дела и приговора идемпотентен: новый номер не
  // создаётся, результат не меняется.
  REQUIRE(system.restore_case(crime, nd::Verdict::Fine) == id);
  REQUIRE(system.case_count() == 1);
  REQUIRE(system.result(id) != nullptr);
  REQUIRE(system.result(id)->verdict == nd::Verdict::Fine);

  // Тот же CrimeRecord с другим приговором — конфликт сейва: kNoCase, ничего
  // не добавлено и ничего не перезаписано.
  REQUIRE(system.restore_case(crime, nd::Verdict::Exile) == nd::JusticeSystem::kNoCase);
  REQUIRE(system.case_count() == 1);
  REQUIRE(system.result(id)->verdict == nd::Verdict::Fine);

  // Отличие хотя бы в одном поле CrimeRecord — другое дело.
  nd::CrimeRecord other = crime;
  other.tick = 556;
  const nd::CaseId other_id = system.restore_case(other, nd::Verdict::Fine);
  REQUIRE(other_id == 1);
  REQUIRE(other_id != id);
  REQUIRE(system.case_count() == 2);

  // Дело, уже зарегистрированное record_crime() без приговора, не дублируется:
  // restore выносит ему сохранённый приговор и возвращает его номер.
  nd::CrimeRecord recorded = make_crime(nd::CrimeType::Assault, 100);
  recorded.witnesses.push_back(entity(120));
  recorded.evidence.push_back(3);
  const nd::CaseId recorded_id = system.record_crime(recorded);
  REQUIRE(recorded_id == 2);
  REQUIRE(system.result(recorded_id) == nullptr);

  REQUIRE(system.restore_case(recorded, nd::Verdict::Beating) == recorded_id);
  REQUIRE(system.case_count() == 3);
  REQUIRE(system.result(recorded_id) != nullptr);
  REQUIRE(system.result(recorded_id)->judged);
  REQUIRE(system.result(recorded_id)->verdict == nd::Verdict::Beating);
}

TEST_CASE("sim_justice: 1000 restored cases under 2 ms in Debug", "[sim_justice][perf]") {
  constexpr std::uint32_t kCases = 1000;
  constexpr std::size_t kRounds = 3;
  // Загрузка/восстановление — не горячий путь: под ASan 1000 дел стоят
  // ~2.2 мс, поэтому бюджет санитайзера ослаблен; в Debug держим 2 мс.
#if defined(ASAN_ENABLED) || defined(UBSAN_ENABLED) || defined(TSAN_ENABLED)
  constexpr double kBudgetMs = 8.0;
#else
  constexpr double kBudgetMs = 2.0;
#endif

  // Записи и приговоры готовятся до замера: бюджет относится к восстановлению,
  // а не к созданию тестовых данных.
  std::vector<nd::CrimeRecord> crimes;
  std::vector<nd::Verdict> verdicts;
  crimes.reserve(kCases);
  verdicts.reserve(kCases);
  for (std::uint32_t i = 0; i < kCases; ++i) {
    nd::CrimeRecord crime;
    crime.type = (i % 2 == 0) ? nd::CrimeType::Theft : nd::CrimeType::Assault;
    crime.accused = entity(1000 + i * 4);
    crime.victim = entity(1001 + i * 4);
    crime.witnesses.push_back(entity(2000 + i * 4));
    crime.evidence.push_back(static_cast<nd::DefId>(1 + (i % 100)));
    crime.damage = (i % 2 == 0) ? 0.0f : 0.7f;
    crime.tick = 10 + i;
    crimes.push_back(std::move(crime));
    verdicts.push_back(i % 3 == 0 ? nd::Verdict::Exile
                                  : (i % 3 == 1 ? nd::Verdict::Fine : nd::Verdict::Acquit));
  }

  const std::uint64_t expected_id_sum =
      static_cast<std::uint64_t>(kCases) * static_cast<std::uint64_t>(kCases - 1) / 2;

  double best_ms = 0.0;
  for (std::size_t round = 0; round < kRounds; ++round) {
    nd::JusticeSystem system;
    std::uint64_t id_sum = 0;
    const auto start = std::chrono::steady_clock::now();
    for (std::uint32_t i = 0; i < kCases; ++i) {
      id_sum += system.restore_case(crimes[i], verdicts[i]);
    }
    const auto end = std::chrono::steady_clock::now();
    const double elapsed_ms = std::chrono::duration<double, std::milli>(end - start).count();
    if (round == 0 || elapsed_ms < best_ms) {
      best_ms = elapsed_ms;
    }

    REQUIRE(id_sum == expected_id_sum);
    REQUIRE(system.case_count() == kCases);
    // Вне замера: восстановленные crime/result совпадают с исходным разбором.
    for (std::uint32_t i = 0; i < kCases; ++i) {
      const nd::CrimeRecord* stored = system.crime(i);
      REQUIRE(stored != nullptr);
      REQUIRE(stored->accused == crimes[i].accused);
      REQUIRE(stored->victim == crimes[i].victim);
      REQUIRE(stored->tick == crimes[i].tick);
      REQUIRE(stored->damage == crimes[i].damage);
      const nd::CaseResult* result = system.result(i);
      REQUIRE(result != nullptr);
      check_same_result(*result, nd::evaluate_case(crimes[i], verdicts[i]));
    }
  }

  std::printf("sim_justice restore perf: %u cases = %.4f ms (Debug, best of 3)\n", kCases, best_ms);
  REQUIRE(best_ms < kBudgetMs);
}
