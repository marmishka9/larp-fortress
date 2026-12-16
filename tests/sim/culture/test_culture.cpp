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
//   * M44-CULTURE-03: день передаётся явно, сумма attendance_bonus за день не
//     превышает дневной бюджет max_mood_bonus − daily_bonus(pop).mood_delta
//     (включая max_mood_bonus == 5), смена day сбрасывает бюджет, неактивные
//     места бюджет не тратят, daily_bonus + посещаемость <= max_mood_bonus;
//   * M47-CULTURE-FOLLOWUP: мутации set_active/remove_venue/set_tuning между
//     daily_bonus(pop) и attendance_for_day не расширяют дневной бюджет;
//     set_tuning вниз->вверх в один день не выдаёт бюджет дважды; visitors из
//     pop -> attendance_for_day -> mood дают 20 при 3 стартовых местах
//     (бюджет 6.6, D-002/M47);
//   * set_upkeep пересчитывает кеш daily_upkeep; +inf и NaN клампятся;
//   * O(1) daily_bonus проверяется отдельно (без своего бюджета), а один
//     перф-бюджет зоны — «all 1000 venues x 1000 days stay under budget»:
//     best-of-5, 8 мс Debug (30 мс под ASAN_ENABLED — общий CI доходит до
//     ~20.2 мс, запас на шум раннера).

#include <chrono>
#include <cmath>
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

