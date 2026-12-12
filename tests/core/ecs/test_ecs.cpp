// tests/core/ecs/test_ecs.cpp — тесты обёртки ECS и горячих пулов (M1-ECS-01).
//
// Зона: tests/core/ecs/** (AGENTS.md §2).
//
// Что проверяем:
//   * 1000 create/destroy без утечек (ASan-friendly: всё живёт на стеке/в пулах,
//     в конце — пусто);
//   * итерация 1000 сущностей < 2 мс (грубый бюджет, берём минимум из прогонов,
//     чтобы не флейкать на загруженной машине);
//   * удаление половины и повторная итерация;
//   * согласованность view/for_each по подмножествам компонентов;
//   * тонкие хелперы emplace/get/try_get/alive и сырое значение EntityId.
//
// Горячие компоненты — прямо из контрактов: nd::Position (Vec3i+Vec2f),
// nd::Needs (8 байт), nd::Mood. EnTT хранит каждый тип компонента плотным
// массивом (sparse set), поэтому view не аллоцирует в цикле.

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <vector>

#include "ecs.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

// Типы компонентов — часть бюджета памяти; фиксируем на компиляции.
static_assert(sizeof(nd::Needs) == 8, "Needs — ровно 8 байт горячего пула");
static_assert(std::is_trivially_copyable_v<nd::Needs>, "Needs копируется пулом");
static_assert(std::is_trivially_copyable_v<nd::Mood>, "Mood копируется пулом");
static_assert(std::is_trivially_copyable_v<nd::Position>, "Position копируется пулом");
static_assert(std::is_same_v<nd::ecs::EntityId, nd::EntityId>,
              "ECS использует контрактный EntityId = entt::entity");

namespace {

// Создаёт `count` сущностей с полным набором горячих компонентов и возвращает
// их дескрипторы в порядке создания.
std::vector<nd::EntityId> fill_hot(nd::ecs::Ecs& ecs, int count) {
  std::vector<nd::EntityId> ids;
  ids.reserve(static_cast<std::size_t>(count));
  for (int i = 0; i < count; ++i) {
    const nd::EntityId entity = ecs.create();

    nd::Position position{};
    position.tile.x = static_cast<std::int16_t>(i & 0x7FFF);
    position.tile.y = static_cast<std::int16_t>((i * 3) & 0x7FFF);
    ecs.emplace<nd::Position>(entity, position);

    nd::Needs needs{};
    needs.hunger = static_cast<std::uint8_t>(i & 0xFF);
    needs.thirst = static_cast<std::uint8_t>((i * 7) & 0xFF);
    ecs.emplace<nd::Needs>(entity, needs);

    nd::Mood mood{};
    mood.stress = static_cast<std::int16_t>(i % 101);
    mood.mood = static_cast<std::int16_t>((i % 201) - 100);
    ecs.emplace<nd::Mood>(entity, mood);

    ids.push_back(entity);
  }
  return ids;
}

} // namespace

TEST_CASE("core_ecs: 1000 create/destroy leaves no live entities", "[core_ecs]") {
  nd::ecs::Ecs ecs;
  std::vector<nd::EntityId> entities;
  entities.reserve(1000);

  for (int i = 0; i < 1000; ++i) {
    const nd::EntityId entity = ecs.create();
    ecs.emplace<nd::Position>(entity, nd::Position{});
    ecs.emplace<nd::Needs>(entity, nd::Needs{});
    ecs.emplace<nd::Mood>(entity, nd::Mood{});
    entities.push_back(entity);
  }

  REQUIRE(ecs.size() == 1000);
  for (const nd::EntityId entity : entities) {
    REQUIRE(ecs.alive(entity));
    REQUIRE(ecs.try_get<nd::Position>(entity) != nullptr);
    REQUIRE(ecs.try_get<nd::Needs>(entity) != nullptr);
    REQUIRE(ecs.try_get<nd::Mood>(entity) != nullptr);
  }

  for (const nd::EntityId entity : entities) {
    ecs.destroy(entity);
  }
  REQUIRE(ecs.size() == 0);
  for (const nd::EntityId entity : entities) {
    REQUIRE_FALSE(ecs.alive(entity));
  }

  // Повторное уничтожение — no-op (идемпотентность destroy).
  ecs.destroy(entities.front());
  REQUIRE(ecs.size() == 0);

  // Пулы переиспользуются: второй цикл создания не должен ломаться/расти.
  for (int i = 0; i < 1000; ++i) {
    const nd::EntityId entity = ecs.create();
    ecs.emplace<nd::Position>(entity, nd::Position{});
  }
  REQUIRE(ecs.size() == 1000);

  ecs.clear();
  REQUIRE(ecs.size() == 0);
  for (const nd::EntityId entity : entities) {
    REQUIRE_FALSE(ecs.alive(entity));
  }
}

