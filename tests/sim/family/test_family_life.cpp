// tests/sim/family/test_family_life.cpp — беременность, дети, смерть
// родителя M5-FAMILY-01 (зона tests/sim/family/**).
//
// Покрытие:
//   * вероятность зачатия на игровой день: 0 — зачатий нет, 1 — у всех пар;
//   * редкость дефолтной вероятности на длинном прогоне;
//   * детерминизм tick_day: одинаковый seed и история дают одинаковые события;
//   * беременность -> роды через FamilyChildSpawner, возраст новорождённого 0;
//   * рост ребёнка годами: age_days, growth 0..1, опыт/уровень фокусного навыка;
//   * взросление ровно в adult_age_days и событие Adulthood;
//   * смерть родителя: брак распускается, дети помечаются, Mood/стресс горя
//     применяются и зажимаются.

#include <cstddef>
#include <cstdint>
#include <vector>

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

nd::EntityId next_child_id(void* user, nd::EntityId /*mother*/, nd::EntityId /*father*/) {
  auto* next = static_cast<std::uint32_t*>(user);
  const nd::EntityId id = static_cast<nd::EntityId>(*next);
  ++(*next);
  return id;
}

nd::FamilySystem fifty_couples() {
  nd::FamilySystem family;
  for (std::uint32_t i = 0; i < 50; ++i) {
    family.add_marriage(ent(2 * i + 1), ent(2 * i + 2), 0);
  }
  return family;
}

} // namespace

TEST_CASE("sim_family: pregnancy is a rare per-day chance", "[sim_family]") {
  // Вероятность 0: за 50 дней ни одного зачатия, Rng не тратится.
  nd::FamilyTuning never;
  never.daily_pregnancy_chance = 0.0f;
  nd::FamilySystem cold(never);
  for (std::uint32_t i = 0; i < 100; ++i) {
    REQUIRE(cold.add_marriage(ent(2 * i + 1), ent(2 * i + 2), 0));
  }

  nd::Rng cold_rng{1234};
  std::uint32_t cold_conceptions = 0;
  for (std::uint32_t day = 0; day < 50; ++day) {
    const nd::FamilyDayResult result = cold.tick_day(cold_rng, {}, day);
    REQUIRE(result.births == 0);
    cold_conceptions += result.conceptions;
  }
  REQUIRE(cold_conceptions == 0);
  REQUIRE(cold.married_count() == 100);

  // Вероятность 1: каждая свободная пара беременеет в первый же день.
  nd::FamilyTuning always;
  always.daily_pregnancy_chance = 1.0f;
  nd::FamilySystem eager(always);
  for (std::uint32_t i = 0; i < 100; ++i) {
    REQUIRE(eager.add_marriage(ent(2 * i + 1), ent(2 * i + 2), 0));
  }

  nd::Rng eager_rng{9};
  const nd::FamilyDayResult first = eager.tick_day(eager_rng, {}, 0);
  REQUIRE(first.conceptions == 100);
  REQUIRE(first.births == 0);
  REQUIRE(first.children == 0);

  std::size_t pregnant = 0;
  for (const nd::Marriage& marriage : eager.marriages()) {
    REQUIRE(marriage.days_married == 1);
    if (marriage.pregnant()) {
      REQUIRE(marriage.expectant == marriage.a); // v0.1: вынашивает `a`
      REQUIRE(marriage.pregnancy_days == 0);
      ++pregnant;
    }
  }
  REQUIRE(pregnant == 100);
}

TEST_CASE("sim_family: default pregnancy rate stays rare over a long run", "[sim_family]") {
  constexpr std::uint32_t kCouples = 1000;
  constexpr std::uint32_t kDays = 200;

  nd::FamilySystem family; // дефолтная вероятность 1/200
  for (std::uint32_t i = 0; i < kCouples; ++i) {
    REQUIRE(family.add_marriage(ent(2 * i + 1), ent(2 * i + 2), 0));
  }

  // Каждая пара может зачать не более одного раза за 200 дней (беременность
  // длится 252 дня), поэтому ожидание ≈ 630 зачатий, а не 1000.
  nd::Rng rng{777};
  std::uint32_t conceptions = 0;
  for (std::uint32_t day = 0; day < kDays; ++day) {
    conceptions += family.tick_day(rng, {}, day).conceptions;
  }

  REQUIRE(conceptions > 100);
  REQUIRE(conceptions <= kCouples);
  REQUIRE(family.child_count() == 0); // роды ещё не наступили
}

