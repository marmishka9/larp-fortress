// tests/combat/melee/test_melee_perf.cpp — бюджет M7-MELEE-01.
//
// 1000 дуэлей за раз (дуэль = обмен двумя атаками, 2000 resolve_melee):
// Debug < 2 мс, Release/NDEBUG < 1 мс (docs/PERFORMANCE.md §2: «Бой» —
// ~0,02 мс на участника в секунду; 1000 дуэлей — это 2000 разрешений подряд,
// запас на загруженную машину). Берётся минимум из kRuns прогонов, чтобы не
// флейкать (так же сделано в tests/combat/damage и tests/entities/body).
//
// Сцена: тело из 5 частей, две стороны с ранами в capacity, часть атак
// сознательно вне reach (ранний выход без бросков), остальные — с
// парированием/уклонением. Горячий путь не аллоцирует: wounds резервируются
// до таймера, переполнение заменяет самую слабую рану.

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "body_factory.hpp"
#include "contracts/core.hpp"
#include "contracts/data.hpp"
#include "contracts/entities.hpp"
#include "melee.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

constexpr int kDuels = 1000; // 1000 дуэлей = 2000 атак
constexpr int kRuns = 21;

nd::BodyPlanDef make_plan() {
  nd::BodyPlanDef result;
  result.id = 7;
  result.key = "body:melee_perf";

  auto add_part = [&result](nd::BodyPartId id, nd::BodyPartId parent, float relative_size) {
    nd::BodyPartDef def;
    def.id = id;
    def.parent = parent;
    def.relative_size = relative_size;
    def.has_fast_tissues = true;
    for (float& thickness : def.fast_tissue_thickness_m) {
      thickness = relative_size * 0.01f;
    }
    result.parts.push_back(def);
  };

  add_part(1, 0, 0.45f);
  add_part(2, 1, 0.08f);
  add_part(3, 1, 0.07f);
  add_part(4, 3, 0.03f);
  add_part(5, 1, 0.12f);
  return result;
}

const nd::Body& test_body() {
  static const nd::Body instance = nd::body::build_body(make_plan());
  return instance;
}

nd::combat::MeleeAttack duel_attack(std::uint64_t duel) {
  nd::combat::MeleeAttack attack;
  attack.attacker = static_cast<nd::EntityId>(1);
  attack.defender = static_cast<nd::EntityId>(2);
  attack.weapon_damage = 10.0f;
  attack.reach = 2.0f;
  attack.skill = 0.7f;
  attack.fatigue = static_cast<float>(duel % 5) * 0.1f;
  attack.parry = (duel % 4 == 0) ? 0.4f : 0.0f;
  attack.dodge = (duel % 7 == 0) ? 0.2f : 0.0f;
  return attack;
}

double run_once() {
  const nd::Body& body = test_body();

  nd::Health attacker_health;
  nd::Health defender_health;
  attacker_health.wounds.reserve(64);
  defender_health.wounds.reserve(64);

  const auto start = std::chrono::steady_clock::now();

  for (int i = 0; i < kDuels; ++i) {
    const auto duel = static_cast<std::uint64_t>(i);
    const nd::combat::MeleeAttack attack = duel_attack(duel);
    const std::uint64_t seed = 0x9E3779B97F4A7C15ull + duel * 0x100000001B3ull;

    nd::combat::resolve_melee(attack, 1.0f, &body, defender_health, seed);

    // Ответный удар. Каждая десятая дуэль — вне reach: ранний выход без Rng.
    nd::combat::MeleeAttack reply = attack;
    reply.attacker = attack.defender;
    reply.defender = attack.attacker;
    const float reply_distance = (duel % 10 == 0) ? 3.0f : 1.0f;
    nd::combat::resolve_melee(reply, reply_distance, &body, attacker_health,
                              seed ^ 0xA5A5A5A5A5A5A5A5ull);
  }

  const auto end = std::chrono::steady_clock::now();
  return std::chrono::duration<double, std::milli>(end - start).count();
}

} // namespace

TEST_CASE("combat_melee: 1000 duels stay within budget", "[combat_melee][perf]") {
  std::vector<double> samples;
  samples.reserve(kRuns);
  for (int i = 0; i < kRuns; ++i) {
    samples.push_back(run_once());
  }
  std::sort(samples.begin(), samples.end());

  const double best_ms = samples.front();
  const std::size_t last = samples.size() - 1;
  const double p50_ms = samples[last / 2];
  const std::size_t p95_index = static_cast<std::size_t>(static_cast<double>(last) * 0.95);
  const double p95_ms = samples[p95_index];

  std::printf(
      "[combat_melee] 1000 duels / 2000 attacks (min of %d): %.3f ms (p50 %.3f, p95 %.3f)\n", kRuns,
      best_ms, p50_ms, p95_ms);

#if defined(NDEBUG)
  constexpr double kBudgetMs = 1.0;
#else
  constexpr double kBudgetMs = 2.0;
#endif

  CHECK(best_ms < kBudgetMs);
}
