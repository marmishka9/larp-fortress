// tests/sim/needs/test_needs.cpp — тесты M5-NEEDS-01 (зона tests/sim/needs/**).
//
// Покрытие:
//   * 1000 жителей за один игровой день падают ровно по docs/SPEC.md §6.1;
//   * clamp логической шкалы 0..100 и контрактного байта 0..255;
//   * нормы существа переопределяют дефолтные, отсутствующие остаются дефолтом;
//   * пороги голода/жажды/сна;
//   * перевод реальных секунд в игровые часы (60 с == 24 ч на ×1).

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>

#include "needs.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

bool close_to(float actual, float expected, float eps) {
  return std::fabs(actual - expected) <= eps;
}

nd::NeedKind kind_at(std::size_t index) {
  return static_cast<nd::NeedKind>(index);
}

} // namespace

TEST_CASE("sim_needs: 1000 residents lose one day of needs per SPEC", "[sim_needs]") {
  constexpr std::size_t kResidents = 1000;

  std::array<nd::Needs, kResidents> residents{};
  const nd::NeedRates rates = nd::NeedRates::defaults();

  for (nd::Needs& needs : residents) {
    nd::tick_needs(needs, rates, nd::kGameHoursPerDay);
  }

  for (const nd::Needs& needs : residents) {
    // docs/SPEC.md §6.1: за игровой день (24 ч) голод -25, жажда -40, сон -30,
    // гигиена -20, общение -30, отдых -25. Погрешность — округление байта.
    REQUIRE(close_to(nd::need_value(needs, nd::NeedKind::Hunger), 75.0f, 1.0f));
    REQUIRE(close_to(nd::need_value(needs, nd::NeedKind::Thirst), 60.0f, 1.0f));
    REQUIRE(close_to(nd::need_value(needs, nd::NeedKind::Sleep), 70.0f, 1.0f));
    REQUIRE(close_to(nd::need_value(needs, nd::NeedKind::Hygiene), 80.0f, 1.0f));
    REQUIRE(close_to(nd::need_value(needs, nd::NeedKind::Social), 70.0f, 1.0f));
    REQUIRE(close_to(nd::need_value(needs, nd::NeedKind::Fun), 75.0f, 1.0f));
    // Комфорт и безопасность меняются средой/событиями, не временем.
    REQUIRE(nd::need_value(needs, nd::NeedKind::Comfort) > 99.0f);
    REQUIRE(nd::need_value(needs, nd::NeedKind::Safety) > 99.0f);
  }
}

TEST_CASE("sim_needs: values clamp to 0..100 and never underflow", "[sim_needs]") {
  const nd::NeedRates rates = nd::NeedRates::defaults();

  nd::Needs low{};
  for (std::size_t i = 0; i < nd::kNeedCount; ++i) {
    nd::set_need_value(low, kind_at(i), 1.0f);
  }
  const nd::NeedArray before = nd::need_values(low);
  for (const float value : before) {
    REQUIRE(value >= 0.0f);
    REQUIRE(value <= 100.0f);
  }

  nd::tick_needs(low, rates, nd::kGameHoursPerDay);
  for (std::size_t i = 0; i < nd::kNeedCount; ++i) {
    const nd::NeedKind kind = kind_at(i);
    if (kind == nd::NeedKind::Comfort || kind == nd::NeedKind::Safety) {
      // Эти потребности меняются средой/событиями, а не игровым временем.
      REQUIRE(nd::need_value(low, kind) > 0.0f);
    } else {
      // Падение больше стартового значения: зажим в 0, без underflow байта.
      REQUIRE(nd::need_value(low, kind) == 0.0f);
    }
  }

  nd::Needs high{};
  nd::set_need_value(high, nd::NeedKind::Hunger, 1000.0f);
  REQUIRE(nd::need_value(high, nd::NeedKind::Hunger) == 100.0f);
  nd::set_need_value(high, nd::NeedKind::Hunger, -1000.0f);
  REQUIRE(nd::need_value(high, nd::NeedKind::Hunger) == 0.0f);

  const float nan = std::numeric_limits<float>::quiet_NaN();
  nd::set_need_value(high, nd::NeedKind::Thirst, nan);
  REQUIRE(nd::need_value(high, nd::NeedKind::Thirst) == 0.0f);

  // Все 255 значений байта читаются как 0..100.
  for (int byte = 0; byte <= 255; ++byte) {
    nd::Needs one{};
    one.hunger = static_cast<std::uint8_t>(byte);
    const float value = nd::need_value(one, nd::NeedKind::Hunger);
    REQUIRE(value >= 0.0f);
    REQUIRE(value <= 100.0f);
  }
}