TEST_CASE("sim_family: tick_day is deterministic for the same seed and history", "[sim_family]") {
  nd::FamilySystem first = fifty_couples();
  nd::FamilySystem second = fifty_couples();

  nd::Rng first_rng{4242};
  nd::Rng second_rng{4242};
  std::vector<nd::FamilyEvent> first_events;
  std::vector<nd::FamilyEvent> second_events;

  for (std::uint32_t day = 0; day < 60; ++day) {
    const nd::FamilyDayResult a = first.tick_day(first_rng, {}, day, &first_events);
    const nd::FamilyDayResult b = second.tick_day(second_rng, {}, day, &second_events);

    REQUIRE(a.conceptions == b.conceptions);
    REQUIRE(a.births == b.births);
    REQUIRE(a.children == b.children);
    REQUIRE(a.adults == b.adults);
    REQUIRE(first_events.size() == second_events.size());

    for (std::size_t i = 0; i < first_events.size(); ++i) {
      REQUIRE(first_events[i].kind == second_events[i].kind);
      REQUIRE(first_events[i].a == second_events[i].a);
      REQUIRE(first_events[i].b == second_events[i].b);
      REQUIRE(first_events[i].child == second_events[i].child);
      REQUIRE(first_events[i].tick == second_events[i].tick);
    }
  }

  REQUIRE(first.married_count() == second.married_count());
  for (std::size_t i = 0; i < first.marriages().size(); ++i) {
    REQUIRE(first.marriages()[i].pregnant() == second.marriages()[i].pregnant());
    REQUIRE(first.marriages()[i].pregnancy_days == second.marriages()[i].pregnancy_days);
    REQUIRE(first.marriages()[i].days_married == second.marriages()[i].days_married);
  }
}

TEST_CASE("sim_family: gestation ends with births and the child is registered", "[sim_family]") {
  nd::FamilyTuning tuning;
  tuning.daily_pregnancy_chance = 1.0f;
  tuning.gestation_days = 2;

  nd::FamilySystem family(tuning);
  REQUIRE(family.add_marriage(ent(1), ent(2), 0));
  REQUIRE(family.add_marriage(ent(3), ent(4), 0));

  std::uint32_t next_child = 1000;
  nd::FamilyChildSpawner spawner;
  spawner.fn = &next_child_id;
  spawner.user = &next_child;

  nd::Rng rng{42};
  std::vector<nd::FamilyEvent> events;

  REQUIRE(family.tick_day(rng, spawner, 1, &events).conceptions == 2);
  REQUIRE(family.tick_day(rng, spawner, 2, &events).births == 0);

  const nd::FamilyDayResult birth_day = family.tick_day(rng, spawner, 3, &events);
  REQUIRE(birth_day.births == 2);
  REQUIRE(birth_day.conceptions == 0); // в день родов зачатия не бросаются
  REQUIRE(next_child == 1002);
  REQUIRE(family.child_count() == 2);

  const nd::Child* first_child = family.find_child(ent(1000));
  REQUIRE(first_child != nullptr);
  REQUIRE(first_child->mother == ent(1));
  REQUIRE(first_child->father == ent(2));
  REQUIRE(first_child->age_days == 0);
  REQUIRE(first_child->growth == 0.0f);
  REQUIRE_FALSE(first_child->mother_dead);
  REQUIRE_FALSE(first_child->father_dead);
  REQUIRE(family.find_child(ent(1001)) != nullptr);

  // Новорождённый начинает взрослеть со следующего дня.
  const nd::FamilyDayResult next_day = family.tick_day(rng, spawner, 4);
  REQUIRE(next_day.children == 2);
  REQUIRE(family.find_child(ent(1000))->age_days == 1);

  // Без spawner роды не регистрируются, беременность просто завершается.
  nd::FamilySystem lonely(tuning);
  REQUIRE(lonely.add_marriage(ent(20), ent(21), 0));
  nd::Rng lonely_rng{7};
  lonely.tick_day(lonely_rng, {}, 1);
  lonely.tick_day(lonely_rng, {}, 2);
  const nd::FamilyDayResult no_spawn = lonely.tick_day(lonely_rng, {}, 3);
  REQUIRE(no_spawn.births == 0);
  REQUIRE(lonely.child_count() == 0);
  REQUIRE_FALSE(lonely.marriages()[0].pregnant());
}

