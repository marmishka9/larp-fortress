// tests/combat/squad/test_squad_perf.cpp — бюджет M7-SQUAD-01/02.
//
// 100 отрядов по 10 человек, 100 тиков 20 Гц. Debug: < 20 мс на 100 тиков
// (< 0.2 мс на тик), Release/NDEBUG: < 4 мс (docs/PERFORMANCE.md §2, бой до
// 300 участников). Сценарий использует Attack: M7-SQUAD-02 пересчитывает
// target_pos к позиции цели каждый тик, поэтому бюджет проверяет и этот путь.
// Тест использует только публичный интерфейс зоны и не зависит от рендера.

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "squad.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

nd::EntityId entity(std::uint32_t value) {
  return static_cast<nd::EntityId>(value);
}

nd::Vec3i tile(int x, int y = 0, int z = 0) {
  return nd::Vec3i{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                   static_cast<std::int16_t>(z)};
}

} // namespace

TEST_CASE("combat_squad: 100 squads x 100 ticks stay within budget", "[combat_squad][perf]") {
  nd::SquadSystem system;

  std::vector<nd::EnemyContact> enemies;
  enemies.reserve(16);
  for (std::uint32_t e = 0; e < 16; ++e) {
    enemies.push_back(nd::EnemyContact{entity(50000U + e), tile(static_cast<int>(e) * 3, 40, 0)});
  }
  system.set_enemies(enemies);

  constexpr int kSquads = 100;
  constexpr int kMembers = 10;

  for (int s = 0; s < kSquads; ++s) {
    const nd::SquadId id = system.create_squad(static_cast<nd::SquadFormation>(s % 5));
    REQUIRE(id != nd::kInvalidSquad);
    for (int i = 0; i < kMembers; ++i) {
      const nd::EntityId member = entity(1000U + static_cast<std::uint32_t>(s * kMembers + i));
      REQUIRE(system.add_member(id, member, static_cast<nd::SquadRole>(i % 5)));
      REQUIRE(system.set_member_position(id, member, tile(s % 10, s / 10, 0)));
    }
    REQUIRE(system.set_order(id, nd::SquadOrder::Attack, tile(10 + s % 10, 10 + s / 10, 0)));
  }

  const auto start = std::chrono::steady_clock::now();
  for (int tick = 0; tick < 100; ++tick) {
    system.tick();
  }
  const auto end = std::chrono::steady_clock::now();
  const double elapsed_ms = std::chrono::duration<double, std::milli>(end - start).count();

  std::printf("[combat_squad] 100 squads x 100 ticks: %.3f ms (tick_count=%llu)\n", elapsed_ms,
              static_cast<unsigned long long>(system.tick_count()));

#if defined(ASAN_ENABLED) || defined(UBSAN_ENABLED) || defined(TSAN_ENABLED)
  // Санитайзеры замедляют код в разы: бюджет проверяется в обычной сборке.
  constexpr double kBudgetMs = 100.0;
#elif defined(NDEBUG)
  constexpr double kBudgetMs = 4.0;
#else
  constexpr double kBudgetMs = 20.0;
#endif

  CHECK(system.tick_count() == 100);
  CHECK(elapsed_ms < kBudgetMs);
}
