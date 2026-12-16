// tests/sim/relations/test_social_tick.cpp — тесты задачи M30-REL-02
// (зона tests/sim/relations/**).
//
// Покрытие:
//   * направленный apply_social_event(a, b, event, intensity): знак события,
//     масштабирование интенсивностью, кламп мнения -100..100, создание ребра
//     при отсутствии и запись памяти;
//   * нулевая/отрицательная интенсивность и невалидные аргументы — no-op;
//   * tick_decay: слабая и старая память забывается, сильная переживает;
//     мнение тянется к 0 малой скоростью, флаги снимаются по порогам;
//   * детерминизм: одинаковый сценарий даёт одинаковые мнения, флаги и память;
//   * масштаб: 100k социальных событий < 20 мс в Debug.

#include <chrono>
#include <cstddef>
#include <cstdint>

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

int apply_delta(nd::RelationshipGraph& graph, nd::EntityId a, nd::EntityId b, nd::SocialEvent event,
                int intensity) {
  return nd::apply_social_event(graph, a, b, event, intensity).opinion_delta;
}

} // namespace

TEST_CASE("sim_relations: M30 social event applies sign, intensity and clamp", "[sim_relations]") {
  nd::RelationshipGraph graph;
  const nd::EntityId a = entity(1);
  const nd::EntityId b = entity(2);

  REQUIRE_FALSE(graph.has(a, b));
  const nd::SocialEffect talk = nd::apply_social_event(graph, a, b, nd::SocialEvent::Talk, 1);
  REQUIRE(talk.opinion_delta > 0);
  REQUIRE(talk.clear_flags == rf::kNone);
  REQUIRE(graph.has(a, b));
  REQUIRE_FALSE(graph.has(b, a)); // новый API направленный
  REQUIRE(graph.opinion(a, b) == 5);
  REQUIRE(graph.edge_count() == 1);
  REQUIRE(graph.degree(a) == 1);
  REQUIRE(graph.degree(b) == 0);
  REQUIRE(graph.memory_count(a) == 1);
  REQUIRE(find_memory(graph, a, b) != nullptr);
  REQUIRE(graph.tier(a, b) == nd::RelationTier::Neutral);

  // Помощь сильнее разговора; intensity x4 перешагивает порог дружбы.
  const nd::SocialEffect help = nd::apply_social_event(graph, a, b, nd::SocialEvent::Help, 4);
  REQUIRE(help.opinion_delta == 40);
  REQUIRE(graph.opinion(a, b) == 45);
  REQUIRE(graph.tier(a, b) == nd::RelationTier::Friend);
  REQUIRE(nd::has_relation_flag(graph.flags(a, b), rf::kFriend));

  // Спор понижает мнение; intensity x2 даёт -20.
  const nd::SocialEffect argument =
      nd::apply_social_event(graph, a, b, nd::SocialEvent::Argument, 2);
  REQUIRE(argument.opinion_delta == -20);
  REQUIRE(graph.opinion(a, b) == 25);
  REQUIRE(graph.tier(a, b) == nd::RelationTier::Friend);

  // Драка снимает friend и уводит мнение в ноль.
  const nd::SocialEffect fight = nd::apply_social_event(graph, a, b, nd::SocialEvent::Fight, 1);
  REQUIRE(fight.opinion_delta == -25);
  REQUIRE(fight.clear_flags == rf::kFriend);
  REQUIRE(graph.opinion(a, b) == 0);
  REQUIRE_FALSE(nd::has_relation_flag(graph.flags(a, b), rf::kFriend));

  // Сильная драка упирается в нижний кламп и ставит rival/grudge.
  REQUIRE(apply_delta(graph, a, b, nd::SocialEvent::Fight, 10) < 0);
  REQUIRE(graph.opinion(a, b) == -100);
  REQUIRE(graph.tier(a, b) == nd::RelationTier::Enemy);
  REQUIRE(nd::has_relation_flag(graph.flags(a, b), rf::kRival));
  REQUIRE(nd::has_relation_flag(graph.flags(a, b), rf::kGrudge));

  // Огромная интенсивность клампится к 100 шагам и не переполняет int.
  REQUIRE(apply_delta(graph, a, b, nd::SocialEvent::Argument, 1000000) < 0);
  REQUIRE(graph.opinion(a, b) == -100);

  // Повторные события обновляют одну запись памяти, а не плодят новые.
  REQUIRE(graph.memory_count(a) == 1);
  REQUIRE(graph.degree(a) == 1);
  REQUIRE(graph.edge_count() == 1);
}

