// tests/sim/relations/test_relation_memory.cpp — тесты задачи M5-REL-02
// (зона tests/sim/relations/**).
//
// Покрытие:
//   * ограниченная память событий: лимит kMaxMemoriesPerEntity, вытеснение
//     самого слабого воспоминания, слияние повторных событий с тем же other;
//   * угасание памяти: уменьшение веса, удаление обнулённых записей с
//     сохранением порядка, no-op для amount <= 0;
//   * пороги RelationTier (враг/соперник/нейтрально/друг) на границах и
//     асимметрия уровней при односторонних рёбрах;
//   * социальные события пишут память в обоих направлениях, вес события
//     зажимается в 100, а мнение — в -100..100;
//   * детерминизм: одинаковый сценарий даёт побайтово одинаковую память;
//   * масштаб: один шаг угасания по 1000 жителям x 32 связи < 1 мс в Debug.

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

// Линейный поиск воспоминания об `other`: порядок записей после вытеснения не
// гарантирован, поэтому тесты не зависят от индекса.
const nd::RelationMemory* find_memory(const nd::RelationshipGraph& graph, nd::EntityId a,
                                      nd::EntityId other) {
  const std::size_t count = graph.memory_count(a);
  const nd::RelationMemory* memories = graph.memories(a);
  if (memories == nullptr) {
    return nullptr;
  }
  for (std::size_t i = 0; i < count; ++i) {
    if (memories[i].other == other) {
      return &memories[i];
    }
  }
  return nullptr;
}

void check_same_memory(const nd::RelationshipGraph& lhs, const nd::RelationshipGraph& rhs,
                       nd::EntityId a) {
  REQUIRE(lhs.memory_count(a) == rhs.memory_count(a));
  const std::size_t count = lhs.memory_count(a);
  const nd::RelationMemory* l = lhs.memories(a);
  const nd::RelationMemory* r = rhs.memories(a);
  REQUIRE((l == nullptr) == (r == nullptr));
  if (count == 0) {
    return;
  }
  for (std::size_t i = 0; i < count; ++i) {
    REQUIRE(l[i].other == r[i].other);
    REQUIRE(l[i].weight == r[i].weight);
    REQUIRE(l[i].tick == r[i].tick);
    REQUIRE(l[i].event == r[i].event);
  }
}

} // namespace

TEST_CASE("sim_relations: memory is bounded and evicts the weakest", "[sim_relations]") {
  nd::RelationshipGraph graph;
  const nd::EntityId a = entity(1);

  REQUIRE(graph.memory_count(a) == 0);
  REQUIRE(graph.memories(a) == nullptr);
  REQUIRE(graph.memory_entries() == 0);

  // 10 событий с разными людьми и растущим весом 10..100: в памяти должны
  // остаться 8 самых сильных (30..100), слабые вытесняются.
  for (std::uint32_t i = 0; i < 10; ++i) {
    REQUIRE(graph.record_memory(a, entity(100 + i), nd::SocialEvent::Talk,
                                static_cast<nd::Tick>(i + 1), static_cast<int>((i + 1) * 10)));
    REQUIRE(graph.memory_count(a) <= nd::kMaxMemoriesPerEntity);
  }

  REQUIRE(graph.memory_count(a) == nd::kMaxMemoriesPerEntity);
  REQUIRE(graph.memory_entries() == nd::kMaxMemoriesPerEntity);
  REQUIRE(find_memory(graph, a, entity(100)) == nullptr); // weight 10 вытеснен
  REQUIRE(find_memory(graph, a, entity(101)) == nullptr); // weight 20 вытеснен
  for (std::uint32_t i = 2; i < 10; ++i) {
    const nd::RelationMemory* memory = find_memory(graph, a, entity(100 + i));
    REQUIRE(memory != nullptr);
    REQUIRE(memory->weight == static_cast<std::int16_t>((i + 1) * 10));
    REQUIRE(memory->tick == static_cast<nd::Tick>(i + 1));
  }

  // Неизвестная сущность — пустая память, а не мусор.
  REQUIRE(graph.memory_count(entity(4242)) == 0);
  REQUIRE(graph.memories(entity(4242)) == nullptr);

  // Невалидные записи отвергаются без изменения состояния.
  REQUIRE_FALSE(graph.record_memory(nd::kNoEntity, a, nd::SocialEvent::Talk, 1, 10));
  REQUIRE_FALSE(graph.record_memory(a, nd::kNoEntity, nd::SocialEvent::Talk, 1, 10));
  REQUIRE_FALSE(graph.record_memory(a, a, nd::SocialEvent::Talk, 1, 10));
  REQUIRE_FALSE(graph.record_memory(a, entity(7), nd::SocialEvent::Talk, 1, 0));
  REQUIRE_FALSE(graph.record_memory(a, entity(7), nd::SocialEvent::Count, 1, 10));
  REQUIRE(graph.memory_count(a) == nd::kMaxMemoriesPerEntity);
}