TEST_CASE("sim_family: a child grows over years and gains skills", "[sim_family]") {
  nd::FamilyTuning tuning;
  tuning.daily_pregnancy_chance = 0.0f;

  nd::FamilySystem family(tuning);
  REQUIRE(family.add_child(ent(10), ent(1), ent(2), 0) != nullptr);
  const nd::Skill focus = family.find_child(ent(10))->focus;

  nd::Rng rng{5};
  for (std::uint32_t day = 0; day < 100; ++day) {
    family.tick_day(rng, {}, day);
  }

  const nd::Child* child = family.find_child(ent(10));
  REQUIRE(child != nullptr);
  REQUIRE(child->age_days == 100);
  REQUIRE(child->growth > 0.0f);
  REQUIRE(child->growth < 1.0f);
  REQUIRE(child->skills.xp(focus) == 100u * tuning.child_xp_per_day);
  REQUIRE(child->skills.level(focus) >= 1);
  REQUIRE(child->skills.level(focus) <= nd::kMaxSkillLevel);

  // Взросление: growth достигает 1 ровно на adult_age_days, событие Adulthood.
  nd::FamilySystem grown(tuning);
  REQUIRE(grown.add_child(ent(20), ent(1), ent(2), tuning.adult_age_days - 1) != nullptr);
  REQUIRE(grown.find_child(ent(20))->growth < 1.0f);

  nd::Rng grown_rng{6};
  std::vector<nd::FamilyEvent> events;
  const nd::FamilyDayResult result = grown.tick_day(grown_rng, {}, 1, &events);
  REQUIRE(result.children == 1);
  REQUIRE(result.adults == 1);

  const nd::Child* adult = grown.find_child(ent(20));
  REQUIRE(adult != nullptr);
  REQUIRE(adult->age_days == tuning.adult_age_days);
  REQUIRE(adult->growth == 1.0f);

  bool adulthood_event = false;
  for (const nd::FamilyEvent& event : events) {
    if (event.kind == nd::FamilyEventKind::Adulthood && event.child == ent(20)) {
      adulthood_event = true;
      REQUIRE(event.age_days == tuning.adult_age_days);
    }
  }
  REQUIRE(adulthood_event);

  // Чистая формула роста.
  REQUIRE(nd::family_growth_for_age(0, 100) == 0.0f);
  REQUIRE(nd::family_growth_for_age(50, 100) == 0.5f);
  REQUIRE(nd::family_growth_for_age(100, 100) == 1.0f);
  REQUIRE(nd::family_growth_for_age(1000, 100) == 1.0f);
  REQUIRE(nd::family_growth_for_age(50, 0) == 1.0f); // 0 трактуется как 1 день
}

