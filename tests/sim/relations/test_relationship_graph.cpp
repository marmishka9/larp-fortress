// tests/sim/relations/test_relationship_graph.cpp — тесты задачи M5-REL-01
// (зона tests/sim/relations/**).
//
// Покрытие:
//   * add/update/remove, запрет self-edge и kNoEntity, лимит 32 связи;
//   * зажим opinion в -100..100 для add/update/set/adjust;
//   * односторонность add() и взаимность add_symmetric()/social event;
//   * флаги friend/lover/rival/grudge: set/add/clear и пороги событий;
//   * top(n): сортировка по opinion, tie-break по сырому EntityId, n=0,
//     n > degree, переиспользование out;
//   * decay: постепенное остывание, 10 дней, сохранение флагов и рёбер;
//   * социальные события: разговор +, помощь +, спор -, драка -, драка снимает
//     friend и выставляет rival/grudge;
//   * масштаб: 1000 сущностей x 32 ребра = 32k рёбер, память и время.

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "relationship_graph.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

namespace rf = nd::relation_flags;

nd::EntityId entity(std::uint32_t raw) {
  return static_cast<nd::EntityId>(raw);
}

} // namespace

TEST_CASE("sim_relations: add/update/remove lifecycle", "[sim_relations]") {
  nd::RelationshipGraph graph;
  const nd::EntityId a = entity(1);
  const nd::EntityId b = entity(2);
  const nd::EntityId c = entity(3);

  REQUIRE(graph.add(a, b, 40, rf::kFriend));
  REQUIRE(graph.has(a, b));
  REQUIRE(graph.degree(a) == 1);
  REQUIRE(graph.degree(b) == 0); // ребро одностороннее
  REQUIRE(graph.opinion(a, b) == 40);
  REQUIRE(graph.flags(a, b) == rf::kFriend);
  REQUIRE(graph.edge_count() == 1);

  // Повторный add того же ребра не перезаписывает его.
  REQUIRE_FALSE(graph.add(a, b, -80, rf::kRival));
  REQUIRE(graph.opinion(a, b) == 40);
  REQUIRE(graph.flags(a, b) == rf::kFriend);

  // update меняет только существующее ребро.
  REQUIRE(graph.update(a, b, -120, rf::kRival));
  REQUIRE(graph.opinion(a, b) == -100);
  REQUIRE(graph.flags(a, b) == rf::kRival);
  REQUIRE_FALSE(graph.update(a, c, 10, rf::kNone));

  REQUIRE(graph.find(a, b) != nullptr);
  REQUIRE(graph.find(a, c) == nullptr);
  REQUIRE(graph.find(b, a) == nullptr);

  REQUIRE(graph.remove(a, b));
  REQUIRE_FALSE(graph.has(a, b));
  REQUIRE(graph.opinion(a, b) == 0);
  REQUIRE(graph.degree(a) == 0);
  REQUIRE(graph.edge_count() == 0);
  REQUIRE_FALSE(graph.remove(a, b));
  REQUIRE_FALSE(graph.remove(c, a));

  // Слот переиспользуется после remove.
  REQUIRE(graph.add(a, b, 7));
  REQUIRE(graph.opinion(a, b) == 7);
  REQUIRE(graph.edge_count() == 1);

  graph.clear();
  REQUIRE(graph.edge_count() == 0);
  REQUIRE(graph.entity_count() == 0);
  REQUIRE_FALSE(graph.has(a, b));

  // Self-edge и kNoEntity запрещены.
  REQUIRE_FALSE(graph.add(a, a));
  REQUIRE_FALSE(graph.add(nd::kNoEntity, a));
  REQUIRE_FALSE(graph.add(a, nd::kNoEntity));
}

