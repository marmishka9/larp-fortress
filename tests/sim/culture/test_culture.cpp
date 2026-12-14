// tests/sim/culture/test_culture.cpp — тесты задачи M31-CULTURE-01
// (зона tests/sim/culture/**).
//
// Покрытие (acceptance tasks/M31/culture.yaml):
//   * пустая культура не даёт бонусов;
//   * ежедневный бонус растёт с качеством и числом активных мест, но не выше
//     CultureTuning::max_mood_bonus; неактивные и удалённые места не считаются;
//   * качество клампится в 0..1 (включая NaN), upkeep не бывает отрицательным;
//   * праздник зависит от населения и cooldown, проводится не чаще порога,
//     даёт разовый бонус и детерминирован при одинаковом сиде; отклонённый
//     вызов не тратит Rng;
//   * art_value считается от качества и веса редкости вида, без глобального
//     состояния;
//   * 1000 мест x 1000 дней укладываются в 5 мс Debug.

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <vector>

#include "culture.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

bool near(float lhs, float rhs) {
  const float diff = lhs - rhs;
  return diff <= 1e-4f && diff >= -1e-4f;
}

// Настройки с простыми числами, чтобы ожидания в тестах читались без магии.
nd::CultureTuning test_tuning() {
  nd::CultureTuning tuning;
  tuning.mood_bonus_per_quality = 10.0f;
  tuning.social_bonus = 5.0f;
  tuning.max_mood_bonus = 20.0f;
  tuning.festival_cooldown_days = 10;
  tuning.festival_bonus = 10.0f;
  tuning.festival_min_pop = 5;
  return tuning;
}

struct FestivalRun {
  std::vector<std::uint32_t> days;
  std::vector<float> bonuses;
};

// Прогоняет один и тот же диапазон дней с заданным сидом и запоминает, когда
// праздник действительно состоялся и какой бонус был выдан.
FestivalRun run_festivals(nd::CultureSystem& culture, std::uint32_t pop, std::uint32_t first_day,
                          std::uint32_t last_day, std::uint64_t seed) {
  FestivalRun run;
  nd::Rng rng{seed};
  for (std::uint32_t day = first_day; day <= last_day; ++day) {
    if (culture.maybe_festival(day, pop, rng)) {
      run.days.push_back(day);
      run.bonuses.push_back(culture.last_festival_bonus());
    }
  }
  return run;
}

} // namespace

TEST_CASE("sim_culture: empty culture gives zero bonus", "[sim_culture]") {
  nd::CultureSystem culture;
  REQUIRE(culture.empty());
  REQUIRE(culture.venue_count() == 0);
  REQUIRE(culture.active_count() == 0);

  const nd::CultureBonus bonus = culture.daily_bonus(20);
  REQUIRE(bonus.mood_delta == 0.0f);
  REQUIRE(bonus.social_delta == 0.0f);

  const nd::CultureBonus no_population = culture.daily_bonus(0);
  REQUIRE(no_population.mood_delta == 0.0f);
  REQUIRE(no_population.social_delta == 0.0f);
}

TEST_CASE("sim_culture: bonus grows with quality and stops at the cap", "[sim_culture]") {
  nd::CultureSystem culture(test_tuning());

  const nd::VenueId first = culture.add_venue(nd::VenueKind::Shrine, 0.2f);
  REQUIRE(first != nd::kNoVenue);
  const float first_mood = culture.daily_bonus(30).mood_delta;
  REQUIRE(near(first_mood, 2.0f)); // 0.2 * 1.0 (вес храма) * 10

  REQUIRE(culture.add_venue(nd::VenueKind::Shrine, 0.8f) != nd::kNoVenue);
  const float grown_mood = culture.daily_bonus(30).mood_delta;
  REQUIRE(grown_mood > first_mood);
  REQUIRE(near(grown_mood, 10.0f)); // (0.2 + 0.8) * 1.0 * 10

  REQUIRE(culture.add_venue(nd::VenueKind::Shrine, 1.0f) != nd::kNoVenue);
  const float capped_mood = culture.daily_bonus(30).mood_delta;
  REQUIRE(capped_mood > grown_mood);
  REQUIRE(near(capped_mood, 20.0f)); // (0.2 + 0.8 + 1.0) * 10 = 20 — ровно лимит

  // Ещё одно место не пробивает лимит.
  REQUIRE(culture.add_venue(nd::VenueKind::Shrine, 1.0f) != nd::kNoVenue);
  REQUIRE(near(culture.daily_bonus(30).mood_delta, 20.0f));

  // Социалка тоже растёт от числа/качества мест (таверны) и тоже ограничена.
  const float social_before = culture.daily_bonus(30).social_delta;
  REQUIRE(culture.add_venue(nd::VenueKind::Tavern, 0.5f) != nd::kNoVenue);
  const float social_grown = culture.daily_bonus(30).social_delta;
  REQUIRE(social_grown > social_before);

  REQUIRE(culture.add_venue(nd::VenueKind::Tavern, 1.0f) != nd::kNoVenue);
  REQUIRE(culture.add_venue(nd::VenueKind::Tavern, 1.0f) != nd::kNoVenue);
  REQUIRE(culture.add_venue(nd::VenueKind::Tavern, 1.0f) != nd::kNoVenue);
  REQUIRE(near(culture.daily_bonus(30).social_delta, 20.0f));
}

