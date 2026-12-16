// tests/core/ecs/test_views.cpp — view/group-итерации, безопасное удаление и
// оценка архетипов (M1-ECS-02).
//
// Зона: tests/core/ecs/** (AGENTS.md §2).
//
// Что проверяем:
//   * view даёт ровно те же сущности, что ручной фильтр по try_get();
//   * count_matching<>()/estimate_archetype<>() согласованы с размерами пулов:
//     matched <= smallest_pool, сигнатура стабильна и различает паки;
//   * отложенное удаление внутри итерации безопасно: проход видит все 1000
//     сущностей, пулы меняются только на flush_destroyed();
//   * erase_if<>() удаляет совпавшие уже после прохода и не теряет остальных;
//   * owning-группа и for_each_group<>() обходят то же множество, что view;
//   * проход по 1000 сущностям укладывается в 1 мс (Debug, минимум из прогонов).
//
// Горячие компоненты — из контрактов: nd::Position (Vec3i+Vec2f), nd::Needs
// (8 байт), nd::Mood. Порядок view не гарантирован, поэтому множества
// сравниваем сортированными значениями дескрипторов.

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "ecs.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

// Сущности с полным набором горячих компонентов, в порядке создания.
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

std::uint32_t raw(nd::EntityId entity) {
  return nd::ecs::entity_value(entity);
}

// Отсортированный набор сырых значений из view<Components...>.
template <class... Components> std::vector<std::uint32_t> view_values(nd::ecs::Ecs& ecs) {
  std::vector<std::uint32_t> out;
  auto components_view = ecs.view<Components...>();
  out.reserve(ecs.size());
  for (const nd::EntityId entity : components_view) {
    out.push_back(raw(entity));
  }
  std::sort(out.begin(), out.end());
  return out;
}

void sort_values(std::vector<std::uint32_t>& values) {
  std::sort(values.begin(), values.end());
}

bool same_values(const std::vector<std::uint32_t>& lhs, const std::vector<std::uint32_t>& rhs) {
  if (lhs.size() != rhs.size()) {
    return false;
  }
  for (std::size_t i = 0; i < lhs.size(); ++i) {
    if (lhs[i] != rhs[i]) {
      return false;
    }
  }
  return true;
}

} // namespace

TEST_CASE("core_ecs: view yields the same entities as a manual filter", "[core_ecs]") {
  nd::ecs::Ecs ecs;
  std::vector<nd::EntityId> ids;
  ids.reserve(400);
  for (int i = 0; i < 400; ++i) {
    const nd::EntityId entity = ecs.create();
    ids.push_back(entity);
    if (i % 2 == 0) {
      ecs.emplace<nd::Position>(entity, nd::Position{});
    }
    if (i % 3 == 0) {
      ecs.emplace<nd::Needs>(entity, nd::Needs{});
    }
    if (i % 5 == 0) {
      ecs.emplace<nd::Mood>(entity, nd::Mood{});
    }
  }
  REQUIRE(ecs.size() == 400);

  // Ручной фильтр: те же условия, что у view<Position, Needs>.
  std::vector<std::uint32_t> expected;
  for (const nd::EntityId entity : ids) {
    if (ecs.try_get<nd::Position>(entity) != nullptr && ecs.try_get<nd::Needs>(entity) != nullptr) {
      expected.push_back(raw(entity));
    }
  }
  sort_values(expected);
  REQUIRE_FALSE(expected.empty());

  const std::vector<std::uint32_t> from_view = view_values<nd::Position, nd::Needs>(ecs);
  REQUIRE(same_values(from_view, expected));

  // Одиночный view (Position) — тоже как фильтр.
  std::vector<std::uint32_t> position_expected;
  for (const nd::EntityId entity : ids) {
    if (ecs.try_get<nd::Position>(entity) != nullptr) {
      position_expected.push_back(raw(entity));
    }
  }
  sort_values(position_expected);
  const std::vector<std::uint32_t> position_view = view_values<nd::Position>(ecs);
  REQUIRE(same_values(position_view, position_expected));

  // Исключающий набор: Needs и Mood вместе, но без Position. Проверяем через
  // наблюдаемую группу — та же форма entt::exclude, что и у view.
  std::vector<std::uint32_t> no_position_expected;
  for (const nd::EntityId entity : ids) {
    if (ecs.try_get<nd::Needs>(entity) != nullptr && ecs.try_get<nd::Mood>(entity) != nullptr &&
        ecs.try_get<nd::Position>(entity) == nullptr) {
      no_position_expected.push_back(raw(entity));
    }
  }
  sort_values(no_position_expected);
  REQUIRE_FALSE(no_position_expected.empty());

  auto observed = ecs.group<nd::Needs>(entt::get<nd::Mood>, entt::exclude<nd::Position>);
  REQUIRE(observed.size() == no_position_expected.size());
  std::vector<std::uint32_t> from_observed;
  observed.each([&from_observed](nd::EntityId entity, nd::Needs&, nd::Mood&) {
    from_observed.push_back(raw(entity));
  });
  sort_values(from_observed);
  REQUIRE(same_values(from_observed, no_position_expected));
}