TEST_CASE("sim_relations: opinion is clamped to -100..100", "[sim_relations]") {
  nd::RelationshipGraph graph;
  const nd::EntityId a = entity(1);

  REQUIRE(graph.add(a, entity(2), 500));
  REQUIRE(graph.opinion(a, entity(2)) == 100);

  REQUIRE(graph.add(a, entity(3), -500));
  REQUIRE(graph.opinion(a, entity(3)) == -100);

  REQUIRE(graph.update(a, entity(2), -1000, rf::kNone));
  REQUIRE(graph.opinion(a, entity(2)) == -100);

  // set/adjust — upsert и тоже зажимают.
  REQUIRE(graph.set_opinion(a, entity(4), 250));
  REQUIRE(graph.opinion(a, entity(4)) == 100);
  REQUIRE(graph.adjust_opinion(a, entity(4), -1000));
  REQUIRE(graph.opinion(a, entity(4)) == -100);

  REQUIRE(graph.set_opinion(a, entity(5), -7));
  REQUIRE(graph.adjust_opinion(a, entity(5), 1000));
  REQUIRE(graph.opinion(a, entity(5)) == 100);

  // adjust с отсутствующим ребром начинает с нуля.
  REQUIRE(graph.adjust_opinion(a, entity(6), -30));
  REQUIRE(graph.opinion(a, entity(6)) == -30);
  REQUIRE(graph.has(a, entity(6)));
}

TEST_CASE("sim_relations: edges are one-sided unless made symmetric", "[sim_relations]") {
  nd::RelationshipGraph graph;
  const nd::EntityId a = entity(1);
  const nd::EntityId b = entity(2);
  const nd::EntityId c = entity(3);
  const nd::EntityId d = entity(4);

  REQUIRE(graph.add(a, b, 30, rf::kFriend));
  REQUIRE(graph.has(a, b));
  REQUIRE_FALSE(graph.has(b, a));
  REQUIRE(graph.opinion(a, b) == 30);
  REQUIRE(graph.opinion(b, a) == 0);

  // Взаимность — два независимых ребра с разным мнением.
  REQUIRE(graph.add(b, a, -30, rf::kRival));
  REQUIRE(graph.has(b, a));
  REQUIRE(graph.opinion(a, b) == 30);
  REQUIRE(graph.opinion(b, a) == -30);

  REQUIRE(graph.add_symmetric(c, d, 60, rf::kLover));
  REQUIRE(graph.opinion(c, d) == 60);
  REQUIRE(graph.opinion(d, c) == 60);
  REQUIRE(graph.flags(d, c) == rf::kLover);

  // add_symmetric атомарен: если у одной стороны нет места, второе ребро не
  // появляется.
  const nd::EntityId full = entity(100);
  for (std::uint32_t i = 0; i < nd::RelationshipGraph::kMaxEdgesPerEntity; ++i) {
    REQUIRE(graph.add(full, entity(200 + i)));
  }
  const nd::EntityId other = entity(999);
  REQUIRE_FALSE(graph.add_symmetric(full, other));
  REQUIRE_FALSE(graph.has(other, full));
  REQUIRE(graph.degree(full) == nd::RelationshipGraph::kMaxEdgesPerEntity);
}

TEST_CASE("sim_relations: 32 edges per entity is the hard cap", "[sim_relations]") {
  nd::RelationshipGraph graph;
  const nd::EntityId hub = entity(1);

  for (std::uint32_t i = 0; i < 32; ++i) {
    REQUIRE(graph.add(hub, entity(2 + i), static_cast<int>(i)));
  }
  REQUIRE(graph.degree(hub) == nd::RelationshipGraph::kMaxEdgesPerEntity);
  REQUIRE(graph.edge_count() == 32);

  REQUIRE_FALSE(graph.add(hub, entity(100)));
  REQUIRE(graph.degree(hub) == 32);

  // Удаление одного ребра освобождает слот.
  REQUIRE(graph.remove(hub, entity(2)));
  REQUIRE(graph.add(hub, entity(100)));
  REQUIRE(graph.degree(hub) == 32);
  REQUIRE(graph.opinion(hub, entity(100)) == 0);
}