TEST_CASE("sim_culture: inactive and removed venues stop contributing", "[sim_culture]") {
  nd::CultureSystem culture(test_tuning());

  const nd::VenueId shrine = culture.add_venue(nd::VenueKind::Shrine, 1.0f);
  const nd::VenueId tavern = culture.add_venue(nd::VenueKind::Tavern, 1.0f);
  const nd::VenueId art = culture.add_venue(nd::VenueKind::Art, 1.0f);
  REQUIRE(shrine != nd::kNoVenue);
  REQUIRE(tavern != nd::kNoVenue);
  REQUIRE(art != nd::kNoVenue);
  REQUIRE(culture.active_count() == 3);

  // (1.0 + 0.25 + 0.75) * 10 = 20 (лимит); (0.25 + 1.0 + 0.5) * 5 = 8.75.
  const nd::CultureBonus full = culture.daily_bonus(30);
  REQUIRE(near(full.mood_delta, 20.0f));
  REQUIRE(near(full.social_delta, 8.75f));

  REQUIRE(culture.set_active(shrine, false));
  // (0.25 + 0.75) * 10 = 10; (1.0 + 0.5) * 5 = 7.5.
  const nd::CultureBonus no_shrine = culture.daily_bonus(30);
  REQUIRE(near(no_shrine.mood_delta, 10.0f));
  REQUIRE(near(no_shrine.social_delta, 7.5f));

  REQUIRE(culture.set_active(tavern, false));
  // 0.75 * 10 = 7.5; 0.5 * 5 = 2.5.
  const nd::CultureBonus only_art = culture.daily_bonus(30);
  REQUIRE(near(only_art.mood_delta, 7.5f));
  REQUIRE(near(only_art.social_delta, 2.5f));

  REQUIRE(culture.remove_venue(art));
  REQUIRE(culture.venue(art) == nullptr);
  REQUIRE(culture.active_count() == 0);
  REQUIRE(culture.daily_bonus(30).mood_delta == 0.0f);
  REQUIRE(culture.daily_bonus(30).social_delta == 0.0f);

  REQUIRE_FALSE(culture.remove_venue(art));
  REQUIRE_FALSE(culture.set_active(art, true));
  REQUIRE_FALSE(culture.set_quality(art, 1.0f));
}

TEST_CASE("sim_culture: festival needs population and respects cooldown", "[sim_culture]") {
  const nd::CultureTuning tuning = test_tuning();
  nd::CultureSystem culture(tuning);

  // Ниже порога населения праздник не проводится и Rng не трогается.
  nd::Rng rng{2026};
  nd::Rng untouched{2026};
  for (std::uint32_t day = 0; day <= 30; ++day) {
    REQUIRE_FALSE(culture.maybe_festival(day, tuning.festival_min_pop - 1, rng));
  }
  REQUIRE(rng.state == untouched.state);
  REQUIRE(culture.festival_count() == 0);

  // Первый праздник — не раньше cooldown от начала игры.
  REQUIRE_FALSE(culture.maybe_festival(0, 5, rng));
  REQUIRE_FALSE(culture.maybe_festival(9, 5, rng));
  REQUIRE(culture.maybe_festival(10, 5, rng));
  const float first_bonus = culture.last_festival_bonus();
  REQUIRE(first_bonus >= 7.5f);
  REQUIRE(first_bonus <= 12.5f);
  REQUIRE(culture.festival_count() == 1);
  REQUIRE(culture.last_festival_day() == 10);

  // Разовый бонус: повторный вызов в тот же день и внутри cooldown — false.
  REQUIRE_FALSE(culture.maybe_festival(10, 5, rng));
  REQUIRE_FALSE(culture.maybe_festival(19, 5, rng));
  REQUIRE(culture.maybe_festival(20, 5, rng));
  REQUIRE(culture.festival_count() == 2);
  REQUIRE(culture.last_festival_day() == 20);

  // Малое население после cooldown не «съедает» праздник: следующий вызов с
  // достаточным населением в тот же день проходит.
  REQUIRE_FALSE(culture.maybe_festival(29, 0, rng));
  REQUIRE_FALSE(culture.maybe_festival(29, 5, rng)); // ещё cooldown
  REQUIRE(culture.maybe_festival(30, 5, rng));       // 30 - 20 == cooldown
  REQUIRE(culture.festival_count() == 3);
  REQUIRE(culture.last_festival_day() == 30);
}