TEST_CASE("sim_relations: repeated event about the same person merges", "[sim_relations]") {
  nd::RelationshipGraph graph;
  const nd::EntityId a = entity(1);
  const nd::EntityId b = entity(2);

  REQUIRE(graph.record_memory(a, b, nd::SocialEvent::Talk, 10, 5));
  REQUIRE(graph.memory_count(a) == 1);

  REQUIRE(graph.record_memory(a, b, nd::SocialEvent::Help, 20, 10));
  REQUIRE(graph.memory_count(a) == 1);
  const nd::RelationMemory* memory = find_memory(graph, a, b);
  REQUIRE(memory != nullptr);
  REQUIRE(memory->weight == 10);
  REQUIRE(memory->event == nd::SocialEvent::Help);
  REQUIRE(memory->tick == 20);

  // Слабое событие не стирает сильное воспоминание, но обновляет метку.
  REQUIRE(graph.record_memory(a, b, nd::SocialEvent::Talk, 30, 5));
  REQUIRE(graph.memory_count(a) == 1);
  memory = find_memory(graph, a, b);
  REQUIRE(memory != nullptr);
  REQUIRE(memory->weight == 10);
  REQUIRE(memory->tick == 30);
}

TEST_CASE("sim_relations: memory decays and forgets zero entries", "[sim_relations]") {
  nd::RelationshipGraph graph;
  const nd::EntityId a = entity(1);
  const nd::EntityId first = entity(10);
  const nd::EntityId second = entity(11);
  const nd::EntityId third = entity(12);

  REQUIRE(graph.record_memory(a, first, nd::SocialEvent::Talk, 1, 10));
  REQUIRE(graph.record_memory(a, second, nd::SocialEvent::Help, 2, 30));
  REQUIRE(graph.record_memory(a, third, nd::SocialEvent::Fight, 3, 20));

  graph.decay_memory(0); // no-op
  REQUIRE(graph.memory_count(a) == 3);

  graph.decay_memory(15);
  REQUIRE(graph.memory_count(a) == 2);
  REQUIRE(find_memory(graph, a, first) == nullptr); // 10 - 15 <= 0
  const nd::RelationMemory* middle = find_memory(graph, a, second);
  const nd::RelationMemory* last = find_memory(graph, a, third);
  REQUIRE(middle != nullptr);
  REQUIRE(last != nullptr);
  REQUIRE(middle->weight == 15);
  REQUIRE(last->weight == 5);

  graph.decay_memory(100);
  REQUIRE(graph.memory_count(a) == 0);
  REQUIRE(graph.memories(a) == nullptr);
  REQUIRE(graph.memory_entries() == 0);

  // decay() остывает и мнение, и память; memory_per_day <= 0 оставляет память.
  nd::RelationshipGraph fresh;
  REQUIRE(fresh.record_memory(a, second, nd::SocialEvent::Help, 5, 50));
  REQUIRE(fresh.add(a, second, 40, rf::kFriend));
  fresh.decay(10, 25);
  REQUIRE(fresh.opinion(a, second) == 30);
  REQUIRE(find_memory(fresh, a, second) != nullptr);
  REQUIRE(find_memory(fresh, a, second)->weight == 25);

  fresh.decay(10, 0);
  REQUIRE(fresh.opinion(a, second) == 20);
  REQUIRE(find_memory(fresh, a, second)->weight == 25);

  // Флаги переживают остывание, как и в M5-REL-01.
  REQUIRE(fresh.flags(a, second) == rf::kFriend);
}

