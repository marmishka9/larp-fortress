// tests/entities/medical/test_medical_perf.cpp — перф-бюджет задачи M7-MED-01.
//
// Зона: tests/entities/medical/** (AGENTS.md §2).
//
// Бюджет из задачи: 1000 тел × 8 ран, один медицинский тик на все тела,
// p95 <= 1.5 мс в Debug. Тела строятся контрактными BodyPart напрямую, wounds
// живут в Health::wounds с заранее выделенной ёмкостью, поэтому тик не
// аллоцирует и не зависит от других зон.
//
// Почему p95: одиночный вызов может попасть на планировщик ОС; p95 по
// 300 замерам (100 тиков × 3 прогона) устойчивее и ловит реальные регрессии.

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "contracts/core.hpp"
#include "contracts/data.hpp"
#include "contracts/entities.hpp"
#include "medical_system.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

constexpr int kWounds = 8;
constexpr std::uint32_t bit(nd::BodyFunction function) noexcept {
  return static_cast<std::uint32_t>(function);
}

nd::BodyPart perf_part(nd::BodyPartId id, nd::BodyPartId parent, float size,
                       std::uint32_t functions, bool vital) {
  nd::BodyPart part;
  part.id = id;
  part.parent = parent;
  part.size = size;
  part.functions = functions;
  part.vital = vital;
  part.tissue_count = 2;
  part.tissues[0].thickness_m = 0.002f;
  part.tissues[1].thickness_m = 0.02f;
  part.tissues[0].integrity = 1.0f;
  part.tissues[1].integrity = 1.0f;
  return part;
}

// Тело на 8 частей с двумя жизненно важными: скан смерти короткий, а модель
// остаётся правдоподобной.
nd::Body perf_body() {
  nd::Body body;
  body.plan = 1;
  body.parts.push_back(perf_part(1, 0, 0.45f, bit(nd::BodyFunction::Circulation), true));
  body.parts.push_back(
      perf_part(2, 1, 0.08f, bit(nd::BodyFunction::Sight) | bit(nd::BodyFunction::Speech), true));
  body.parts.push_back(perf_part(3, 1, 0.07f, bit(nd::BodyFunction::Movement), false));
  body.parts.push_back(perf_part(4, 1, 0.07f, bit(nd::BodyFunction::Movement), false));
  body.parts.push_back(perf_part(5, 1, 0.12f, bit(nd::BodyFunction::Standing), false));
  body.parts.push_back(perf_part(6, 1, 0.12f, bit(nd::BodyFunction::Standing), false));
  body.parts.push_back(perf_part(7, 1, 0.05f, 0, false));
  body.parts.push_back(perf_part(8, 7, 0.05f, 0, false));
  return body;
}

nd::Wound perf_wound(int index) {
  nd::Wound wound;
  wound.type = (index % 2 == 0) ? nd::WoundType::Cut : nd::WoundType::Blunt;
  wound.part = static_cast<nd::BodyPartId>(1 + index % 8);
  wound.depth = 0.01f;
  wound.size = 0.005f;
  wound.bleeding = 0.0002f + 0.0001f * static_cast<float>(index);
  wound.infection = 0.05f;
  wound.pain = 0.3f;
  wound.created_tick = 1;
  wound.tissue_layer = 0;
  wound.nerve_damage = 0.1f;
  return wound;
}

} // namespace

TEST_CASE("medical: 1000 bodies x 8 wounds p95 within budget", "[entities][medical][perf]") {
  constexpr int kBodies = 1000;
  constexpr int kTicks = 100;
  constexpr int kRuns = 3;
  constexpr std::size_t kSamples = static_cast<std::size_t>(kTicks) * kRuns;

  const nd::Body body = perf_body();

  std::vector<nd::Health> healths(static_cast<std::size_t>(kBodies));
  for (nd::Health& health : healths) {
    health.wounds.reserve(kWounds);
    for (int i = 0; i < kWounds; ++i) {
      health.wounds.push_back(perf_wound(i));
    }
  }

  const nd::medical::MedicalSystem system;
  const float dt = 1.0f / static_cast<float>(nd::kBaseTickHz);

  std::array<double, kSamples> samples{};
  std::size_t count = 0;
  for (int run = 0; run < kRuns; ++run) {
    for (int tick = 0; tick < kTicks; ++tick) {
      const auto start = std::chrono::steady_clock::now();
      for (nd::Health& health : healths) {
        system.tick(body, health, dt);
      }
      const auto finish = std::chrono::steady_clock::now();
      samples[count] = std::chrono::duration<double, std::milli>(finish - start).count();
      ++count;
    }
  }
  REQUIRE(count == kSamples);

  std::sort(samples.begin(), samples.end());
  const double p95_ms = samples[kSamples * 95 / 100];
  std::printf("medical perf: 1000 bodies x 8 wounds, p95 = %.3f ms\n", p95_ms);

  // Задача: Debug p95 <= 1.5 мс; Release укладывается с запасом.
  constexpr double kBudgetMs = 1.5;
  CHECK(p95_ms < kBudgetMs);

  // Тик не теряет раны, не списывает кровь (дефолт) и заживляет за 15 секунд.
  for (const nd::Health& health : healths) {
    REQUIRE(health.wounds.size() == static_cast<std::size_t>(kWounds));
    REQUIRE(health.blood == 1.0f);
    REQUIRE(health.wounds[0].size < 0.005f);
  }
}