TEST_CASE("core_ecs: archetype estimates agree with pool sizes", "[core_ecs]") {
  nd::ecs::Ecs ecs;
  // 1000 пар Position+Needs, 500 только Mood, 200 троек.
  for (int i = 0; i < 1000; ++i) {
    const nd::EntityId entity = ecs.create();
    ecs.emplace<nd::Position>(entity, nd::Position{});
    ecs.emplace<nd::Needs>(entity, nd::Needs{});
  }
  for (int i = 0; i < 500; ++i) {
    const nd::EntityId entity = ecs.create();
    ecs.emplace<nd::Mood>(entity, nd::Mood{});
  }
  for (int i = 0; i < 200; ++i) {
    const nd::EntityId entity = ecs.create();
    ecs.emplace<nd::Position>(entity, nd::Position{});
    ecs.emplace<nd::Needs>(entity, nd::Needs{});
    ecs.emplace<nd::Mood>(entity, nd::Mood{});
  }
  REQUIRE(ecs.size() == 1700);
  REQUIRE(ecs.registry().storage<nd::Position>().size() == 1200);
  REQUIRE(ecs.registry().storage<nd::Needs>().size() == 1200);
  REQUIRE(ecs.registry().storage<nd::Mood>().size() == 700);

  const std::size_t positions = ecs.count_matching<nd::Position>();
  const std::size_t needs = ecs.count_matching<nd::Needs>();
  const std::size_t moods = ecs.count_matching<nd::Mood>();
  REQUIRE(positions == 1200);
  REQUIRE(needs == 1200);
  REQUIRE(moods == 700);

  const std::size_t pairs = ecs.count_matching<nd::Position, nd::Needs>();
  REQUIRE(pairs == 1200);
  const std::size_t triples = ecs.count_matching<nd::Position, nd::Needs, nd::Mood>();
  REQUIRE(triples == 200);

  const nd::ecs::ArchetypeEstimate estimate =
      ecs.estimate_archetype<nd::Position, nd::Needs, nd::Mood>();
  REQUIRE(estimate.matched == 200);
  // Лидирует самый маленький пул (Mood), а не совпадение: оценка — верхняя.
  REQUIRE(estimate.smallest_pool == 700);
  REQUIRE(estimate.matched <= estimate.smallest_pool);

  const std::uint64_t pair_signature = nd::ecs::archetype_signature<nd::Position, nd::Needs>();
  const std::uint64_t triple_signature =
      nd::ecs::archetype_signature<nd::Position, nd::Needs, nd::Mood>();
  REQUIRE(estimate.signature == triple_signature);
  REQUIRE(estimate.signature != pair_signature);
  // Порядок компонентов входит в сигнатуру: пак — упорядоченный список.
  REQUIRE(nd::ecs::archetype_signature<nd::Needs, nd::Position>() != pair_signature);

  // Одиночный пак идёт через точный size(), а не size_hint().
  const nd::ecs::ArchetypeEstimate mood_estimate = ecs.estimate_archetype<nd::Mood>();
  REQUIRE(mood_estimate.matched == 700);
  REQUIRE(mood_estimate.smallest_pool == 700);
}

