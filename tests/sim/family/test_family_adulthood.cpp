// tests/sim/family/test_family_adulthood.cpp — взросление второго поколения
// M32-FAM-04 (зона tests/sim/family/**).
//
// Покрытие:
//   * взросление ровно один раз: adult=true, одно событие Adulthood, дальше
//     age_days/growth/skills не меняются;
//   * is_child(adult) == false, но find_child() находит запись (история семьи);
//   * form_pairs() допускает взрослого ребёнка в пару и по-прежнему исключает
//     несовершеннолетнего;
//   * restore_child() выводит adult из age_days (флаг сейва не в приоритете):
//     взрослый по возрасту остаётся взрослым и не растёт, «взрослый» с малым
//     возрастом становится ребёнком; дедупликация видит запись любого статуса;
//   * tuning.max_children блокирует зачатия и роды детерминированно, не
//     вызывая spawner на лимите.

#include <cstddef>
#include <cstdint>
#include <vector>

#include "family.hpp"
#include "relationship_graph.hpp"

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

void mutual(nd::RelationshipGraph& graph, nd::EntityId a, nd::EntityId b, int opinion_ab,
            int opinion_ba) {
  graph.add(a, b, opinion_ab);
  graph.add(b, a, opinion_ba);
}

std::uint32_t count_adulthood(const std::vector<nd::FamilyEvent>& events) {
  std::uint32_t count = 0;
  for (const nd::FamilyEvent& event : events) {
    if (event.kind == nd::FamilyEventKind::Adulthood) {
      ++count;
    }
  }
  return count;
}

} // namespace

TEST_CASE("sim_family: adulthood happens once and freezes the child", "[sim_family]") {
  nd::FamilyTuning tuning;
  tuning.daily_pregnancy_chance = 0.0f;

  nd::FamilySystem family(tuning);
  REQUIRE(family.add_child(ent(100), ent(1), ent(2), tuning.adult_age_days - 1) != nullptr);
  REQUIRE(family.is_child(ent(100)));
  REQUIRE_FALSE(family.find_child(ent(100))->adult);

  nd::Rng rng{11};
  std::vector<nd::FamilyEvent> events;
  const nd::FamilyDayResult first = family.tick_day(rng, {}, 1, &events);
  REQUIRE(first.children == 1); // в этот день ребёнок ещё был несовершеннолетним
  REQUIRE(first.adults == 1);
  REQUIRE(count_adulthood(events) == 1);

  const nd::Child* grown = family.find_child(ent(100));
  REQUIRE(grown != nullptr);
  REQUIRE(grown->adult);
  REQUIRE(grown->age_days == tuning.adult_age_days);
  REQUIRE(grown->growth == 1.0f);
  REQUIRE_FALSE(family.is_child(ent(100)));

  const std::uint32_t frozen_age = grown->age_days;
  const std::uint32_t frozen_xp = grown->skills.xp(grown->focus);
  const float frozen_growth = grown->growth;

  // Взрослый больше не растёт и не даёт новых событий взросления.
  for (std::uint32_t day = 2; day <= 50; ++day) {
    const nd::FamilyDayResult later = family.tick_day(rng, {}, day, &events);
    REQUIRE(later.adults == 0);
    REQUIRE(later.children == 0); // adult-записи не считаются растущими детьми
    REQUIRE(count_adulthood(events) == 0);
  }

  const nd::Child* still = family.find_child(ent(100));
  REQUIRE(still != nullptr);
  REQUIRE(still->adult);
  REQUIRE(still->age_days == frozen_age);
  REQUIRE(still->growth == frozen_growth);
  REQUIRE(still->skills.xp(still->focus) == frozen_xp);
  REQUIRE(family.is_child(ent(100)) == false);
}

