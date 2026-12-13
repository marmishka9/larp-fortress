// tests/sim/family/test_perf.cpp — бюджет M5-FAMILY-01
// (зона tests/sim/family/**).
//
// Сценарий: 1000 браков + 1000 детей, 20 игровых дней tick_day() в Debug.
// Бюджет задачи — «1000 пар/детей < 1 мс» на вызов дня. Холодный путь
// (form_pairs, роды, смерть) здесь не меряется: он событийный, а не дневной.
//
// tick_day() без events не аллоцирует: векторы marriages_/children_ уже имеют
// ёмкость, а SkillSystem::gain_xp работает в фиксированном массиве.

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>

#include "family.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

nd::EntityId ent(std::uint32_t raw) {
  return static_cast<nd::EntityId>(raw);
}

} // namespace

TEST_CASE("sim_family: 1000 couples and children tick under 1 ms per day", "[sim_family][perf]") {
  constexpr std::uint32_t kCouples = 1000;
  constexpr std::uint32_t kDays = 20;
  constexpr double kBudgetMsPerDay = 1.0;

  nd::FamilySystem family;
  for (std::uint32_t i = 0; i < kCouples; ++i) {
    REQUIRE(family.add_marriage(ent(2 * i + 1), ent(2 * i + 2), 0));
  }
  for (std::uint32_t i = 0; i < kCouples; ++i) {
    REQUIRE(family.add_child(ent(10000 + i), ent(2 * i + 1), ent(2 * i + 2), 0) != nullptr);
  }

  nd::Rng rng{2024};
  family.tick_day(rng, {}, 0); // прогрев: кеш и ёмкости

  const auto start = std::chrono::steady_clock::now();
  for (std::uint32_t day = 1; day <= kDays; ++day) {
    family.tick_day(rng, {}, day);
  }
  const double elapsed_ms =
      std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
  const double per_day_ms = elapsed_ms / static_cast<double>(kDays);

  // Состояние должно быть наблюдаемым, иначе цикл можно выкинуть.
  REQUIRE(family.married_count() == kCouples);
  REQUIRE(family.child_count() == kCouples);
  // Прогрев — тоже игровой день, поэтому дети постарели на kDays + 1.
  REQUIRE(family.find_child(ent(10000))->age_days == kDays + 1);

  // 1000 пар и 1000 детей за день — заметно ниже 1 мс даже в Debug.
  std::printf("sim_family perf: %.3f ms/day (%u couples + %u children)\n", per_day_ms,
              static_cast<unsigned>(kCouples), static_cast<unsigned>(kCouples));
  REQUIRE(per_day_ms < kBudgetMsPerDay);

  // 1000 браков (6 полей) + 1000 детей (SkillSystem): единицы мегабайт.
  REQUIRE(family.memory_bytes() < 8u * 1024u * 1024u);
}