TEST_CASE("core_ecs: deferred destruction is safe during view iteration", "[core_ecs]") {
  nd::ecs::Ecs ecs;
  const std::vector<nd::EntityId> ids = fill_hot(ecs, 1000);
  REQUIRE(ids.size() == 1000);

  std::size_t visited = 0;
  std::size_t queued = 0;
  ecs.for_each<nd::Needs>([&](nd::EntityId entity, nd::Needs& needs) {
    ++visited;
    if (needs.hunger % 2 == 0) {
      ecs.destroy_deferred(entity);
      ++queued;
    }
  });
  // Проход не прерван и не потерял ни одной сущности: удаления ещё нет.
  REQUIRE(visited == 1000);
  REQUIRE(queued > 0);
  REQUIRE(queued == ecs.pending_destroy());
  REQUIRE(ecs.size() == 1000);
  REQUIRE(ecs.alive(ids.front()));
  REQUIRE(ecs.try_get<nd::Needs>(ids.front()) != nullptr);

  const std::size_t flushed = ecs.flush_destroyed();
  REQUIRE(flushed == queued);
  REQUIRE(ecs.pending_destroy() == 0);
  REQUIRE(ecs.size() == 1000 - queued);

  // Остались ровно сущности с нечётным hunger; счётчик и пулы согласованы.
  std::size_t remaining = 0;
  std::size_t wrong = 0;
  ecs.for_each<nd::Needs>([&](nd::EntityId, nd::Needs& needs) {
    ++remaining;
    if (needs.hunger % 2 == 0) {
      ++wrong;
    }
  });
  REQUIRE(remaining == 1000 - queued);
  REQUIRE(wrong == 0);
  REQUIRE(ecs.registry().storage<nd::Needs>().size() == remaining);

  // Повторный flush — no-op; уже мёртвые дескрипторы не портят счётчик.
  ecs.destroy_deferred(ids.front());
  REQUIRE(ecs.flush_destroyed() == 0);
  REQUIRE(ecs.size() == remaining);

  // clear() сбрасывает и очередь.
  ecs.destroy_deferred(ids.back());
  REQUIRE(ecs.pending_destroy() == 1);
  ecs.clear();
  REQUIRE(ecs.pending_destroy() == 0);
  REQUIRE(ecs.flush_destroyed() == 0);
  REQUIRE(ecs.size() == 0);
}

TEST_CASE("core_ecs: erase_if removes matching entities after the pass", "[core_ecs]") {
  nd::ecs::Ecs ecs;
  const std::vector<nd::EntityId> ids = fill_hot(ecs, 1000);
  REQUIRE(ids.size() == 1000);

  std::vector<char> doomed;
  doomed.reserve(ids.size());
  std::size_t expected_removed = 0;
  for (const nd::EntityId entity : ids) {
    const bool match = ecs.get<nd::Mood>(entity).stress % 2 == 0;
    doomed.push_back(match ? 1 : 0);
    if (match) {
      ++expected_removed;
    }
  }
  REQUIRE(expected_removed > 0);
  REQUIRE(expected_removed < ids.size());

  const std::size_t removed =
      ecs.erase_if<nd::Mood>([](nd::EntityId, nd::Mood& mood) { return mood.stress % 2 == 0; });
  REQUIRE(removed == expected_removed);
  REQUIRE(ecs.size() == 1000 - expected_removed);

  std::size_t alive_wrong = 0;
  for (std::size_t i = 0; i < ids.size(); ++i) {
    const bool expected_alive = doomed[i] == 0;
    if (ecs.alive(ids[i]) != expected_alive) {
      ++alive_wrong;
    }
  }
  REQUIRE(alive_wrong == 0);

  const std::size_t moods_left = ecs.count_matching<nd::Mood>();
  REQUIRE(moods_left == 1000 - expected_removed);
  // Остальные компоненты удалённых сущностей тоже вычищены из пулов.
  REQUIRE(ecs.registry().storage<nd::Position>().size() == 1000 - expected_removed);
  REQUIRE(ecs.registry().storage<nd::Needs>().size() == 1000 - expected_removed);

  // Предикат, который не совпадает ни с чем, ничего не удаляет.
  REQUIRE(ecs.erase_if<nd::Needs>([](nd::EntityId, nd::Needs&) { return false; }) == 0);
  REQUIRE(ecs.size() == 1000 - expected_removed);
}