TEST_CASE("sim_culture: festivals are deterministic for the same seed", "[sim_culture]") {
  const nd::CultureTuning tuning = test_tuning();
  nd::CultureSystem first(tuning);
  nd::CultureSystem second(tuning);

  const FestivalRun run_a = run_festivals(first, 8, 0, 45, 4242);
  const FestivalRun run_b = run_festivals(second, 8, 0, 45, 4242);

  REQUIRE(run_a.days.size() == 4); // 10, 20, 30, 40
  REQUIRE(run_a.days.size() == run_b.days.size());
  for (std::size_t i = 0; i < run_a.days.size(); ++i) {
    REQUIRE(run_a.days[i] == run_b.days[i]);
    REQUIRE(near(run_a.bonuses[i], run_b.bonuses[i]));
  }
  for (std::size_t i = 1; i < run_a.days.size(); ++i) {
    REQUIRE(run_a.days[i] - run_a.days[i - 1] >= tuning.festival_cooldown_days);
  }
}

TEST_CASE("sim_culture: art_value follows quality and venue rarity", "[sim_culture]") {
  nd::CultureSystem culture(test_tuning());

  const nd::VenueId art = culture.add_venue(nd::VenueKind::Art, 0.5f);
  const nd::VenueId shrine = culture.add_venue(nd::VenueKind::Shrine, 1.0f);
  const nd::VenueId tavern = culture.add_venue(nd::VenueKind::Tavern, 0.25f);
  REQUIRE(art != nd::kNoVenue);
  REQUIRE(shrine != nd::kNoVenue);
  REQUIRE(tavern != nd::kNoVenue);

  // quality01 * вес редкости: искусство 1.0, храм 1.5, таверна 0.5.
  REQUIRE(near(culture.art_value(art), 0.5f));
  REQUIRE(near(culture.art_value(shrine), 1.5f));
  REQUIRE(near(culture.art_value(tavern), 0.125f));

  REQUIRE(culture.art_value(nd::kNoVenue) == 0.0f);
  REQUIRE(culture.art_value(9999) == 0.0f);

  REQUIRE(culture.set_active(art, false));
  REQUIRE(culture.art_value(art) == 0.0f);
}

TEST_CASE("sim_culture: quality and upkeep are clamped at the boundaries", "[sim_culture]") {
  nd::CultureSystem culture(test_tuning());

  const nd::VenueId under = culture.add_venue(nd::VenueKind::Shrine, -0.5f, {}, -3.0f);
  const nd::VenueId over = culture.add_venue(nd::VenueKind::Shrine, 2.0f);
  REQUIRE(under != nd::kNoVenue);
  REQUIRE(over != nd::kNoVenue);
  REQUIRE(culture.venue(under) != nullptr);
  REQUIRE(culture.venue(under)->quality01 == 0.0f);
  REQUIRE(culture.venue(under)->upkeep == 0.0f);
  REQUIRE(culture.venue(over)->quality01 == 1.0f);

  REQUIRE(culture.set_quality(over, -2.0f));
  REQUIRE(culture.venue(over)->quality01 == 0.0f);
  REQUIRE(culture.set_quality(over, 4.0f));
  REQUIRE(culture.venue(over)->quality01 == 1.0f);

  const nd::VenueId nan =
      culture.add_venue(nd::VenueKind::Art, std::numeric_limits<float>::quiet_NaN());
  REQUIRE(nan != nd::kNoVenue);
  REQUIRE(culture.venue(nan) != nullptr);
  REQUIRE(culture.venue(nan)->quality01 == 0.0f);

  REQUIRE(culture.add_venue(nd::VenueKind::Count, 1.0f) == nd::kNoVenue);
}

