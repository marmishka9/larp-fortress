// tests/sim/family/test_family.cpp — пары и брак M5-FAMILY-01
// (зона tests/sim/family/**).
//
// Покрытие:
//   * пара только при взаимном мнении >= порога; одностороннее мнение,
//     значение ниже порога и граница включительно;
//   * повторный проход не дублирует и не разбивает браки;
//   * детерминированный жадный выбор: tie-break по меньшему сырому EntityId,
//     независимость от порядка входного списка жителей;
//   * регистрация брака: нормализация пары, отказ для kNoEntity/self/
//     занятых/детей;
//   * события PairFormed.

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

void mutual(nd::RelationshipGraph& graph, nd::EntityId a, nd::EntityId b, int opinion_ab,
            int opinion_ba) {
  graph.add(a, b, opinion_ab);
  graph.add(b, a, opinion_ba);
}

} // namespace

TEST_CASE("sim_family: pairs form only on mutual opinion at or above the threshold",
          "[sim_family]") {
  nd::RelationshipGraph graph;
  mutual(graph, ent(1), ent(2), 60, 60);  // взаимно — пара
  mutual(graph, ent(3), ent(4), 80, 10);  // односторонняя симпатия — нет
  mutual(graph, ent(5), ent(6), 49, 49);  // ниже порога — нет
  mutual(graph, ent(7), ent(8), 50, 50);  // ровно порог — пара
  mutual(graph, ent(9), ent(10), 90, 50); // второй ровно на пороге — пара

  const std::vector<nd::EntityId> residents{ent(1), ent(2), ent(3), ent(4), ent(5),
                                            ent(6), ent(7), ent(8), ent(9), ent(10)};

  nd::FamilySystem family;
  std::vector<nd::FamilyEvent> events;
  REQUIRE(family.form_pairs(graph, residents, 5, &events) == 3);
  REQUIRE(family.married_count() == 3);

  REQUIRE(family.is_married(ent(1)));
  REQUIRE(family.is_married(ent(2)));
  const nd::Marriage* first = family.find_marriage(ent(1));
  REQUIRE(first != nullptr);
  REQUIRE(first->other(ent(1)) == ent(2));
  REQUIRE(first->married_tick == 5);

  REQUIRE_FALSE(family.is_married(ent(3)));
  REQUIRE_FALSE(family.is_married(ent(4)));
  REQUIRE_FALSE(family.is_married(ent(5)));
  REQUIRE_FALSE(family.is_married(ent(6)));
  REQUIRE(family.is_married(ent(7)));
  REQUIRE(family.is_married(ent(8)));
  REQUIRE(family.is_married(ent(9)));
  REQUIRE(family.is_married(ent(10)));

  REQUIRE(events.size() == 3);
  for (const nd::FamilyEvent& event : events) {
    REQUIRE(event.kind == nd::FamilyEventKind::PairFormed);
    REQUIRE(event.tick == 5);
    REQUIRE(event.child == nd::kNoEntity);
  }

  // Повторный проход не создаёт второй брак и не меняет существующие.
  REQUIRE(family.form_pairs(graph, residents, 6, &events) == 0);
  REQUIRE(family.married_count() == 3);
  REQUIRE(events.empty());

  // Женатый житель не может образовать новую пару.
  nd::RelationshipGraph second_graph;
  mutual(second_graph, ent(2), ent(11), 70, 70);
  REQUIRE(family.form_pairs(second_graph, residents, 7) == 0);
  REQUIRE(family.married_count() == 3);

  // Одиночка без рёбер не создаёт пару сам с собой.
  nd::FamilySystem lonely;
  REQUIRE(lonely.form_pairs(graph, {ent(42)}, 8) == 0);
  REQUIRE(lonely.married_count() == 0);
}

TEST_CASE("sim_family: pairing is deterministic and independent of resident order",
          "[sim_family]") {
  nd::RelationshipGraph graph;
  // 1 связан и с 2, и с 3 одинаково сильно: выбирается меньший сырой id.
  mutual(graph, ent(1), ent(2), 70, 70);
  mutual(graph, ent(1), ent(3), 70, 70);
  mutual(graph, ent(4), ent(5), 65, 70);
  mutual(graph, ent(6), ent(7), 55, 90);

  const std::vector<nd::EntityId> shuffled{ent(7), ent(2), ent(5), ent(1), ent(6), ent(4), ent(3)};
  const std::vector<nd::EntityId> sorted{ent(1), ent(2), ent(3), ent(4), ent(5), ent(6), ent(7)};

  nd::FamilySystem first;
  REQUIRE(first.form_pairs(graph, shuffled, 1) == 3);

  nd::FamilySystem second;
  REQUIRE(second.form_pairs(graph, sorted, 1) == 3);

  REQUIRE(first.find_marriage(ent(1))->other(ent(1)) == ent(2));
  REQUIRE_FALSE(first.is_married(ent(3)));

  for (std::uint32_t raw = 1; raw <= 7; ++raw) {
    REQUIRE(first.is_married(ent(raw)) == second.is_married(ent(raw)));
  }

  // Дубликаты во входном списке не создают лишних браков.
  const std::vector<nd::EntityId> duplicated{ent(1), ent(1), ent(2), ent(2)};
  nd::FamilySystem third;
  REQUIRE(third.form_pairs(graph, duplicated, 2) == 1);
  REQUIRE(third.married_count() == 1);
}

TEST_CASE("sim_family: marriage registration rejects invalid states", "[sim_family]") {
  nd::FamilySystem family;
  REQUIRE(family.add_marriage(ent(5), ent(3), 10));

  const nd::Marriage* marriage = family.find_marriage(ent(5));
  REQUIRE(marriage != nullptr);
  REQUIRE(marriage->a == ent(3)); // пара нормализована по сырому id
  REQUIRE(marriage->b == ent(5));
  REQUIRE(marriage->married_tick == 10);
  REQUIRE(marriage->days_married == 0);
  REQUIRE_FALSE(marriage->pregnant());
  REQUIRE(marriage->other(ent(3)) == ent(5));
  REQUIRE(family.is_married(ent(3)));
  REQUIRE(family.find_marriage(ent(4)) == nullptr);

  REQUIRE_FALSE(family.add_marriage(ent(3), ent(5), 11)); // уже в браке
  REQUIRE_FALSE(family.add_marriage(ent(3), ent(3), 12)); // self
  REQUIRE_FALSE(family.add_marriage(nd::kNoEntity, ent(4), 13));
  REQUIRE_FALSE(family.add_marriage(ent(4), nd::kNoEntity, 13));
  REQUIRE(family.married_count() == 1);

  // Ребёнок семьи не может жениться и не может быть добавлен дважды.
  REQUIRE(family.add_child(ent(9), ent(3), ent(5), 0) != nullptr);
  REQUIRE(family.is_child(ent(9)));
  REQUIRE_FALSE(family.add_marriage(ent(9), ent(10), 14));
  REQUIRE(family.add_child(ent(9), ent(3), ent(5), 0) == nullptr);
  REQUIRE_FALSE(family.is_child(nd::kNoEntity));
  REQUIRE(family.find_child(ent(77)) == nullptr);

  family.clear();
  REQUIRE(family.married_count() == 0);
  REQUIRE(family.child_count() == 0);
  REQUIRE_FALSE(family.is_married(ent(3)));
}