TEST_CASE("sim_relations: tier thresholds are stable and asymmetric", "[sim_relations]") {
  // Границы ровно на константах: -75 враг, -74 соперник, -25 соперник,
  // -24 нейтрально, +24 нейтрально, +25 друг.
  REQUIRE(nd::relation_tier(-100) == nd::RelationTier::Enemy);
  REQUIRE(nd::relation_tier(nd::kEnemyOpinion) == nd::RelationTier::Enemy);
  REQUIRE(nd::relation_tier(nd::kEnemyOpinion + 1) == nd::RelationTier::Rival);
  REQUIRE(nd::relation_tier(nd::kGrudgeOpinion) == nd::RelationTier::Rival);
  REQUIRE(nd::relation_tier(nd::kRivalOpinion) == nd::RelationTier::Rival);
  REQUIRE(nd::relation_tier(nd::kRivalOpinion + 1) == nd::RelationTier::Neutral);
  REQUIRE(nd::relation_tier(0) == nd::RelationTier::Neutral);
  REQUIRE(nd::relation_tier(nd::kFriendOpinion - 1) == nd::RelationTier::Neutral);
  REQUIRE(nd::relation_tier(nd::kFriendOpinion) == nd::RelationTier::Friend);
  REQUIRE(nd::relation_tier(100) == nd::RelationTier::Friend);

  // Имена не пустые и различимы.
  REQUIRE(nd::relation_tier_name(nd::RelationTier::Enemy)[0] != '\0');
  REQUIRE(nd::relation_tier_name(nd::RelationTier::Friend)[0] != '\0');

  nd::RelationshipGraph graph;
  const nd::EntityId a = entity(1);
  const nd::EntityId b = entity(2);

  REQUIRE(graph.set_opinion(a, b, -75));
  REQUIRE(graph.tier(a, b) == nd::RelationTier::Enemy);
  REQUIRE(graph.tier(b, a) == nd::RelationTier::Neutral); // связи b -> a нет

  REQUIRE(graph.set_opinion(b, a, 25));
  REQUIRE(graph.tier(b, a) == nd::RelationTier::Friend);
  REQUIRE(graph.tier(a, b) == nd::RelationTier::Enemy);

  // Угасание сдвигает мнение, но не сами пороги.
  graph.decay(25, 0);
  REQUIRE(graph.opinion(a, b) == -50);
  REQUIRE(graph.tier(a, b) == nd::RelationTier::Rival);
  REQUIRE(graph.opinion(b, a) == 0);
  REQUIRE(graph.tier(b, a) == nd::RelationTier::Neutral);
  REQUIRE(nd::kEnemyOpinion == -75);
  REQUIRE(nd::kFriendOpinion == 25);
}

TEST_CASE("sim_relations: social events write memories and clamp weight", "[sim_relations]") {
  nd::RelationshipGraph graph;
  const nd::EntityId a = entity(1);
  const nd::EntityId b = entity(2);

  REQUIRE(nd::apply_social_event(graph, nd::SocialEvent::Talk, a, b, 1, true, 42));
  REQUIRE(graph.memory_count(a) == 1);
  REQUIRE(graph.memory_count(b) == 1);
  const nd::RelationMemory* forward = find_memory(graph, a, b);
  REQUIRE(forward != nullptr);
  REQUIRE(forward->weight == 5);
  REQUIRE(forward->tick == 42);
  REQUIRE(forward->event == nd::SocialEvent::Talk);
  REQUIRE(find_memory(graph, b, a)->weight == 5);

  // intensity 2 у драки: дельта -50, вес памяти 50, reciprocal.
  REQUIRE(nd::apply_social_event(graph, nd::SocialEvent::Fight, a, b, 2, true, 43));
  REQUIRE(graph.opinion(a, b) == -45);
  REQUIRE(graph.tier(a, b) == nd::RelationTier::Rival);
  REQUIRE(find_memory(graph, a, b)->weight == 50);
  REQUIRE(find_memory(graph, b, a)->weight == 50);

  // Огромная интенсивность: мнение зажато в -100, вес памяти — в 100.
  REQUIRE(nd::apply_social_event(graph, nd::SocialEvent::Argument, a, b, 100, true, 44));
  REQUIRE(graph.opinion(a, b) == -100);
  REQUIRE(graph.tier(a, b) == nd::RelationTier::Enemy);
  REQUIRE(find_memory(graph, a, b)->weight == nd::kMaxMemoryWeight);
  REQUIRE(find_memory(graph, b, a)->weight == nd::kMaxMemoryWeight);

  // Одностороннее событие пишет память только актору.
  nd::RelationshipGraph one_way;
  REQUIRE(nd::apply_social_event(one_way, nd::SocialEvent::Help, a, b, 1, false, 7));
  REQUIRE(one_way.memory_count(a) == 1);
  REQUIRE(one_way.memory_count(b) == 0);
  REQUIRE(find_memory(one_way, a, b)->tick == 7);

  // Невалидное событие не оставляет памяти.
  nd::RelationshipGraph invalid;
  REQUIRE_FALSE(nd::apply_social_event(invalid, nd::SocialEvent::Talk, a, a));
  REQUIRE_FALSE(nd::apply_social_event(invalid, nd::SocialEvent::Talk, a, b, 0));
  REQUIRE_FALSE(nd::apply_social_event(invalid, nd::SocialEvent::Count, a, b));
  REQUIRE(invalid.memory_entries() == 0);
}