TEST_CASE("sim_culture: 1000 venues over 1000 days stay under 5 ms", "[sim_culture][perf]") {
  constexpr std::uint32_t kVenues = 1000;
  constexpr std::uint32_t kDays = 1000;
  constexpr double kBudgetMs = 5.0;

  nd::CultureSystem culture;
  for (std::uint32_t i = 0; i < kVenues; ++i) {
    const nd::VenueKind kind = static_cast<nd::VenueKind>(i % 3u);
    const float quality = static_cast<float>(i % 101u) / 100.0f;
    REQUIRE(culture.add_venue(kind, quality) != nd::kNoVenue);
  }
  REQUIRE(culture.venue_count() == kVenues);

  culture.daily_bonus(100); // прогрев кеша

  double mood_sum = 0.0;
  double social_sum = 0.0;
  const auto start = std::chrono::steady_clock::now();
  for (std::uint32_t day = 0; day < kDays; ++day) {
    const nd::CultureBonus bonus = culture.daily_bonus(100u + (day % 2u));
    mood_sum += static_cast<double>(bonus.mood_delta);
    social_sum += static_cast<double>(bonus.social_delta);
  }
  const double elapsed_ms =
      std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();

  // Результат наблюдаем: цикл нельзя выкинуть как мёртвый.
  REQUIRE(mood_sum > 0.0);
  REQUIRE(social_sum > 0.0);
  REQUIRE(near(culture.daily_bonus(100).mood_delta, 20.0f));

  std::printf("sim_culture perf: %.4f ms (%u venues x %u days)\n", elapsed_ms,
              static_cast<unsigned>(kVenues), static_cast<unsigned>(kDays));
  REQUIRE(elapsed_ms < kBudgetMs);

  REQUIRE(culture.memory_bytes() < 1u * 1024u * 1024u);
}

TEST_CASE("sim_culture: daily_upkeep sums active venues only", "[sim_culture]") {
  nd::CultureSystem culture(test_tuning());
  REQUIRE(nd::daily_upkeep(culture) == 0.0f);

  const nd::VenueId shrine = culture.add_venue(nd::VenueKind::Shrine, 1.0f, {}, 2.5f);
  const nd::VenueId tavern = culture.add_venue(nd::VenueKind::Tavern, 1.0f, {}, 1.5f);
  const nd::VenueId art = culture.add_venue(nd::VenueKind::Art, 1.0f, {}, 4.0f);
  REQUIRE(shrine != nd::kNoVenue);
  REQUIRE(tavern != nd::kNoVenue);
  REQUIRE(art != nd::kNoVenue);
  REQUIRE(near(nd::daily_upkeep(culture), 8.0f));

  // Неактивное место не требует содержания.
  REQUIRE(culture.set_active(tavern, false));
  REQUIRE(near(nd::daily_upkeep(culture), 6.5f));

  // Удаление активного места вычитает его upkeep.
  REQUIRE(culture.remove_venue(shrine));
  REQUIRE(near(nd::daily_upkeep(culture), 4.0f));

  // Удаление неактивного места ничего не меняет.
  REQUIRE(culture.remove_venue(tavern));
  REQUIRE(near(nd::daily_upkeep(culture), 4.0f));

  // Возврат в строй снова добавляет содержание.
  REQUIRE(culture.set_active(art, false));
  REQUIRE(nd::daily_upkeep(culture) == 0.0f);
  REQUIRE(culture.set_active(art, true));
  REQUIRE(near(nd::daily_upkeep(culture), 4.0f));

  culture.clear();
  REQUIRE(nd::daily_upkeep(culture) == 0.0f);
}

TEST_CASE("sim_culture: attendance_bonus grows with quality and visitors, capped",
          "[sim_culture]") {
  nd::CultureSystem culture(test_tuning());
  const nd::VenueId shrine = culture.add_venue(nd::VenueKind::Shrine, 1.0f);
  REQUIRE(shrine != nd::kNoVenue);

  // Неизвестное/неактивное место — 0.
  REQUIRE(nd::attendance_bonus(culture, nd::kNoVenue, 8) == 0.0f);
  REQUIRE(nd::attendance_bonus(culture, 9999, 8) == 0.0f);

  // Нет посетителей — 0.
  REQUIRE(nd::attendance_bonus(culture, shrine, 0) == 0.0f);

  // Растёт с посещаемостью: capacity по умолчанию 8, max_mood_bonus == 20.
  const float two = nd::attendance_bonus(culture, shrine, 2);
  const float six = nd::attendance_bonus(culture, shrine, 6);
  const float full = nd::attendance_bonus(culture, shrine, 8);
  REQUIRE(near(two, 5.0f));  // 1.0 * 2/8 * 20
  REQUIRE(near(six, 15.0f)); // 1.0 * 6/8 * 20
  REQUIRE(near(full, 20.0f));
  REQUIRE(two < six);
  REQUIRE(six < full);

  // Сверх вместимости не растёт и не превышает max_mood_bonus.
  REQUIRE(near(nd::attendance_bonus(culture, shrine, 100), 20.0f));

  // Растёт с качеством.
  REQUIRE(culture.set_quality(shrine, 0.5f));
  const float half_quality = nd::attendance_bonus(culture, shrine, 8);
  REQUIRE(near(half_quality, 10.0f));
  REQUIRE(half_quality < full);

  // Неактивное место не даёт бонуса.
  REQUIRE(culture.set_active(shrine, false));
  REQUIRE(nd::attendance_bonus(culture, shrine, 8) == 0.0f);
}