TEST_CASE("sim_relations: flags set/add/clear and helpers", "[sim_relations]") {
  nd::RelationshipGraph graph;
  const nd::EntityId a = entity(1);
  const nd::EntityId b = entity(2);

  REQUIRE_FALSE(graph.set_flags(a, b, rf::kFriend));
  REQUIRE(graph.add(a, b, 0, rf::kNone));

  REQUIRE(graph.set_flags(a, b, rf::kFriend | rf::kLover));
  REQUIRE(graph.flags(a, b) == (rf::kFriend | rf::kLover));
  REQUIRE(nd::has_relation_flag(graph.flags(a, b), rf::kFriend));
  REQUIRE_FALSE(nd::has_relation_flag(graph.flags(a, b), rf::kRival));

  REQUIRE(graph.add_flags(a, b, rf::kRival));
  REQUIRE(graph.flags(a, b) == (rf::kFriend | rf::kLover | rf::kRival));

  REQUIRE(graph.clear_flags(a, b, rf::kFriend | rf::kLover));
  REQUIRE(graph.flags(a, b) == rf::kRival);

  // kAll покрывает все четыре именованных флага.
  REQUIRE(rf::kAll == (rf::kFriend | rf::kLover | rf::kRival | rf::kGrudge));
  REQUIRE((graph.flags(a, b) & static_cast<std::uint8_t>(~rf::kAll)) == 0);
}

TEST_CASE("sim_relations: top(n) sorts by opinion then id", "[sim_relations]") {
  nd::RelationshipGraph graph;
  const nd::EntityId a = entity(1000);

  // Специально вразнобой; две связи с opinion 50 проверяют tie-break.
  REQUIRE(graph.add(a, entity(5), 10));
  REQUIRE(graph.add(a, entity(2), 50));
  REQUIRE(graph.add(a, entity(7), -20));
  REQUIRE(graph.add(a, entity(4), 30));
  REQUIRE(graph.add(a, entity(5 + 1), 50));
  REQUIRE(graph.update(a, entity(5), 10, rf::kNone)); // без изменений, ясность

  std::vector<nd::Relationship> out;
  graph.top(a, 2, out);
  REQUIRE(out.size() == 2);
  REQUIRE(out[0].opinion == 50);
  REQUIRE(out[0].other == entity(2)); // меньший id при равном мнении
  REQUIRE(out[1].opinion == 50);
  REQUIRE(out[1].other == entity(6));

  graph.top(a, 10, out); // n > degree возвращает все
  REQUIRE(out.size() == 5);
  REQUIRE(out[0].opinion == 50);
  REQUIRE(out[1].opinion == 50);
  REQUIRE(out[2].opinion == 30);
  REQUIRE(out[3].opinion == 10);
  REQUIRE(out[4].opinion == -20);

  graph.top(a, 1, out);
  REQUIRE(out.size() == 1);
  REQUIRE(out[0].other == entity(2));

  graph.top(a, 0, out);
  REQUIRE(out.empty());

  graph.top(entity(4242), 4, out);
  REQUIRE(out.empty());

  const std::vector<nd::Relationship> top_two = graph.top(a, 2);
  REQUIRE(top_two.size() == 2);
  REQUIRE(top_two[0].other == entity(2));
}