TEST_CASE("sim_family: an adult child is accepted by form_pairs, a minor is not", "[sim_family]") {
  nd::FamilyTuning tuning;
  tuning.daily_pregnancy_chance = 0.0f;

  nd::FamilySystem family(tuning);
  REQUIRE(family.add_child(ent(10), ent(1), ent(2), tuning.adult_age_days - 1) != nullptr);
  REQUIRE(family.add_child(ent(11), ent(1), ent(2), 0) != nullptr);

  nd::Rng rng{12};
  family.tick_day(rng, {}, 1); // ent(10) взрослеет, ent(11) остаётся ребёнком

  REQUIRE_FALSE(family.is_child(ent(10)));
  REQUIRE(family.is_child(ent(11)));
  REQUIRE(family.find_child(ent(10)) != nullptr); // запись-история сохраняется

  nd::RelationshipGraph graph;
  mutual(graph, ent(10), ent(30), 70, 70); // взрослый ребёнок + посторонний
  mutual(graph, ent(11), ent(31), 70, 70); // несовершеннолетний + посторонний

  const std::vector<nd::EntityId> residents{ent(10), ent(11), ent(30), ent(31)};
  std::vector<nd::FamilyEvent> events;
  REQUIRE(family.form_pairs(graph, residents, 2, &events) == 1);

  REQUIRE(family.is_married(ent(10)));
  REQUIRE(family.is_married(ent(30)));
  REQUIRE(family.find_marriage(ent(10))->other(ent(10)) == ent(30));
  REQUIRE_FALSE(family.is_married(ent(11)));
  REQUIRE_FALSE(family.is_married(ent(31)));
  REQUIRE(events.size() == 1);
  REQUIRE(events[0].kind == nd::FamilyEventKind::PairFormed);
}

TEST_CASE("sim_family: max_children stops conception and births", "[sim_family]") {
  nd::FamilyTuning tuning;
  tuning.daily_pregnancy_chance = 1.0f;
  tuning.gestation_days = 1;
  tuning.max_children = 2;

  nd::FamilySystem family(tuning);
  REQUIRE(family.add_marriage(ent(1), ent(2), 0));
  REQUIRE(family.add_marriage(ent(3), ent(4), 0));

  std::uint32_t next_child = 1000;
  nd::FamilyChildSpawner spawner;
  spawner.fn = &next_child_id;
  spawner.user = &next_child;

  nd::Rng rng{13};
  const nd::FamilyDayResult conceived = family.tick_day(rng, spawner, 1);
  REQUIRE(conceived.conceptions == 2);
  REQUIRE(conceived.births == 0);

  // Оба ребёнка помещаются в лимит: роды идут в порядке регистрации браков.
  const nd::FamilyDayResult born = family.tick_day(rng, spawner, 2);
  REQUIRE(born.births == 2);
  REQUIRE(family.child_count() == 2);
  REQUIRE(next_child == 1002);

  // На лимите новые зачатия не регистрируются.
  const nd::FamilyDayResult full = family.tick_day(rng, spawner, 3);
  REQUIRE(full.conceptions == 0);
  REQUIRE(full.births == 0);
  REQUIRE(next_child == 1002); // spawner не вызывался
  REQUIRE(family.child_count() == 2);

  // Лимит заранее заполнен записями: зачатие тоже не регистрируется, хотя
  // вероятность 1.0 и бросок Rng выполняется.
  nd::FamilySystem prefilled(tuning);
  REQUIRE(prefilled.add_child(ent(50), nd::kNoEntity, nd::kNoEntity, 0) != nullptr);
  REQUIRE(prefilled.add_child(ent(51), nd::kNoEntity, nd::kNoEntity, 0) != nullptr);
  REQUIRE(prefilled.add_marriage(ent(60), ent(61), 0));
  nd::Rng prefilled_rng{14};
  const nd::FamilyDayResult blocked = prefilled.tick_day(prefilled_rng, spawner, 1);
  REQUIRE(blocked.conceptions == 0);
  REQUIRE(blocked.births == 0);
  REQUIRE(prefilled.child_count() == 2);
}