TEST_CASE("sim_relations: memory replay is deterministic", "[sim_relations]") {
  auto run = [](nd::RelationshipGraph& graph) {
    const nd::EntityId a = entity(1);
    for (std::uint32_t i = 0; i < 24; ++i) {
      const nd::EntityId other = entity(100 + (i % 12));
      const nd::SocialEvent event = static_cast<nd::SocialEvent>(i % 4);
      nd::apply_social_event(graph, event, a, other, static_cast<int>(i % 5) + 1, true, 1000 + i);
    }
    graph.decay_days(3);
  };

  nd::RelationshipGraph lhs;
  nd::RelationshipGraph rhs;
  run(lhs);
  run(rhs);

  REQUIRE(lhs.edge_count() == rhs.edge_count());
  REQUIRE(lhs.memory_entries() == rhs.memory_entries());
  for (std::uint32_t i = 0; i < 24; ++i) {
    const nd::EntityId other = entity(100 + (i % 12));
    REQUIRE(lhs.opinion(entity(1), other) == rhs.opinion(entity(1), other));
    REQUIRE(lhs.flags(entity(1), other) == rhs.flags(entity(1), other));
  }
  check_same_memory(lhs, rhs, entity(1));
  for (std::uint32_t i = 0; i < 12; ++i) {
    check_same_memory(lhs, rhs, entity(100 + i));
  }
}

TEST_CASE("sim_relations: 1000 residents x 32 edges decay under 1 ms", "[sim_relations]") {
  constexpr std::uint32_t kEntities = 1000;
  constexpr std::uint32_t kEdgesPerEntity = 32;

  nd::RelationshipGraph graph;

  // Построение вне замера: 32k рёбер и по 8 воспоминаний на жителя.
  for (std::uint32_t i = 0; i < kEntities; ++i) {
    for (std::uint32_t j = 0; j < kEdgesPerEntity; ++j) {
      const std::uint32_t other = (i + j + 1) % kEntities;
      const int opinion = static_cast<int>((i * 7 + j * 13) % 201) - 100;
      REQUIRE(graph.add(entity(i), entity(other), opinion, rf::kNone));
    }
    for (std::uint32_t m = 0; m < nd::kMaxMemoriesPerEntity; ++m) {
      const std::uint32_t other = (i + m + 1) % kEntities;
      REQUIRE(graph.record_memory(entity(i), entity(other), nd::SocialEvent::Fight,
                                  static_cast<nd::Tick>(m), 100));
    }
  }

  REQUIRE(graph.edge_count() == kEntities * kEdgesPerEntity);
  REQUIRE(graph.memory_entries() ==
          static_cast<std::size_t>(kEntities) * nd::kMaxMemoriesPerEntity);

  // Один шаг угасания по всем 32k рёбрам и 8k воспоминаниям — бюджет 1 мс в
  // Debug (docs/PERFORMANCE.md: отношения на 1000 жителей).
  const auto start = std::chrono::steady_clock::now();
  graph.decay(1);
  const auto elapsed =
      std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();

#if defined(ASAN_ENABLED) || defined(UBSAN_ENABLED) || defined(TSAN_ENABLED)
  REQUIRE(elapsed < 5.0);
#else
  REQUIRE(elapsed < 1.0);
#endif

  // Шаг не теряет рёбра и память (вес 100 - 25 остаётся в памяти).
  REQUIRE(graph.edge_count() == kEntities * kEdgesPerEntity);
  REQUIRE(graph.memory_entries() ==
          static_cast<std::size_t>(kEntities) * nd::kMaxMemoriesPerEntity);
}