TEST_CASE("core_ecs: owning group iterates the same set as the view", "[core_ecs]") {
  nd::ecs::Ecs ecs;
  for (int i = 0; i < 600; ++i) {
    const nd::EntityId entity = ecs.create();
    nd::Needs needs{};
    needs.hunger = static_cast<std::uint8_t>(i & 0xFF);
    ecs.emplace<nd::Position>(entity, nd::Position{});
    ecs.emplace<nd::Needs>(entity, needs);
  }
  // 400 сущностей только с Position: в owning-группу они не попадают.
  for (int i = 0; i < 400; ++i) {
    const nd::EntityId entity = ecs.create();
    ecs.emplace<nd::Position>(entity, nd::Position{});
  }
  REQUIRE(ecs.size() == 1000);

  auto group = ecs.group<nd::Position, nd::Needs>();
  REQUIRE(group.size() == 600);

  std::vector<std::uint32_t> from_group;
  std::uint64_t hunger_sum = 0;
  std::size_t visited = 0;
  group.each([&](nd::EntityId entity, nd::Position&, nd::Needs& needs) {
    from_group.push_back(raw(entity));
    hunger_sum += needs.hunger;
    ++visited;
  });
  REQUIRE(visited == 600);
  sort_values(from_group);

  const std::vector<std::uint32_t> from_view = view_values<nd::Position, nd::Needs>(ecs);
  REQUIRE(same_values(from_group, from_view));
  REQUIRE(hunger_sum > 0);

  // Хелпер создаёт/переиспользует ту же группу и видит те же 600.
  std::size_t via_helper = 0;
  ecs.for_each_group<nd::Position, nd::Needs>(
      [&via_helper](nd::EntityId, nd::Position&, nd::Needs&) { ++via_helper; });
  REQUIRE(via_helper == 600);

  // Частичная группа: owned Position, наблюдаемый Needs — тоже 600. Отдельный
  // реестр: одними и теми же пулами не могут владеть две owning-группы.
  nd::ecs::Ecs partial_ecs;
  for (int i = 0; i < 600; ++i) {
    const nd::EntityId entity = partial_ecs.create();
    partial_ecs.emplace<nd::Position>(entity, nd::Position{});
    partial_ecs.emplace<nd::Needs>(entity, nd::Needs{});
  }
  for (int i = 0; i < 400; ++i) {
    partial_ecs.emplace<nd::Position>(partial_ecs.create(), nd::Position{});
  }
  auto partial = partial_ecs.group<nd::Position>(entt::get<nd::Needs>);
  REQUIRE(partial.size() == 600);

  // Отложенное удаление работает и для группы: проход не ломается.
  std::size_t queued = 0;
  group.each([&](nd::EntityId entity, nd::Position&, nd::Needs&) {
    ecs.destroy_deferred(entity);
    ++queued;
  });
  REQUIRE(queued == 600);
  REQUIRE(ecs.size() == 1000);
  REQUIRE(ecs.flush_destroyed() == 600);
  REQUIRE(ecs.size() == 400);
  REQUIRE(group.size() == 0);
  REQUIRE(ecs.count_matching<nd::Position>() == 400);
}

TEST_CASE("core_ecs: 1000-entity view pass stays under 1 ms", "[core_ecs]") {
  nd::ecs::Ecs ecs;
  const std::vector<nd::EntityId> ids = fill_hot(ecs, 1000);
  REQUIRE(ids.size() == 1000);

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
#if defined(ASAN_ENABLED) || defined(UBSAN_ENABLED) || defined(TSAN_ENABLED)
  REQUIRE(best_ms < 5.0);
#else
  REQUIRE(best_ms < 1.0);
#endif
  REQUIRE(ecs.size() == 1000);

  // Оценка архетипа — тоже один проход по 1000 сущностям, держим в том же
  // бюджете (минимум из прогонов).
  double best_estimate_ms = 1.0e9;
  for (int run = 0; run < kRuns; ++run) {
    const auto start = std::chrono::steady_clock::now();
    const nd::ecs::ArchetypeEstimate estimate =
        ecs.estimate_archetype<nd::Position, nd::Needs, nd::Mood>();
    const auto stop = std::chrono::steady_clock::now();
    const double elapsed_ms = std::chrono::duration<double, std::milli>(stop - start).count();
    if (elapsed_ms < best_estimate_ms) {
      best_estimate_ms = elapsed_ms;
    }
    REQUIRE(estimate.matched == 1000);
  }
  REQUIRE(best_estimate_ms < 1.0);
}