TEST_CASE("sim_relations: M30 zero intensity leaves graph untouched", "[sim_relations]") {
  nd::RelationshipGraph graph;
  const nd::EntityId a = entity(1);
  const nd::EntityId b = entity(2);

  REQUIRE(apply_delta(graph, a, b, nd::SocialEvent::Talk, 0) == 0);
  REQUIRE(apply_delta(graph, a, b, nd::SocialEvent::Talk, -7) == 0);
  REQUIRE(apply_delta(graph, a, a, nd::SocialEvent::Talk, 3) == 0);
  REQUIRE(apply_delta(graph, nd::kNoEntity, b, nd::SocialEvent::Talk, 3) == 0);
  REQUIRE(apply_delta(graph, a, nd::kNoEntity, nd::SocialEvent::Talk, 3) == 0);
  REQUIRE(apply_delta(graph, a, b, nd::SocialEvent::Count, 3) == 0);

  REQUIRE(graph.edge_count() == 0);
  REQUIRE(graph.entity_count() == 0);
  REQUIRE(graph.memory_entries() == 0);
}

TEST_CASE("sim_relations: M30 tick_decay forgets weak old memories", "[sim_relations]") {
  nd::RelationshipGraph graph;
  const nd::EntityId a = entity(1);
  const nd::EntityId strong = entity(2);
  const nd::EntityId weak = entity(3);

  // Сильная помощь (вес 100) и слабый разговор (вес 5) в одну и ту же память.
  REQUIRE(apply_delta(graph, a, strong, nd::SocialEvent::Help, 10) == 100);
  REQUIRE(apply_delta(graph, a, weak, nd::SocialEvent::Talk, 1) == 5);
  REQUIRE(graph.memory_count(a) == 2);
  REQUIRE(find_memory(graph, a, strong) != nullptr);
  REQUIRE(find_memory(graph, a, strong)->weight == nd::kMaxMemoryWeight);
  REQUIRE(find_memory(graph, a, weak) != nullptr);

  // now=1000, forget_after=100: обе записи старые (tick=0), но слабая уходит,
  // сильная остаётся с весом 99.
  nd::tick_decay(graph, 1000, 100);

  REQUIRE(graph.memory_count(a) == 1);
  REQUIRE(find_memory(graph, a, weak) == nullptr);
  REQUIRE(find_memory(graph, a, strong) != nullptr);
  REQUIRE(find_memory(graph, a, strong)->weight == nd::kMaxMemoryWeight - nd::kTickMemoryDecay);
  REQUIRE(graph.opinion(a, strong) == 99);
  REQUIRE(graph.opinion(a, weak) == 4);
  REQUIRE(graph.tier(a, strong) == nd::RelationTier::Friend);

  // Свежая память не забывается, даже если она слабая.
  nd::RelationshipGraph fresh;
  REQUIRE(apply_delta(fresh, a, weak, nd::SocialEvent::Talk, 1) == 5);
  nd::tick_decay(fresh, 10, 100);
  REQUIRE(fresh.memory_count(a) == 1);
  const nd::RelationMemory* memory = find_memory(fresh, a, weak);
  REQUIRE(memory != nullptr);
  REQUIRE(memory->weight == 5 - nd::kTickMemoryDecay);
}