TEST_CASE("sim_culture: daily_bonus stays O(1) and cached", "[sim_culture][perf]") {
  constexpr std::uint32_t kVenues = 1000;
  constexpr std::uint32_t kCalls = 1000;
  // O(1) daily_bonus: 1000 вызовов по кешу активных мест, не проход по
  // 1000 местам. Отдельного жёсткого бюджета здесь нет — единственный
  // перф-бюджет зоны проверяет «all 1000 venues ... stay under budget».
  nd::CultureSystem culture;
  for (std::uint32_t i = 0; i < kVenues; ++i) {
    const nd::VenueKind kind = static_cast<nd::VenueKind>(i % 3u);
    const float quality = static_cast<float>(i % 101u) / 100.0f;
    REQUIRE(culture.add_venue(kind, quality) != nd::kNoVenue);
  }
  REQUIRE(culture.venue_count() == kVenues);

  culture.daily_bonus(100); // прогрев и регистрация дневного mood

  double best_ms = std::numeric_limits<double>::max();
  double mood_sum = 0.0;
  double social_sum = 0.0;
  for (int run = 0; run < 5; ++run) {
    double run_mood = 0.0;
    double run_social = 0.0;
    const auto start = std::chrono::steady_clock::now();
    for (std::uint32_t call = 0; call < kCalls; ++call) {
      const nd::CultureBonus bonus = culture.daily_bonus(100u + (call % 2u));
      run_mood += static_cast<double>(bonus.mood_delta);
      run_social += static_cast<double>(bonus.social_delta);
    }
    const double elapsed_ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    if (elapsed_ms < best_ms) {
      best_ms = elapsed_ms;
    }
    mood_sum = run_mood;
    social_sum = run_social;
  }

  // Результат наблюдаем: цикл нельзя выкинуть как мёртвый.
  REQUIRE(mood_sum > 0.0);
  REQUIRE(social_sum > 0.0);
  REQUIRE(near(culture.daily_bonus(100).mood_delta, 20.0f));

  std::printf("sim_culture daily_bonus O(1): %.4f ms (%u venues x %u calls, best of 5)\n", best_ms,
              static_cast<unsigned>(kVenues), static_cast<unsigned>(kCalls));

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

TEST_CASE("sim_culture: set_upkeep updates the cached daily upkeep", "[sim_culture]") {
  nd::CultureSystem culture(test_tuning());

  const nd::VenueId shrine = culture.add_venue(nd::VenueKind::Shrine, 1.0f, {}, 2.0f);
  const nd::VenueId tavern = culture.add_venue(nd::VenueKind::Tavern, 1.0f, {}, 1.0f);
  REQUIRE(shrine != nd::kNoVenue);
  REQUIRE(tavern != nd::kNoVenue);
  REQUIRE(near(nd::daily_upkeep(culture), 3.0f));

  // Активное место: кеш меняется сразу.
  REQUIRE(culture.set_upkeep(shrine, 5.5f));
  REQUIRE(near(culture.venue(shrine)->upkeep, 5.5f));
  REQUIRE(near(nd::daily_upkeep(culture), 6.5f));

  // Отрицательное и NaN клампятся в 0.
  REQUIRE(culture.set_upkeep(shrine, -10.0f));
  REQUIRE(culture.venue(shrine)->upkeep == 0.0f);
  REQUIRE(near(nd::daily_upkeep(culture), 1.0f));
  REQUIRE(culture.set_upkeep(shrine, std::numeric_limits<float>::quiet_NaN()));
  REQUIRE(culture.venue(shrine)->upkeep == 0.0f);
  REQUIRE(near(nd::daily_upkeep(culture), 1.0f));

  // Неактивное место в кеш не входит, но новое значение запоминается и
  // учитывается при возврате в строй.
  REQUIRE(culture.set_active(tavern, false));
  REQUIRE(nd::daily_upkeep(culture) == 0.0f);
  REQUIRE(culture.set_upkeep(tavern, 4.0f));
  REQUIRE(nd::daily_upkeep(culture) == 0.0f);
  REQUIRE(culture.set_active(tavern, true));
  REQUIRE(near(nd::daily_upkeep(culture), 4.0f));

  // Неизвестный id — false, кеш не трогается.
  REQUIRE_FALSE(culture.set_upkeep(nd::kNoVenue, 1.0f));
  REQUIRE_FALSE(culture.set_upkeep(9999, 1.0f));
  REQUIRE(near(nd::daily_upkeep(culture), 4.0f));

  culture.clear();
  REQUIRE(nd::daily_upkeep(culture) == 0.0f);
}

TEST_CASE("sim_culture: attendance_preview follows quality and visitors", "[sim_culture]") {
  nd::CultureSystem culture(test_tuning());
  const nd::VenueId shrine = culture.add_venue(nd::VenueKind::Shrine, 1.0f);
  REQUIRE(shrine != nd::kNoVenue);

  // Неизвестное/неактивное место — 0.
  REQUIRE(culture.attendance_preview(nd::kNoVenue, 8) == 0.0f);
  REQUIRE(culture.attendance_preview(9999, 8) == 0.0f);

  // Нет посетителей — 0.
  REQUIRE(culture.attendance_preview(shrine, 0) == 0.0f);

  // Растёт с посещаемостью: capacity по умолчанию 8, max_mood_bonus == 20.
  const float two = culture.attendance_preview(shrine, 2);
  const float six = culture.attendance_preview(shrine, 6);
  const float full = culture.attendance_preview(shrine, 8);
  REQUIRE(near(two, 5.0f));  // 1.0 * 2/8 * 20
  REQUIRE(near(six, 15.0f)); // 1.0 * 6/8 * 20
  REQUIRE(near(full, 20.0f));
  REQUIRE(two < six);
  REQUIRE(six < full);

  // Сверх вместимости не растёт и не превышает max_mood_bonus.
  REQUIRE(near(culture.attendance_preview(shrine, 100), 20.0f));

  // Растёт с качеством.
  REQUIRE(culture.set_quality(shrine, 0.5f));
  const float half_quality = culture.attendance_preview(shrine, 8);
  REQUIRE(near(half_quality, 10.0f));
  REQUIRE(half_quality < full);

  // Preview не списывает дневной бюджет.
  REQUIRE(culture.attendance_used() == 0.0f);

  // Неактивное место не даёт бонуса.
  REQUIRE(culture.set_active(shrine, false));
  REQUIRE(culture.attendance_preview(shrine, 8) == 0.0f);
}

TEST_CASE("sim_culture: attendance budget caps the day at max_mood_bonus", "[sim_culture]") {
  nd::CultureSystem culture(test_tuning()); // max_mood_bonus == 20
  const nd::VenueId shrine = culture.add_venue(nd::VenueKind::Shrine, 1.0f);
  const nd::VenueId tavern = culture.add_venue(nd::VenueKind::Tavern, 1.0f);
  REQUIRE(shrine != nd::kNoVenue);
  REQUIRE(tavern != nd::kNoVenue);

  // Дневной mood культуры: shrine 1.0 + tavern 0.25 == 1.25 * 10 == 12.5,
  // поэтому бюджет посещаемости = 20 - 12.5 == 7.5 (потолок один на сутки).
  REQUIRE(near(culture.daily_bonus(30).mood_delta, 12.5f));
  REQUIRE(near(culture.attendance_budget(), 7.5f));
  REQUIRE_FALSE(culture.attendance_day_started());

  // begin_day сбрасывает бюджет; до первого начисления он полный.
  culture.begin_day(5);
  REQUIRE(culture.attendance_day_started());
  REQUIRE(culture.attendance_day() == 5);
  REQUIRE(culture.attendance_used() == 0.0f);
  REQUIRE(near(culture.attendance_remaining(), 7.5f));

  // Полное место выбирает весь остаток дневного бюджета.
  REQUIRE(near(culture.attendance_bonus(5, shrine, 8), 7.5f));
  REQUIRE(near(culture.attendance_used(), 7.5f));
  REQUIRE(culture.attendance_remaining() == 0.0f);
  REQUIRE(culture.attendance_bonus(5, tavern, 8) == 0.0f);
  REQUIRE(culture.attendance_bonus(5, shrine, 8) == 0.0f);

  // Повторный begin_day того же дня бюджет не возвращает (no-op).
  culture.begin_day(5);
  REQUIRE(near(culture.attendance_used(), 7.5f));
  REQUIRE(culture.attendance_bonus(5, tavern, 8) == 0.0f);

  // Новый день — бюджет снова полный.
  culture.begin_day(6);
  REQUIRE(culture.attendance_used() == 0.0f);
  REQUIRE(near(culture.attendance_remaining(), 7.5f));

  // shrine с 2 посетителями даёт 5, tavern получает только остаток 2.5.
  float day_sum = 0.0f;
  day_sum += culture.attendance_bonus(6, shrine, 2); // 5
  day_sum += culture.attendance_bonus(6, tavern, 8); // остаток 2.5
  REQUIRE(near(day_sum, 7.5f));
  REQUIRE(near(culture.attendance_used(), 7.5f));
  REQUIRE(culture.attendance_remaining() == 0.0f);
  REQUIRE(culture.attendance_bonus(6, shrine, 2) == 0.0f);

  // Сумма за день никогда не превышает потолок.
  REQUIRE(culture.attendance_used() <= culture.tuning().max_mood_bonus);
}

TEST_CASE("sim_culture: max_mood_bonus = 5 bounds attendance across venues", "[sim_culture]") {
  nd::CultureTuning tuning = test_tuning();
  tuning.max_mood_bonus = 5.0f;
  nd::CultureSystem culture(tuning);

  // 5 храмов качества 0.08: daily_bonus mood == 5 * 0.08 * 10 == 4,
  // бюджет посещаемости == 5 - 4 == 1.
  std::vector<nd::VenueId> venues;
  for (int i = 0; i < 5; ++i) {
    const nd::VenueId id = culture.add_venue(nd::VenueKind::Shrine, 0.08f);
    REQUIRE(id != nd::kNoVenue);
    venues.push_back(id);
  }
  REQUIRE(near(culture.daily_bonus(20).mood_delta, 4.0f));
  REQUIRE(near(culture.attendance_budget(), 1.0f));

  // Полная посадка: raw == 0.4 у каждого, сумма 2, но за день выдаётся 1.
  culture.begin_day(1);
  float sum = 0.0f;
  for (const nd::VenueId id : venues) {
    sum += culture.attendance_bonus(1, id, 8);
  }
  REQUIRE(near(sum, 1.0f));
  REQUIRE(near(culture.attendance_used(), 1.0f));
  REQUIRE(culture.attendance_remaining() == 0.0f);

  // Меньшие вклады копятся, но не больше бюджета: 5 * 0.25 = 1.25 -> 1.
  culture.begin_day(2);
  sum = 0.0f;
  for (const nd::VenueId id : venues) {
    sum += culture.attendance_bonus(2, id, 5);
  }
  REQUIRE(near(sum, 1.0f));
  REQUIRE(near(culture.attendance_used(), 1.0f));
  REQUIRE(culture.attendance_remaining() == 0.0f);

  // А 5 * 0.1 == 0.5 < 1 — бюджет расходуется частично.
  culture.begin_day(3);
  sum = 0.0f;
  for (const nd::VenueId id : venues) {
    sum += culture.attendance_bonus(3, id, 2);
  }
  REQUIRE(near(sum, 0.5f));
  REQUIRE(near(culture.attendance_used(), 0.5f));
  REQUIRE(near(culture.attendance_remaining(), 0.5f));
}

TEST_CASE("sim_culture: inactive venues do not spend the attendance budget", "[sim_culture]") {
  nd::CultureSystem culture(test_tuning());
  const nd::VenueId shrine = culture.add_venue(nd::VenueKind::Shrine, 1.0f);
  const nd::VenueId dormant = culture.add_venue(nd::VenueKind::Tavern, 1.0f);
  REQUIRE(shrine != nd::kNoVenue);
  REQUIRE(dormant != nd::kNoVenue);
  REQUIRE(culture.set_active(dormant, false));
  // daily_bonus mood == 10 (только shrine), бюджет == 20 - 10 == 10.
  REQUIRE(near(culture.attendance_budget(), 10.0f));

  culture.begin_day(3);
  REQUIRE(culture.attendance_bonus(3, dormant, 8) == 0.0f);
  REQUIRE(culture.attendance_used() == 0.0f);
  REQUIRE(near(culture.attendance_remaining(), 10.0f));

  // Нулевые посетители и неизвестный id тоже не тратят бюджет.
  REQUIRE(culture.attendance_bonus(3, shrine, 0) == 0.0f);
  REQUIRE(culture.attendance_bonus(3, 9999, 8) == 0.0f);
  REQUIRE(culture.attendance_used() == 0.0f);

  // Полное активное место тратит ровно свой вклад.
  REQUIRE(near(culture.attendance_bonus(3, shrine, 2), 5.0f));
  REQUIRE(near(culture.attendance_used(), 5.0f));

  // Выключение места израсходованное не возвращает.
  REQUIRE(culture.set_active(shrine, false));
  REQUIRE(near(culture.attendance_used(), 5.0f));
  REQUIRE(culture.attendance_bonus(3, shrine, 8) == 0.0f);
  REQUIRE(near(culture.attendance_used(), 5.0f));

  // День передаётся явно: без begin_day первый вызов стартует переданный день.
  nd::CultureSystem fresh(test_tuning());
  REQUIRE_FALSE(fresh.attendance_day_started());
  const nd::VenueId id = fresh.add_venue(nd::VenueKind::Shrine, 1.0f);
  REQUIRE(id != nd::kNoVenue);
  REQUIRE(near(fresh.attendance_bonus(42, id, 8), 10.0f));
  REQUIRE(fresh.attendance_day_started());
  REQUIRE(fresh.attendance_day() == 42);
  REQUIRE(fresh.attendance_bonus(42, 9999, 8) == 0.0f);
}

TEST_CASE("sim_culture: attendance_for_day scans all venues and respects the budget",
          "[sim_culture]") {
  nd::CultureTuning tuning = test_tuning();
  tuning.max_mood_bonus = 5.0f;
  nd::CultureSystem culture(tuning);
  // 4 храма качества 0.1: daily_bonus mood == 0.4 * 10 == 4, бюджет == 1.
  for (int i = 0; i < 4; ++i) {
    REQUIRE(culture.add_venue(nd::VenueKind::Shrine, 0.1f) != nd::kNoVenue);
  }
  REQUIRE(near(culture.daily_bonus(12).mood_delta, 4.0f));
  REQUIRE(near(culture.attendance_budget(), 1.0f));

  // Полная посадка: raw 4 * 0.5 == 2, ровно потолок 1.
  const std::vector<std::uint32_t> all_full{8, 8, 8, 8};
  culture.begin_day(10);
  REQUIRE(near(culture.attendance_for_day(10, all_full), 1.0f));
  REQUIRE(near(culture.attendance_used(), 1.0f));

  // Короткий span: оставшиеся места считаются без посетителей (3 * 0.5 == 1.5 -> 1).
  const std::vector<std::uint32_t> three_full{8, 8, 8};
  culture.begin_day(11);
  REQUIRE(near(culture.attendance_for_day(11, three_full), 1.0f));
  REQUIRE(near(culture.attendance_used(), 1.0f));

  // Длинный span: лишние элементы за пределами venues() игнорируются.
  const std::vector<std::uint32_t> extra_long{8, 8, 8, 8, 8, 8, 8, 8};
  culture.begin_day(12);
  REQUIRE(near(culture.attendance_for_day(12, extra_long), 1.0f));
  REQUIRE(near(culture.attendance_used(), 1.0f));

  // Пустой span — нули, бюджет не тронут, но день начат.
  culture.begin_day(13);
  REQUIRE(culture.attendance_for_day(13, {}) == 0.0f);
  REQUIRE(culture.attendance_used() == 0.0f);
  REQUIRE(culture.attendance_day() == 13);

  // Неактивное место в проходе не даёт вклада. Мутация внутри дня 13 не
  // расширяет уже зафиксированный бюджет (daily 4 -> бюджет 1); новый день 14
  // стартует от текущего daily_bonus (3 активных места -> 3, бюджет 2), и
  // raw 3 * 0.5 == 1.5 — выдаётся 1.5.
  REQUIRE(culture.set_active(0, false));
  REQUIRE(near(culture.attendance_budget(), 1.0f));
  culture.begin_day(14);
  REQUIRE(near(culture.attendance_budget(), 2.0f));
  REQUIRE(near(culture.attendance_for_day(14, all_full), 1.5f));
  REQUIRE(near(culture.attendance_used(), 1.5f));
}

TEST_CASE("sim_culture: attendance_for_day without begin_day grants once per day",
          "[sim_culture]") {
  nd::CultureSystem culture(test_tuning());
  const nd::VenueId shrine = culture.add_venue(nd::VenueKind::Shrine, 1.0f);
  REQUIRE(shrine != nd::kNoVenue);
  const std::vector<std::uint32_t> visitors{8};

  // daily_bonus mood == 10, бюджет посещаемости == 10, raw == 20.
  REQUIRE_FALSE(culture.attendance_day_started());

  // begin_day не вызывали: день берётся из аргумента, бюджет не сбрасывается
  // повторным вызовом в тот же день.
  REQUIRE(near(culture.attendance_for_day(7, visitors), 10.0f));
  REQUIRE(culture.attendance_day_started());
  REQUIRE(culture.attendance_day() == 7);
  REQUIRE(near(culture.attendance_used(), 10.0f));
  REQUIRE(culture.attendance_for_day(7, visitors) == 0.0f);
  REQUIRE(near(culture.attendance_used(), 10.0f));

  // Смена дня сбрасывает бюджет, даже без begin_day.
  REQUIRE(near(culture.attendance_for_day(8, visitors), 10.0f));
  REQUIRE(culture.attendance_day() == 8);
  REQUIRE(near(culture.attendance_used(), 10.0f));
  REQUIRE(near(culture.attendance_for_day(9, visitors), 10.0f));
  REQUIRE(culture.attendance_day() == 9);
}

TEST_CASE("sim_culture: daily_bonus plus attendance stays under max", "[sim_culture]") {
  nd::CultureSystem culture(test_tuning()); // max_mood_bonus == 20
  const nd::VenueId shrine = culture.add_venue(nd::VenueKind::Shrine, 1.0f);
  const nd::VenueId tavern = culture.add_venue(nd::VenueKind::Tavern, 1.0f);
  REQUIRE(shrine != nd::kNoVenue);
  REQUIRE(tavern != nd::kNoVenue);

  const nd::CultureBonus daily = culture.daily_bonus(30);
  REQUIRE(near(daily.mood_delta, 12.5f));
  const std::vector<std::uint32_t> visitors{8, 8};
  const float attendance = culture.attendance_for_day(21, visitors);
  // Бюджет посещаемости == max - daily_bonus.mood_delta.
  REQUIRE(near(attendance, culture.tuning().max_mood_bonus - daily.mood_delta));
  REQUIRE(near(attendance, 7.5f));
  REQUIRE(daily.mood_delta + attendance <= culture.tuning().max_mood_bonus + 1e-4f);
  REQUIRE(near(daily.mood_delta + attendance, 20.0f));

  // Следующий день: тот же бюджет и та же суммарная граница.
  const float next_attendance = culture.attendance_for_day(22, visitors);
  REQUIRE(near(next_attendance, 7.5f));
  REQUIRE(near(culture.daily_bonus(30).mood_delta + next_attendance, 20.0f));
}

TEST_CASE("sim_culture: mutations after daily_bonus keep the day within max", "[sim_culture]") {
  const std::vector<std::uint32_t> all_full{8, 8};

  // set_active(false) между daily_bonus(pop) и attendance_for_day: бюджет
  // остаётся от применённого daily (12.5), а не пересчитывается от 2.5.
  {
    nd::CultureSystem culture(test_tuning()); // max_mood_bonus == 20
    const nd::VenueId shrine = culture.add_venue(nd::VenueKind::Shrine, 1.0f);
    const nd::VenueId tavern = culture.add_venue(nd::VenueKind::Tavern, 1.0f);
    REQUIRE(shrine != nd::kNoVenue);
    REQUIRE(tavern != nd::kNoVenue);

    const float daily = culture.daily_bonus(30).mood_delta;
    REQUIRE(near(daily, 12.5f));
    REQUIRE(culture.set_active(shrine, false));
    const float attendance = culture.attendance_for_day(1, all_full);
    REQUIRE(near(attendance, 7.5f));
    REQUIRE(near(culture.attendance_budget(), 7.5f));
    REQUIRE(daily + attendance <= culture.tuning().max_mood_bonus + 1e-4f);
    REQUIRE(near(daily + attendance, 20.0f));

    // Новый день: daily_bonus(30) снова даёт 2.5 (только таверна), бюджет
    // 17.5, и сумма за сутки снова ровно 20.
    const float next_daily = culture.daily_bonus(30).mood_delta;
    REQUIRE(near(next_daily, 2.5f));
    const float next_attendance = culture.attendance_for_day(2, all_full);
    REQUIRE(near(next_attendance, 17.5f));
    REQUIRE(near(culture.attendance_budget(), 17.5f));
    REQUIRE(next_daily + next_attendance <= culture.tuning().max_mood_bonus + 1e-4f);
    REQUIRE(near(next_daily + next_attendance, 20.0f));
  }

  // remove_venue между daily_bonus и attendance_for_day.
  {
    nd::CultureSystem culture(test_tuning());
    const nd::VenueId shrine = culture.add_venue(nd::VenueKind::Shrine, 1.0f);
    const nd::VenueId art = culture.add_venue(nd::VenueKind::Art, 1.0f);
    REQUIRE(shrine != nd::kNoVenue);
    REQUIRE(art != nd::kNoVenue);

    const float daily = culture.daily_bonus(20).mood_delta;
    REQUIRE(near(daily, 17.5f));
    REQUIRE(culture.remove_venue(art));
    const float attendance = culture.attendance_for_day(3, all_full);
    REQUIRE(near(attendance, 2.5f));
    REQUIRE(near(culture.attendance_budget(), 2.5f));
    REQUIRE(daily + attendance <= culture.tuning().max_mood_bonus + 1e-4f);
    REQUIRE(near(daily + attendance, 20.0f));
  }

  // set_tuning вниз по mood_bonus_per_quality между daily_bonus и
  // attendance_for_day: текущий daily стал 0, но применённый 12.5 не забыт.
  {
    nd::CultureSystem culture(test_tuning());
    const nd::VenueId shrine = culture.add_venue(nd::VenueKind::Shrine, 1.0f);
    const nd::VenueId tavern = culture.add_venue(nd::VenueKind::Tavern, 1.0f);
    REQUIRE(shrine != nd::kNoVenue);
    REQUIRE(tavern != nd::kNoVenue);

    const float daily = culture.daily_bonus(20).mood_delta;
    REQUIRE(near(daily, 12.5f));
    nd::CultureTuning lower = culture.tuning();
    lower.mood_bonus_per_quality = 0.0f;
    culture.set_tuning(lower);
    const float attendance = culture.attendance_for_day(4, all_full);
    REQUIRE(near(attendance, 7.5f));
    REQUIRE(near(culture.attendance_budget(), 7.5f));
    REQUIRE(daily + attendance <= culture.tuning().max_mood_bonus + 1e-4f);
    REQUIRE(near(daily + attendance, 20.0f));
  }
}

TEST_CASE("sim_culture: set_tuning down and up in one day does not grant twice", "[sim_culture]") {
  nd::CultureSystem culture(test_tuning()); // max_mood_bonus == 20
  const nd::VenueId shrine = culture.add_venue(nd::VenueKind::Shrine, 1.0f);
  REQUIRE(shrine != nd::kNoVenue);
  const std::vector<std::uint32_t> full{8};

  const float daily = culture.daily_bonus(20).mood_delta;
  REQUIRE(near(daily, 10.0f)); // бюджет посещаемости == 10
  culture.begin_day(5);
  REQUIRE(near(culture.attendance_bonus(5, shrine, 2), 5.0f)); // 2/8 от 20
  REQUIRE(near(culture.attendance_used(), 5.0f));
  REQUIRE(near(culture.attendance_remaining(), 5.0f));

  // Сжимаем max ниже daily: бюджет 0, отчёт об израсходованном клампится,
  // но накопленные 5 не забыты.
  nd::CultureTuning squeezed = culture.tuning();
  squeezed.max_mood_bonus = 8.0f;
  culture.set_tuning(squeezed);
  REQUIRE(culture.attendance_budget() == 0.0f);
  REQUIRE(culture.attendance_used() == 0.0f);
  REQUIRE(culture.attendance_remaining() == 0.0f);

  // Возврат max вверх в тот же день: остаток — только 5, а не полный бюджет.
  nd::CultureTuning restored = culture.tuning();
  restored.max_mood_bonus = 20.0f;
  culture.set_tuning(restored);
  REQUIRE(near(culture.attendance_budget(), 10.0f));
  REQUIRE(near(culture.attendance_used(), 5.0f));
  REQUIRE(near(culture.attendance_remaining(), 5.0f));

  const float rest = culture.attendance_for_day(5, full);
  REQUIRE(near(rest, 5.0f));
  REQUIRE(near(culture.attendance_used(), 10.0f));
  REQUIRE(near(culture.attendance_remaining(), 0.0f));
  REQUIRE(culture.attendance_for_day(5, full) == 0.0f);
  REQUIRE(near(daily + 5.0f + rest, 20.0f));
  REQUIRE(culture.attendance_used() <= culture.tuning().max_mood_bonus);
}

TEST_CASE("sim_culture: pop visitors to attendance_for_day to mood matches M47 budget",
          "[sim_culture]") {
  // Стартовые 3 места витрины (0.9/0.7/0.8) и дефолтный тюнинг: daily mood
  // 1.675 * 8 == 13.4, бюджет посещаемости 20 - 13.4 == 6.6 (D-002/M47).
  nd::CultureSystem culture;
  REQUIRE(culture.add_venue(nd::VenueKind::Shrine, 0.9f) != nd::kNoVenue);
  REQUIRE(culture.add_venue(nd::VenueKind::Tavern, 0.7f) != nd::kNoVenue);
  REQUIRE(culture.add_venue(nd::VenueKind::Art, 0.8f) != nd::kNoVenue);

  const float day1_daily = culture.daily_bonus(20).mood_delta;
  REQUIRE(near(day1_daily, 13.4f));
  REQUIRE(near(culture.attendance_budget(), 6.6f));

  // pop=20 распределён по 3 активным местам ровно по одному жителю на место
  // (7, 7, 6; capacity 8 не превышен) — вход attendance_for_day из main.
  const std::vector<std::uint32_t> visitors{7, 7, 6};
  const float day1 = culture.attendance_for_day(10, visitors);
  REQUIRE(near(day1, 6.6f));
  REQUIRE(near(culture.attendance_used(), 6.6f));
  REQUIRE(near(culture.attendance_remaining(), 0.0f));
  REQUIRE(day1_daily + day1 <= culture.tuning().max_mood_bonus + 1e-4f);
  REQUIRE(near(day1_daily + day1, 20.0f));

  // Повторного начисления в те же сутки нет; новый день — снова 6.6.
  REQUIRE(culture.attendance_for_day(10, visitors) == 0.0f);
  const float day2_daily = culture.daily_bonus(20).mood_delta;
  REQUIRE(near(day2_daily, 13.4f));
  const float day2 = culture.attendance_for_day(11, visitors);
  REQUIRE(near(day2, 6.6f));
  REQUIRE(near(day2_daily + day2, 20.0f));

  // pop=0 / пустая культура -> нули, без падения.
  nd::CultureSystem empty;
  REQUIRE(empty.daily_bonus(0).mood_delta == 0.0f);
  REQUIRE(empty.attendance_for_day(0, {}) == 0.0f);
  REQUIRE(empty.attendance_budget() == 20.0f);
}

TEST_CASE("sim_culture: set_upkeep inf is clamped", "[sim_culture]") {
  nd::CultureSystem culture(test_tuning());
  const nd::VenueId id = culture.add_venue(nd::VenueKind::Shrine, 1.0f, {}, 2.0f);
  REQUIRE(id != nd::kNoVenue);

  REQUIRE(culture.set_upkeep(id, std::numeric_limits<float>::infinity()));
  REQUIRE(culture.venue(id)->upkeep == nd::kMaxUpkeep);
  REQUIRE(std::isfinite(culture.venue(id)->upkeep));
  REQUIRE(std::isfinite(nd::daily_upkeep(culture)));
  REQUIRE(near(nd::daily_upkeep(culture), nd::kMaxUpkeep));

  // +inf в add_venue тоже клампится, а не протекает в кеш.
  const nd::VenueId added =
      culture.add_venue(nd::VenueKind::Art, 0.5f, {}, std::numeric_limits<float>::infinity());
  REQUIRE(added != nd::kNoVenue);
  REQUIRE(culture.venue(added)->upkeep == nd::kMaxUpkeep);
  REQUIRE(std::isfinite(nd::daily_upkeep(culture)));
  REQUIRE(near(nd::daily_upkeep(culture), 2.0f * nd::kMaxUpkeep));
}

TEST_CASE("sim_culture: capacity is configurable without changing add_venue", "[sim_culture]") {
  nd::CultureSystem culture(test_tuning());

  // Перегрузка add_venue с явной вместимостью.
  const nd::VenueId big = culture.add_venue(nd::VenueKind::Art, 1.0f, {}, 0.0f, 20);
  REQUIRE(big != nd::kNoVenue);
  REQUIRE(culture.venue(big) != nullptr);
  REQUIRE(culture.venue(big)->capacity == 20);
  REQUIRE(near(culture.attendance_preview(big, 10), 10.0f)); // 1.0 * 10/20 * 20
  REQUIRE(near(culture.attendance_preview(big, 20), 20.0f));

  // Сеттер и значение по умолчанию.
  const nd::VenueId def = culture.add_venue(nd::VenueKind::Tavern, 1.0f);
  REQUIRE(def != nd::kNoVenue);
  REQUIRE(culture.venue(def)->capacity == 8);

  REQUIRE(culture.set_capacity(def, 4));
  REQUIRE(culture.venue(def)->capacity == 4);
  REQUIRE(near(culture.attendance_preview(def, 4), 20.0f));
  REQUIRE(near(culture.attendance_preview(def, 2), 10.0f));

  // Нулевая вместимость — бонуса нет, деления на ноль не происходит.
  REQUIRE(culture.set_capacity(def, 0));
  REQUIRE(culture.venue(def)->capacity == 0);
  REQUIRE(culture.attendance_preview(def, 4) == 0.0f);

  REQUIRE_FALSE(culture.set_capacity(nd::kNoVenue, 8));
  REQUIRE_FALSE(culture.set_capacity(9999, 8));
}

TEST_CASE("sim_culture: all 1000 venues x 1000 days stay under budget", "[sim_culture][perf]") {
  constexpr std::uint32_t kVenues = 1000;
  constexpr std::uint32_t kDays = 1000;
  // 1000 мест × 1000 дней — дневной бюджет. Best-of-5; под ASan всё в разы
  // дороже, поэтому бюджет санитайзера отдельный; Debug — 8 мс с запасом на
  // нагруженный CI.
#if defined(ASAN_ENABLED) || defined(UBSAN_ENABLED) || defined(TSAN_ENABLED)
  // На общем CI под ASan лучший из 5 прогонов доходит до ~20.2 мс — 30 мс
  // оставляет запас на шум раннера.
  constexpr double kBudgetMs = 30.0;
#else
  constexpr double kBudgetMs = 8.0;
#endif

  nd::CultureSystem culture(test_tuning()); // max_mood_bonus == 20
  std::vector<std::uint32_t> visitors(kVenues);
  for (std::uint32_t i = 0; i < kVenues; ++i) {
    const nd::VenueKind kind = static_cast<nd::VenueKind>(i % 3u);
    // Качество маленькое, чтобы daily_bonus не выбирал весь max_mood_bonus и
    // у посещаемости оставался ненулевой дневной бюджет (иначе скан не нужен).
    const float quality = 0.002f;
    const float upkeep = static_cast<float>(i % 7u) * 0.5f;
    REQUIRE(culture.add_venue(kind, quality, {}, upkeep) != nd::kNoVenue);
    visitors[i] = i % 9u; // 0..8 посетителей: часть мест пустует
  }
  REQUIRE(culture.venue_count() == kVenues);

  const float expected_upkeep = nd::daily_upkeep(culture);
  REQUIRE(expected_upkeep > 0.0f);
  const float max_bonus = culture.tuning().max_mood_bonus;
  const float daily_mood = culture.daily_bonus(1).mood_delta;
  REQUIRE(daily_mood > 0.0f);
  REQUIRE(daily_mood < max_bonus);
  const float expected_day_budget = max_bonus - daily_mood;
  REQUIRE(near(culture.attendance_budget(), expected_day_budget));

  double best_ms = std::numeric_limits<double>::max();
  double attendance_total = 0.0;
  double upkeep_total = 0.0;
  float max_day_bonus = 0.0f;
  for (int run = 0; run < 5; ++run) {
    double attendance_sum = 0.0;
    double upkeep_sum = 0.0;
    const auto start = std::chrono::steady_clock::now();
    for (std::uint32_t day = 0; day < kDays; ++day) {
      // Один проход по всем 1000 местам за день, не одно пробное место.
      // Проверки бюджета вынесены из таймера: REQUIRE внутри горячего цикла
      // сам создаёт измеримый overhead и делает перф-бюджет нестабильным.
      const float day_bonus = culture.attendance_for_day(day, visitors);
      if (day_bonus > max_day_bonus) {
        max_day_bonus = day_bonus;
      }
      attendance_sum += static_cast<double>(day_bonus);
      upkeep_sum += static_cast<double>(nd::daily_upkeep(culture));
    }
    const double elapsed_ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    if (elapsed_ms < best_ms) {
      best_ms = elapsed_ms;
    }
    attendance_total = attendance_sum;
    upkeep_total = upkeep_sum;
  }

  // Ни один день не превысил бюджет посещаемости; каждый день выдал ровно
  // его (raw-сумма по 1000 местам больше бюджета).
  REQUIRE(max_day_bonus <= expected_day_budget + 1e-4f);
  REQUIRE(max_day_bonus > expected_day_budget - 1e-4f);

  // Результаты наблюдаемы: raw-сумма по 1000 местам больше дневного бюджета
  // (скан реально идёт), поэтому каждый день выдаётся ровно бюджет; содержание
  // совпадает с кешем.
  const double expected_attendance = static_cast<double>(expected_day_budget) * kDays;
  REQUIRE(attendance_total > expected_attendance * 0.999);
  REQUIRE(attendance_total < expected_attendance * 1.001);
  const double expected_upkeep_total = static_cast<double>(expected_upkeep) * kDays;
  REQUIRE(upkeep_total > expected_upkeep_total * 0.999);
  REQUIRE(upkeep_total < expected_upkeep_total * 1.001);

  std::printf(
      "sim_culture all-venues perf: %.4f ms (%u venues x %u days, best of 5, budget %.1f ms)\n",
      best_ms, static_cast<unsigned>(kVenues), static_cast<unsigned>(kDays), kBudgetMs);
  REQUIRE(best_ms < kBudgetMs);
  REQUIRE(culture.memory_bytes() < 1u * 1024u * 1024u);
}
