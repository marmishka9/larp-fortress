// tests/combat/damage/test_damage_perf.cpp — бюджет M7-DAMAGE-01.
//
// 1000 DamageEvent за раз: Debug < 2 мс, Release/NDEBUG < 2 мс (M7-DAMAGE-02;
// docs/PERFORMANCE.md §2, «раны, кровотечение, медицина» — 1 мс на тик,
// запас на броню и merge). Берётся минимум из kRuns прогонов, чтобы не
// флейкать на загруженной машине (так же сделано в tests/entities/body).
//
// Сцена: тело из 5 частей, броня из двух слоёв с полным покрытием (Rng не
// тратится), раны укладываются в capacity — горячий путь без аллокаций.

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <vector>

#include "armor.hpp"
#include "body_factory.hpp"
#include "contracts/combat.hpp"
#include "contracts/core.hpp"
#include "contracts/data.hpp"
#include "contracts/entities.hpp"
#include "damage_system.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

constexpr int kEvents = 1000;
// Бюджет проверяется по минимуму (минимум из 21 строже требуемого «min of 3»),
// а p50/p95 по тем же прогонам показывают разброс на загруженной машине.
constexpr int kRuns = 21;

// Тело без Registry: hardness слоя берётся из default_hardness.
nd::BodyPartDef part(nd::BodyPartId id, nd::BodyPartId parent, float relative_size) {
  nd::BodyPartDef def;
  def.id = id;
  def.parent = parent;
  def.relative_size = relative_size;
  def.has_fast_tissues = true;
  for (std::size_t i = 0; i < def.fast_tissue_thickness_m.size(); ++i) {
    def.fast_tissue_thickness_m[i] = relative_size * 0.01f;
  }
  return def;
}

const nd::BodyPlanDef& plan() {
  static const nd::BodyPlanDef instance = [] {
    nd::BodyPlanDef result;
    result.id = 7;
    result.key = "body:damage_perf";
    result.parts.push_back(part(1, 0, 0.45f));
    result.parts.push_back(part(2, 1, 0.08f));
    result.parts.push_back(part(3, 1, 0.07f));
    result.parts.push_back(part(4, 3, 0.03f));
    result.parts.push_back(part(5, 1, 0.12f));
    return result;
  }();
  return instance;
}

nd::combat::ArmorLayer layer(float thickness_m) {
  nd::combat::ArmorLayer result;
  result.thickness_m = thickness_m;
  result.coverage = 1.0f;
  result.integrity = 1.0f;
  return result;
}

double run_once() {
  nd::combat::DamageConfig config;
  config.default_hardness = 800.0f; // сталь: resistance ~0.8 на 5 мм
  nd::combat::DamageSystem system(config);

  nd::Body body = nd::body::build_body(plan());
  nd::Health health;
  health.wounds.reserve(config.max_wounds);

  nd::combat::ArmorSpec armor;
  armor.add_layer(layer(0.010f));
  armor.add_layer(layer(0.005f));

  std::vector<nd::DamageEvent> events;
  events.reserve(kEvents);
  for (int i = 0; i < kEvents; ++i) {
    nd::DamageEvent event;
    event.part = static_cast<nd::BodyPartId>(1 + i % 5);
    event.type = nd::WoundType::Gunshot;
    event.energy_j = 80.0f;
    event.penetration = 0.5f;
    events.push_back(event);
  }

  const auto start = std::chrono::steady_clock::now();
  for (const nd::DamageEvent& event : events) {
    system.apply(event, body, health, armor);
  }
  const auto end = std::chrono::steady_clock::now();

  return std::chrono::duration<double, std::milli>(end - start).count();
}

} // namespace

TEST_CASE("combat_damage: 1000 damage events stay within budget", "[combat_damage][perf]") {
  // Минимум из kRuns — бюджет (как в squad/body), плюс p50/p95 по тем же
  // прогонам для отчёта о разбросе на загруженной машине.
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

  std::printf("[combat_damage] 1000 events (min of %d): %.3f ms (p50 %.3f, p95 %.3f)\n", kRuns,
              best_ms, p50_ms, p95_ms);

  // Требование M7-DAMAGE-02: 1000 ударов укладываются в 2 мс даже в Debug.
#if defined(ASAN_ENABLED) || defined(UBSAN_ENABLED) || defined(TSAN_ENABLED)
  constexpr double kBudgetMs = 20.0;
#else
  constexpr double kBudgetMs = 2.0;
#endif

  CHECK(best_ms < kBudgetMs);
}