TEST_CASE("sim_family: restore_child derives adult from age and keeps it frozen", "[sim_family]") {
  nd::FamilyTuning tuning;
  tuning.daily_pregnancy_chance = 0.0f;

  nd::FamilySystem source(tuning);
  REQUIRE(source.add_child(ent(70), ent(1), ent(2), tuning.adult_age_days - 1) != nullptr);
  nd::Rng source_rng{15};
  source.tick_day(source_rng, {}, 1); // взросление
  const nd::Child saved = *source.find_child(ent(70));
  REQUIRE(saved.adult);

  // Взрослый по возрасту остаётся взрослым и не растёт после загрузки.
  nd::FamilySystem loaded(tuning);
  nd::Child* restored = loaded.restore_child(saved);
  REQUIRE(restored != nullptr);
  REQUIRE(restored->adult);
  REQUIRE_FALSE(loaded.is_child(ent(70)));
  REQUIRE(loaded.find_child(ent(70)) != nullptr);
  REQUIRE(loaded.find_child(ent(70))->age_days == tuning.adult_age_days);

  nd::Rng loaded_rng{16};
  const nd::FamilyDayResult day = loaded.tick_day(loaded_rng, {}, 2);
  REQUIRE(day.children == 0);
  REQUIRE(day.adults == 0);
  REQUIRE(loaded.find_child(ent(70))->age_days == tuning.adult_age_days);

  // Дедупликация видит взрослую запись, хотя is_child() для неё false.
  REQUIRE(loaded.add_child(ent(70), ent(1), ent(2), 0) == nullptr);
  REQUIRE(loaded.restore_child(saved) == nullptr);
  REQUIRE(loaded.child_count() == 1);

  // adult=true при возрасте ниже порога не принимается: взрослость выводится
  // из возраста, иначе битый сейв навсегда заморозил бы ребёнка.
  nd::Child flagged;
  flagged.id = ent(80);
  flagged.age_days = 10;
  flagged.adult = true;
  nd::FamilySystem direct(tuning);
  REQUIRE(direct.restore_child(flagged) != nullptr);
  REQUIRE_FALSE(direct.find_child(ent(80))->adult);
  REQUIRE(direct.is_child(ent(80)));
  REQUIRE(direct.find_child(ent(80))->growth ==
          nd::family_growth_for_age(flagged.age_days, tuning.child_growth_days));
  // Запись остаётся растущей: флаг не заморозил её.
  nd::Rng direct_rng{18};
  REQUIRE(direct.tick_day(direct_rng, {}, 1).children == 1);
  REQUIRE(direct.find_child(ent(80))->age_days == 11);
  REQUIRE_FALSE(direct.find_child(ent(80))->adult);

  // age_days >= порога даёт adult=true независимо от флага в записи.
  nd::Child aged;
  aged.id = ent(81);
  aged.age_days = tuning.adult_age_days;
  aged.adult = false;
  nd::FamilySystem by_age(tuning);
  REQUIRE(by_age.restore_child(aged) != nullptr);
  REQUIRE(by_age.find_child(ent(81))->adult);
  REQUIRE_FALSE(by_age.is_child(ent(81)));
  REQUIRE(by_age.find_child(ent(81))->growth == 1.0f);
  // Индексы согласованы: дубликат по-прежнему отклоняется, запись одна.
  REQUIRE(by_age.restore_child(aged) == nullptr);
  REQUIRE(by_age.add_child(ent(81), ent(1), ent(2), 0) == nullptr);
  REQUIRE(by_age.child_count() == 1);
  // Повторного взросления нет: запись уже взрослая по возрасту.
  nd::Rng by_age_rng{19};
  const nd::FamilyDayResult by_age_day = by_age.tick_day(by_age_rng, {}, 1);
  REQUIRE(by_age_day.children == 0);
  REQUIRE(by_age_day.adults == 0);
  REQUIRE(by_age.find_child(ent(81))->age_days == tuning.adult_age_days);

  // Ребёнок, зарегистрированный уже взрослым по возрасту, тоже не растёт.
  nd::FamilySystem old(tuning);
  REQUIRE(old.add_child(ent(90), ent(1), ent(2), tuning.adult_age_days) != nullptr);
  REQUIRE_FALSE(old.is_child(ent(90)));
  nd::Rng old_rng{17};
  REQUIRE(old.tick_day(old_rng, {}, 1).adults == 0);
}