TEST_CASE("sim_needs: 1000 varied residents stay in range after a day", "[sim_needs]") {
  constexpr std::size_t kResidents = 1000;
  const nd::NeedRates rates = nd::NeedRates::defaults();

  std::array<nd::Needs, kResidents> residents{};
  for (std::size_t r = 0; r < residents.size(); ++r) {
    nd::NeedArray values{};
    for (std::size_t i = 0; i < nd::kNeedCount; ++i) {
      values[i] = static_cast<float>((r * 7u + i * 13u) % 101u);
    }
    nd::set_need_values(residents[r], values);
    nd::tick_needs(residents[r], rates, nd::kGameHoursPerDay);
  }

  for (const nd::Needs& needs : residents) {
    for (std::size_t i = 0; i < nd::kNeedCount; ++i) {
      const float value = nd::need_value(needs, kind_at(i));
      REQUIRE(value >= 0.0f);
      REQUIRE(value <= 100.0f);
    }
  }
}

TEST_CASE("sim_needs: creature rates override defaults", "[sim_needs]") {
  nd::CreatureDef creature;
  // NeedRate::per_game_hour: 2.0/hour == 48 за игровой день, 0.5/hour == 12.
  creature.need_rates.push_back(nd::NeedRate{nd::NeedKind::Thirst, 2.0f});
  creature.need_rates.push_back(nd::NeedRate{nd::NeedKind::Hunger, 0.5f});
  creature.need_rates.push_back(nd::NeedRate{nd::NeedKind::Count, 999.0f});

  const nd::NeedRates rates = nd::NeedRates::from_creature(creature);
  REQUIRE(close_to(rates.rate(nd::NeedKind::Thirst), 2.0f, 0.001f));
  REQUIRE(close_to(rates.rate(nd::NeedKind::Hunger), 0.5f, 0.001f));
  // Не указанные в CreatureDef потребности берут дефолт из SPEC.
  REQUIRE(close_to(rates.rate(nd::NeedKind::Sleep), 30.0f / 24.0f, 0.001f));
  REQUIRE(close_to(rates.rate(nd::NeedKind::Hygiene), 20.0f / 24.0f, 0.001f));

  nd::Needs needs{};
  nd::tick_needs(needs, rates, 24.0f);
  REQUIRE(close_to(nd::need_value(needs, nd::NeedKind::Thirst), 52.0f, 1.0f));
  REQUIRE(close_to(nd::need_value(needs, nd::NeedKind::Hunger), 88.0f, 1.0f));
}

TEST_CASE("sim_needs: hunger/thirst/sleep thresholds", "[sim_needs]") {
  nd::Needs needs{}; // полный
  nd::NeedFlags flags = nd::need_flags(needs);
  REQUIRE_FALSE(flags.any());

  nd::set_need_value(needs, nd::NeedKind::Hunger, 29.0f);
  nd::set_need_value(needs, nd::NeedKind::Thirst, 10.0f);
  nd::set_need_value(needs, nd::NeedKind::Sleep, 29.9f);
  flags = nd::need_flags(needs);
  REQUIRE(flags.hungry);
  REQUIRE(flags.thirsty);
  REQUIRE(flags.tired);
  REQUIRE(flags.any());

  // Ровно на пороге — ещё не сработало.
  nd::set_need_value(needs, nd::NeedKind::Hunger, 30.0f);
  REQUIRE_FALSE(nd::need_flags(needs).hungry);

  // Свои пороги.
  nd::NeedThresholds tight{50.0f, 50.0f, 50.0f};
  nd::set_need_value(needs, nd::NeedKind::Hunger, 49.0f);
  REQUIRE(nd::need_flags(needs, tight).hungry);
  nd::set_need_value(needs, nd::NeedKind::Hunger, 51.0f);
  REQUIRE_FALSE(nd::need_flags(needs, tight).hungry);
}

TEST_CASE("sim_needs: real seconds to game hours", "[sim_needs]") {
  REQUIRE(close_to(nd::game_hours_from_real_seconds(60.0f), 24.0f, 0.0001f));
  REQUIRE(close_to(nd::game_hours_from_real_seconds(1.0f), 0.4f, 0.0001f));
  REQUIRE(nd::game_hours_from_real_seconds(0.0f) == 0.0f);
  REQUIRE(nd::game_hours_from_real_seconds(-5.0f) == 0.0f);
  REQUIRE(nd::game_hours_from_real_seconds(std::numeric_limits<float>::quiet_NaN()) == 0.0f);

  // Нулевой шаг времени не меняет потребности.
  nd::Needs needs{};
  nd::tick_needs(needs, nd::NeedRates::defaults(), 0.0f);
  REQUIRE(nd::need_value(needs, nd::NeedKind::Hunger) == 100.0f);
}