TEST_CASE("core_ecs: iterating 1000 entities stays under 2 ms", "[core_ecs]") {
  nd::ecs::Ecs ecs;
  const std::vector<nd::EntityId> ids = fill_hot(ecs, 1000);
  REQUIRE(ids.size() == 1000);

  // Минимум из нескольких прогонов: холодный кеш/шум планировщика не должны
  // превращать грубый бюджет в флейк.
  constexpr int kRuns = 20;
  double best_ms = 1.0e9;
  std::uint64_t sink = 0;

  for (int run = 0; run < kRuns; ++run) {
    const auto start = std::chrono::steady_clock::now();
    std::uint64_t local = 0;
    ecs.for_each<nd::Position, nd::Needs, nd::Mood>(
        [&local](nd::EntityId, nd::Position& position, nd::Needs& needs, nd::Mood& mood) {
          local += static_cast<std::uint64_t>(position.tile.x & 0x7FFF);
          local += static_cast<std::uint64_t>(needs.hunger);
          local += static_cast<std::uint64_t>(mood.mood + 100);
        });
    const auto stop = std::chrono::steady_clock::now();
    const double elapsed_ms = std::chrono::duration<double, std::milli>(stop - start).count();
    if (elapsed_ms < best_ms) {
      best_ms = elapsed_ms;
    }
    sink += local;
  }

  REQUIRE(sink > 0);
  REQUIRE(best_ms < 2.0);
  REQUIRE(ecs.size() == 1000);
}

TEST_CASE("core_ecs: destroying half keeps the rest iterable", "[core_ecs]") {
  nd::ecs::Ecs ecs;
  const std::vector<nd::EntityId> ids = fill_hot(ecs, 1000);
  REQUIRE(ids.size() == 1000);

  // Удаляем чётные индексы: ровно половина.
  for (std::size_t i = 0; i < ids.size(); i += 2) {
    ecs.destroy(ids[i]);
  }
  REQUIRE(ecs.size() == 500);

  for (std::size_t i = 0; i < ids.size(); ++i) {
    if (i % 2 == 0) {
      REQUIRE_FALSE(ecs.alive(ids[i]));
    } else {
      REQUIRE(ecs.alive(ids[i]));
    }
  }

  std::size_t visited = 0;
  ecs.for_each<nd::Needs>([&visited](nd::EntityId, nd::Needs&) { ++visited; });
  REQUIRE(visited == 500);

  // Повторная итерация после удаления стабильна и по полному набору.
  std::size_t revisited = 0;
  ecs.for_each<nd::Position, nd::Needs, nd::Mood>(
      [&revisited](nd::EntityId, nd::Position&, nd::Needs&, nd::Mood&) { ++revisited; });
  REQUIRE(revisited == 500);

  // Досоздаём до 1000 и проверяем восстановление счётчиков.
  for (int i = 0; i < 500; ++i) {
    const nd::EntityId entity = ecs.create();
    ecs.emplace<nd::Needs>(entity, nd::Needs{});
  }
  REQUIRE(ecs.size() == 1000);

  std::size_t full = 0;
  ecs.for_each<nd::Needs>([&full](nd::EntityId, nd::Needs&) { ++full; });
  REQUIRE(full == 1000);
}

TEST_CASE("core_ecs: view and for_each honor component subsets", "[core_ecs]") {
  nd::ecs::Ecs ecs;

  std::vector<nd::EntityId> with_needs;
  std::vector<nd::EntityId> positions_only;
  for (int i = 0; i < 100; ++i) {
    const nd::EntityId entity = ecs.create();
    ecs.emplace<nd::Needs>(entity, nd::Needs{});
    ecs.emplace<nd::Mood>(entity, nd::Mood{});
    with_needs.push_back(entity);
  }
  for (int i = 0; i < 50; ++i) {
    const nd::EntityId entity = ecs.create();
    ecs.emplace<nd::Position>(entity, nd::Position{});
    positions_only.push_back(entity);
  }
  REQUIRE(ecs.size() == 150);

  std::size_t needs_count = 0;
  ecs.for_each<nd::Needs>([&needs_count](nd::EntityId, nd::Needs&) { ++needs_count; });
  REQUIRE(needs_count == 100);

  std::size_t both_count = 0;
  ecs.for_each<nd::Needs, nd::Mood>(
      [&both_count](nd::EntityId, nd::Needs&, nd::Mood&) { ++both_count; });
  REQUIRE(both_count == 100);

  std::size_t position_count = 0;
  ecs.for_each<nd::Position>([&position_count](nd::EntityId, nd::Position&) {
    ++position_count;
  });
  REQUIRE(position_count == 50);

  // Ни одна сущность не имеет Needs и Position одновременно.
  std::size_t disjoint = 0;
  ecs.for_each<nd::Needs, nd::Position>(
      [&disjoint](nd::EntityId, nd::Needs&, nd::Position&) { ++disjoint; });
  REQUIRE(disjoint == 0);

  // Прямой проход по view с мутацией компонента.
  auto mood_view = ecs.view<nd::Mood>();
  mood_view.each([](nd::EntityId, nd::Mood& mood) { mood.mood = 42; });

  int wrong = 0;
  std::size_t mood_count = 0;
  ecs.for_each<nd::Mood>([&wrong, &mood_count](nd::EntityId, nd::Mood& mood) {
    if (mood.mood != 42) {
      ++wrong;
    }
    ++mood_count;
  });
  REQUIRE(mood_count == 100);
  REQUIRE(wrong == 0);

  // get/try_get/alive и registry() работают как ожидается.
  REQUIRE(ecs.get<nd::Mood>(with_needs.front()).mood == 42);
  REQUIRE(ecs.try_get<nd::Position>(with_needs.front()) == nullptr);
  REQUIRE(ecs.try_get<nd::Position>(positions_only.front()) != nullptr);
  // registry() отдаёт живой реестр: пул Needs содержит ровно 100 элементов.
  REQUIRE(ecs.registry().storage<nd::Needs>().size() == 100);

  // Сырое значение дескриптора переживает round-trip.
  const std::uint32_t raw = nd::ecs::entity_value(with_needs.front());
  REQUIRE(nd::ecs::entity_from_value(raw) == with_needs.front());
}