TEST_CASE("sim_culture: capacity is configurable without changing add_venue", "[sim_culture]") {
  nd::CultureSystem culture(test_tuning());

  // Перегрузка add_venue с явной вместимостью.
  const nd::VenueId big = culture.add_venue(nd::VenueKind::Art, 1.0f, {}, 0.0f, 20);
  REQUIRE(big != nd::kNoVenue);
  REQUIRE(culture.venue(big) != nullptr);
  REQUIRE(culture.venue(big)->capacity == 20);
  REQUIRE(near(nd::attendance_bonus(culture, big, 10), 10.0f)); // 1.0 * 10/20 * 20
  REQUIRE(near(nd::attendance_bonus(culture, big, 20), 20.0f));

  // Сеттер и значение по умолчанию.
  const nd::VenueId def = culture.add_venue(nd::VenueKind::Tavern, 1.0f);
  REQUIRE(def != nd::kNoVenue);
  REQUIRE(culture.venue(def)->capacity == 8);

  REQUIRE(culture.set_capacity(def, 4));
  REQUIRE(culture.venue(def)->capacity == 4);
  REQUIRE(near(nd::attendance_bonus(culture, def, 4), 20.0f));
  REQUIRE(near(nd::attendance_bonus(culture, def, 2), 10.0f));

  // Нулевая вместимость — бонуса нет, деления на ноль не происходит.
  REQUIRE(culture.set_capacity(def, 0));
  REQUIRE(culture.venue(def)->capacity == 0);
  REQUIRE(nd::attendance_bonus(culture, def, 4) == 0.0f);

  REQUIRE_FALSE(culture.set_capacity(nd::kNoVenue, 8));
  REQUIRE_FALSE(culture.set_capacity(9999, 8));
}

TEST_CASE("sim_culture: upkeep and attendance stay under 5 ms for 1000 venues",
          "[sim_culture][perf]") {
  constexpr std::uint32_t kVenues = 1000;
  constexpr std::uint32_t kDays = 1000;
  constexpr double kBudgetMs = 5.0;

  nd::CultureSystem culture;
  nd::VenueId probe = nd::kNoVenue;
  for (std::uint32_t i = 0; i < kVenues; ++i) {
    const nd::VenueKind kind = static_cast<nd::VenueKind>(i % 3u);
    const float quality = static_cast<float>(i % 101u) / 100.0f;
    const float upkeep = static_cast<float>(i % 7u) * 0.5f;
    const nd::VenueId id = culture.add_venue(kind, quality, {}, upkeep);
    REQUIRE(id != nd::kNoVenue);
    if (i == 1) {
      probe = id;
    }
  }
  REQUIRE(culture.venue_count() == kVenues);

  const float expected_upkeep = nd::daily_upkeep(culture);
  REQUIRE(expected_upkeep > 0.0f);

  float upkeep_sum = 0.0f;
  float attendance_sum = 0.0f;
  const auto start = std::chrono::steady_clock::now();
  for (std::uint32_t day = 0; day < kDays; ++day) {
    upkeep_sum += nd::daily_upkeep(culture);
    attendance_sum += nd::attendance_bonus(culture, probe, 100u);
  }
  const double elapsed_ms =
      std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();

  // Результаты наблюдаемы: цикл нельзя выкинуть как мёртвый. Сравнение с
  // допуском, чтобы накопление во float не делало тест хрупким.
  const double expected_total = static_cast<double>(expected_upkeep) * kDays;
  const double upkeep_total = static_cast<double>(upkeep_sum);
  REQUIRE(upkeep_total > expected_total * 0.999);
  REQUIRE(upkeep_total < expected_total * 1.001);
  REQUIRE(attendance_sum > 0.0f);

  std::printf("sim_culture upkeep/attendance perf: %.4f ms (%u venues x %u days)\n", elapsed_ms,
              static_cast<unsigned>(kVenues), static_cast<unsigned>(kDays));
  REQUIRE(elapsed_ms < kBudgetMs);
}