TEST_CASE("sim_family: parent death ends the marriage and grieves the family", "[sim_family]") {
  nd::FamilySystem family;
  REQUIRE(family.add_marriage(ent(1), ent(2), 0));
  REQUIRE(family.add_child(ent(3), ent(1), ent(2), 10) != nullptr);

  const nd::FamilyDeath death = family.on_death(ent(1));
  REQUIRE(death.dead == ent(1));
  REQUIRE(death.had_spouse);
  REQUIRE(death.spouse == ent(2));
  REQUIRE(death.orphaned_children == 1);
  REQUIRE(death.spouse_mood_delta < 0);
  REQUIRE(death.spouse_stress_delta > 0);
  REQUIRE(death.child_mood_delta < 0);
  REQUIRE(death.child_stress_delta > 0);

  REQUIRE_FALSE(family.is_married(ent(1)));
  REQUIRE_FALSE(family.is_married(ent(2)));
  REQUIRE(family.married_count() == 0);

  const nd::Child* orphan = family.find_child(ent(3));
  REQUIRE(orphan != nullptr);
  REQUIRE(orphan->mother_dead);
  REQUIRE_FALSE(orphan->father_dead);
  REQUIRE(orphan->age_days == 10);
  REQUIRE(family.orphan_count() == 1);

  // Горе пережившего партнёра и ребёнка; значения из шапки модуля.
  nd::Mood spouse{};
  nd::apply_family_grief(spouse, death.spouse_mood_delta, death.spouse_stress_delta);
  REQUIRE(spouse.mood == nd::kFamilySpouseDeathMood);
  REQUIRE(spouse.stress == nd::kFamilySpouseDeathStress);

  nd::Mood child_mood{};
  nd::apply_family_grief(child_mood, death.child_mood_delta, death.child_stress_delta);
  REQUIRE(child_mood.mood == nd::kFamilyParentDeathMood);
  REQUIRE(child_mood.stress == nd::kFamilyParentDeathStress);

  // Зажим границ Mood/стресса.
  nd::Mood low{};
  low.mood = -90;
  low.stress = 95;
  nd::apply_family_grief(low, -40, 35);
  REQUIRE(low.mood == -100);
  REQUIRE(low.stress == 100);

  nd::Mood high{};
  high.mood = 90;
  high.stress = 5;
  nd::apply_family_grief(high, 40, -35);
  REQUIRE(high.mood == 100);
  REQUIRE(high.stress == 0);

  // Вдова/вдовец может вступить в новый брак.
  REQUIRE(family.add_marriage(ent(2), ent(4), 20));
  REQUIRE(family.is_married(ent(2)));

  // Смерть ребёнка убирает запись, но не трогает браки.
  const nd::FamilyDeath child_death = family.on_death(ent(3));
  REQUIRE_FALSE(child_death.had_spouse);
  REQUIRE(child_death.orphaned_children == 0);
  REQUIRE(family.find_child(ent(3)) == nullptr);

  // Неизвестный/пустой id безопасен.
  const nd::FamilyDeath unknown = family.on_death(ent(999));
  REQUIRE_FALSE(unknown.had_spouse);
  REQUIRE(unknown.orphaned_children == 0);
  REQUIRE(family.on_death(nd::kNoEntity).dead == nd::kNoEntity);
}

TEST_CASE("sim_family: a child losing both parents is flagged once per parent", "[sim_family]") {
  nd::FamilySystem family;
  REQUIRE(family.add_marriage(ent(1), ent(2), 0));
  REQUIRE(family.add_child(ent(3), ent(1), ent(2), 5) != nullptr);

  const nd::FamilyDeath mother = family.on_death(ent(1));
  REQUIRE(mother.orphaned_children == 1);

  const nd::FamilyDeath father = family.on_death(ent(2));
  REQUIRE(father.orphaned_children == 1); // второй родитель — новый флаг
  REQUIRE_FALSE(father.had_spouse);       // брак уже распущен

  const nd::Child* child = family.find_child(ent(3));
  REQUIRE(child != nullptr);
  REQUIRE(child->mother_dead);
  REQUIRE(child->father_dead);
  REQUIRE(family.orphan_count() == 1);

  // Повторная смерть уже мёртвого родителя ничего не добавляет.
  const nd::FamilyDeath again = family.on_death(ent(1));
  REQUIRE(again.orphaned_children == 0);
  REQUIRE(again.child_mood_delta == 0);
}