TEST_CASE("sim_relations: decay pulls opinions to zero without dropping ties", "[sim_relations]") {
  nd::RelationshipGraph graph;
  const nd::EntityId a = entity(1);
  const nd::EntityId b = entity(2);
  const nd::EntityId c = entity(3);

  REQUIRE(graph.add(a, b, 80, rf::kFriend));
  REQUIRE(graph.add(a, c, -60, rf::kRival));

  graph.decay(20);
  REQUIRE(graph.opinion(a, b) == 60);
  REQUIRE(graph.opinion(a, c) == -40);

  // Флаги и сами рёбра переживают остывание: это история, не удаление.
  REQUIRE(graph.flags(a, b) == rf::kFriend);
  REQUIRE(graph.flags(a, c) == rf::kRival);
  REQUIRE(graph.degree(a) == 2);

  graph.decay(1000);
  REQUIRE(graph.opinion(a, b) == 0);
  REQUIRE(graph.opinion(a, c) == 0);
  REQUIRE(graph.flags(a, b) == rf::kFriend);

  // 10 дней по 10 очков гарантированно обнуляют мнение до 100.
  REQUIRE(graph.set_opinion(a, b, 70));
  REQUIRE(graph.set_opinion(a, c, -65));
  graph.decay_days(10, 10);
  REQUIRE(graph.opinion(a, b) == 0);
  REQUIRE(graph.opinion(a, c) == 0);

  // no-op аргументы не портят состояние.
  REQUIRE(graph.set_opinion(a, b, 40));
  graph.decay(0);
  graph.decay(-5);
  graph.decay_days(0);
  graph.decay_days(-3);
  REQUIRE(graph.opinion(a, b) == 40);
}

TEST_CASE("sim_relations: social events adjust opinion and flags", "[sim_relations]") {
  nd::RelationshipGraph graph;
  const nd::EntityId a = entity(1);
  const nd::EntityId b = entity(2);

  // Разговор — плюс, взаимно.
  REQUIRE(nd::apply_social_event(graph, nd::SocialEvent::Talk, a, b));
  REQUIRE(graph.opinion(a, b) == 5);
  REQUIRE(graph.opinion(b, a) == 5);
  REQUIRE(graph.has(b, a));
  REQUIRE_FALSE(nd::has_relation_flag(graph.flags(a, b), rf::kFriend));

  // Помощь сильнее разговора; x2 перешагивает порог дружбы.
  REQUIRE(nd::apply_social_event(graph, nd::SocialEvent::Help, a, b, 2));
  REQUIRE(graph.opinion(a, b) == 25);
  REQUIRE(graph.opinion(b, a) == 25);
  REQUIRE(nd::has_relation_flag(graph.flags(a, b), rf::kFriend));
  REQUIRE(nd::has_relation_flag(graph.flags(b, a), rf::kFriend));

  // Спор — минус.
  REQUIRE(nd::apply_social_event(graph, nd::SocialEvent::Argument, a, b));
  REQUIRE(graph.opinion(a, b) == 15);
  REQUIRE(nd::has_relation_flag(graph.flags(a, b), rf::kFriend)); // порог не пройден

  // Драка снимает friend и уводит мнение в минус.
  REQUIRE(nd::apply_social_event(graph, nd::SocialEvent::Fight, a, b));
  REQUIRE(graph.opinion(a, b) == -10);
  REQUIRE_FALSE(nd::has_relation_flag(graph.flags(a, b), rf::kFriend));
  REQUIRE_FALSE(nd::has_relation_flag(graph.flags(a, b), rf::kRival));

  // Вторая драка перешагивает порог соперника, четвёртая — обиды.
  REQUIRE(nd::apply_social_event(graph, nd::SocialEvent::Fight, a, b));
  REQUIRE(graph.opinion(a, b) == -35);
  REQUIRE(nd::has_relation_flag(graph.flags(a, b), rf::kRival));
  REQUIRE_FALSE(nd::has_relation_flag(graph.flags(a, b), rf::kGrudge));

  REQUIRE(nd::apply_social_event(graph, nd::SocialEvent::Fight, a, b, 3));
  REQUIRE(graph.opinion(a, b) == -100);
  REQUIRE(nd::has_relation_flag(graph.flags(a, b), rf::kGrudge));
  REQUIRE(nd::has_relation_flag(graph.flags(b, a), rf::kGrudge));

  // Явные значения: разговор строго положителен, драка строго отрицательна.
  nd::RelationshipGraph fresh;
  REQUIRE(nd::apply_social_event(fresh, nd::SocialEvent::Talk, a, b));
  REQUIRE(fresh.opinion(a, b) > 0);
  REQUIRE(nd::apply_social_event(fresh, nd::SocialEvent::Fight, a, b));
  REQUIRE(fresh.opinion(a, b) < 0);

  // Одностороннее событие не создаёт обратного ребра.
  nd::RelationshipGraph one_way;
  REQUIRE(nd::apply_social_event(one_way, nd::SocialEvent::Argument, a, b, 1, false));
  REQUIRE(one_way.opinion(a, b) == -10);
  REQUIRE(one_way.opinion(b, a) == 0);
  REQUIRE_FALSE(one_way.has(b, a));

  // Невалидные аргументы — false без изменений.
  REQUIRE_FALSE(nd::apply_social_event(graph, nd::SocialEvent::Talk, a, a));
  REQUIRE_FALSE(nd::apply_social_event(graph, nd::SocialEvent::Talk, nd::kNoEntity, b));
  REQUIRE_FALSE(nd::apply_social_event(graph, nd::SocialEvent::Talk, a, b, 0));
  REQUIRE_FALSE(nd::apply_social_event(graph, nd::SocialEvent::Count, a, b));
}