TEST_CASE("sim_relations: M30 tick_decay lowers flags by opinion thresholds", "[sim_relations]") {
  nd::RelationshipGraph graph;
  const nd::EntityId a = entity(1);
  const nd::EntityId friend_id = entity(2);
  const nd::EntityId rival_id = entity(3);
  const nd::EntityId grudge_id = entity(4);

  REQUIRE(graph.add(a, friend_id, 30, rf::kFriend));
  REQUIRE(graph.add(a, rival_id, -30, rf::kRival));
  REQUIRE(graph.add(a, grudge_id, -60, static_cast<std::uint8_t>(rf::kRival | rf::kGrudge)));

  nd::tick_decay(graph, 0, 100);
  REQUIRE(graph.opinion(a, friend_id) == 29);
  REQUIRE(nd::has_relation_flag(graph.flags(a, friend_id), rf::kFriend));
  REQUIRE(graph.opinion(a, rival_id) == -29);
  REQUIRE(nd::has_relation_flag(graph.flags(a, rival_id), rf::kRival));
  REQUIRE(graph.opinion(a, grudge_id) == -59);
  REQUIRE(nd::has_relation_flag(graph.flags(a, grudge_id), rf::kGrudge));

  // 6 тиков: friend 24 (< +25) и rival -24 (> -25) снимаются, grudge ещё держится.
  for (int i = 0; i < 5; ++i) {
    nd::tick_decay(graph, 0, 100);
  }
  REQUIRE(graph.opinion(a, friend_id) == 24);
  REQUIRE_FALSE(nd::has_relation_flag(graph.flags(a, friend_id), rf::kFriend));
  REQUIRE(graph.tier(a, friend_id) == nd::RelationTier::Neutral);
  REQUIRE(graph.opinion(a, rival_id) == -24);
  REQUIRE_FALSE(nd::has_relation_flag(graph.flags(a, rival_id), rf::kRival));
  REQUIRE(graph.opinion(a, grudge_id) == -54);
  REQUIRE(nd::has_relation_flag(graph.flags(a, grudge_id), rf::kGrudge));

  // Ещё 5 тиков: grudge -49 (> -50) снимается, rival остаётся.
  for (int i = 0; i < 5; ++i) {
    nd::tick_decay(graph, 0, 100);
  }
  REQUIRE(graph.opinion(a, grudge_id) == -49);
  REQUIRE_FALSE(nd::has_relation_flag(graph.flags(a, grudge_id), rf::kGrudge));
  REQUIRE(nd::has_relation_flag(graph.flags(a, grudge_id), rf::kRival));

  // Рёбра не удаляются: старение касается мнения, флагов и памяти.
  REQUIRE(graph.degree(a) == 3);
  REQUIRE(graph.edge_count() == 3);
}

TEST_CASE("sim_relations: M30 tick_decay is deterministic", "[sim_relations]") {
  auto run = [](nd::RelationshipGraph& graph) {
    const nd::EntityId a = entity(1);
    for (std::uint32_t i = 0; i < 16; ++i) {
      const nd::EntityId other = entity(100 + (i % 8));
      const nd::SocialEvent event = static_cast<nd::SocialEvent>(i % 4);
      nd::apply_social_event(graph, a, other, event, static_cast<int>(i % 5) + 1);
    }
    nd::tick_decay(graph, 500, 50);
    nd::tick_decay(graph, 501, 50);
  };

  nd::RelationshipGraph lhs;
  nd::RelationshipGraph rhs;
  run(lhs);
  run(rhs);

  REQUIRE(lhs.edge_count() == rhs.edge_count());
  REQUIRE(lhs.memory_entries() == rhs.memory_entries());
  for (std::uint32_t i = 0; i < 8; ++i) {
    const nd::EntityId other = entity(100 + i);
    REQUIRE(lhs.opinion(entity(1), other) == rhs.opinion(entity(1), other));
    REQUIRE(lhs.flags(entity(1), other) == rhs.flags(entity(1), other));
  }

  const std::size_t count = lhs.memory_count(entity(1));
  REQUIRE(count == rhs.memory_count(entity(1)));
  const nd::RelationMemory* l = lhs.memories(entity(1));
  const nd::RelationMemory* r = rhs.memories(entity(1));
  REQUIRE((l == nullptr) == (r == nullptr));
  for (std::size_t i = 0; i < count; ++i) {
    REQUIRE(l[i].other == r[i].other);
    REQUIRE(l[i].weight == r[i].weight);
    REQUIRE(l[i].tick == r[i].tick);
    REQUIRE(l[i].event == r[i].event);
  }
}

TEST_CASE("sim_relations: M30 100k social events under 20 ms in Debug", "[sim_relations]") {
  constexpr std::uint32_t kActors = 16;
  constexpr std::uint32_t kTargets = 4;
  constexpr std::uint32_t kEvents = 100000;

  nd::RelationshipGraph graph;
  const auto start = std::chrono::steady_clock::now();
  for (std::uint32_t i = 0; i < kEvents; ++i) {
    const nd::EntityId actor = entity(i % kActors);
    const nd::EntityId target = entity(1000 + ((i / kActors) % kTargets));
    const nd::SocialEvent event = static_cast<nd::SocialEvent>(i % 4);
    nd::apply_social_event(graph, actor, target, event, static_cast<int>(i % 5) + 1);
  }
  const auto elapsed =
      std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();

#if defined(ASAN_ENABLED) || defined(UBSAN_ENABLED) || defined(TSAN_ENABLED)
  REQUIRE(elapsed < 100.0);
#else
  REQUIRE(elapsed < 20.0);
#endif

  REQUIRE(graph.edge_count() == static_cast<std::size_t>(kActors) * kTargets);
  REQUIRE(graph.degree(entity(0)) == kTargets);
  REQUIRE(graph.memory_count(entity(0)) == kTargets);
}