TEST_CASE("sim_relations: 1000 entities x 32 edges scale", "[sim_relations]") {
  constexpr std::uint32_t kEntities = 1000;
  constexpr std::uint32_t kEdgesPerEntity = 32;
  constexpr std::uint32_t kExpectedEdges = kEntities * kEdgesPerEntity;

  nd::RelationshipGraph graph;
  const auto start = std::chrono::steady_clock::now();

  for (std::uint32_t i = 0; i < kEntities; ++i) {
    for (std::uint32_t j = 0; j < kEdgesPerEntity; ++j) {
      const std::uint32_t other = (i + j + 1) % kEntities;
      const int opinion = static_cast<int>((i * 7 + j * 13) % 201) - 100;
      const std::uint8_t flags = (j == 0) ? rf::kFriend : rf::kNone;
      REQUIRE(graph.add(entity(i), entity(other), opinion, flags));
    }
  }

  const auto elapsed =
      std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();

  REQUIRE(graph.entity_count() == kEntities);
  REQUIRE(graph.edge_count() == kExpectedEdges);
  REQUIRE(graph.degree(entity(0)) == kEdgesPerEntity);
  REQUIRE(graph.degree(entity(kEntities - 1)) == kEdgesPerEntity);

  // 32k рёбер в Debug-сборке — это единицы миллисекунд; 2 c дают запас на
  // ASan/UBSan и медленные CI-машины, не маскируя квадратичный рост.
  REQUIRE(elapsed < 2000.0);

  // Узлы (32 ребра) + открытая хеш-таблица для 1000 сущностей: < 8 МБ.
  REQUIRE(graph.memory_bytes() < 8u * 1024u * 1024u);

  // top() на большой выборке: 8 лучших по убыванию, tie-break детерминирован.
  std::vector<nd::Relationship> out;
  graph.top(entity(0), 8, out);
  REQUIRE(out.size() == 8);
  for (std::size_t i = 1; i < out.size(); ++i) {
    const bool ordered =
        out[i - 1].opinion > out[i].opinion ||
        (out[i - 1].opinion == out[i].opinion &&
         static_cast<std::uint32_t>(out[i - 1].other) < static_cast<std::uint32_t>(out[i].other));
    REQUIRE(ordered);
  }

  // Массовое удаление возвращает счётчик и память в исходное состояние.
  for (std::uint32_t i = 0; i < kEntities; ++i) {
    for (std::uint32_t j = 0; j < kEdgesPerEntity; ++j) {
      const std::uint32_t other = (i + j + 1) % kEntities;
      REQUIRE(graph.remove(entity(i), entity(other)));
    }
  }
  REQUIRE(graph.edge_count() == 0);
  REQUIRE(graph.degree(entity(0)) == 0);
  graph.clear();
  REQUIRE(graph.entity_count() == 0);
}
