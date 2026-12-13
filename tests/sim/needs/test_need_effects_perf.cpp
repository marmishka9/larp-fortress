// tests/sim/needs/test_need_effects_perf.cpp — бюджет M5-NEEDS-02
// (зона tests/sim/needs/**).
//
// Сценарий: 1000 жителей, один проход evaluate_need_effects + apply_need_effects
// на каждого. Смесь состояний подобрана так, чтобы ветвились все полосы
// (норма/слабая/сильная/критическая): сценарий ловит патологический горячий
// путь, а не точный бюджет docs/PERFORMANCE.md §2 (потребности/эмоции: 3 мс
// на 1000 жителей).
//
// Порог 0.5 мс на проход 1000 жителей в Debug. p95, а не среднее: разовые
// промахи кеша/планировщика не должны маскировать хвост.

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "contracts/entities.hpp"
#include "contracts/sim.hpp"
#include "need_effects.hpp"
#include "needs.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

TEST_CASE("needs_perf: 1000 residents x 1000 passes within 0.5 ms", "[sim_needs][perf]") {
  constexpr std::size_t kResidents = 1000;
  constexpr std::size_t kPasses = 1000;
  constexpr double kBudgetMsPerPass = 0.5;

  std::vector<nd::Needs> residents(kResidents);
  std::vector<nd::Mood> moods(kResidents);
  std::vector<nd::Health> health(kResidents);

  for (std::size_t i = 0; i < kResidents; ++i) {
    const auto byte = static_cast<std::uint8_t>((i * 37u) % 256u);
    residents[i].hunger = byte;
    residents[i].thirst = static_cast<std::uint8_t>((i * 53u + 11u) % 256u);
    residents[i].sleep = static_cast<std::uint8_t>((i * 71u + 23u) % 256u);
    moods[i].mood = static_cast<std::int16_t>(static_cast<int>(i % 201u) - 100);
    moods[i].stress = static_cast<std::int16_t>((i * 29u) % 101u);
  }

  std::vector<double> samples(kPasses);

  for (std::size_t pass = 0; pass < kPasses; ++pass) {
    const auto start = std::chrono::steady_clock::now();
    for (std::size_t i = 0; i < kResidents; ++i) {
      const nd::NeedEffects effects = nd::evaluate_need_effects(residents[i], moods[i]);
      nd::apply_need_effects(health[i], effects, 1.0f / 20.0f);
    }
    const auto end = std::chrono::steady_clock::now();
    samples[pass] = std::chrono::duration<double, std::milli>(end - start).count();
  }

  // Результат должен быть наблюдаемым, иначе оптимизатор вправе выкинуть цикл.
  std::uint64_t checksum = 0;
  for (std::size_t i = 0; i < kResidents; ++i) {
    checksum += static_cast<std::uint64_t>(health[i].blood * 1000.0f);
    checksum += static_cast<std::uint64_t>(health[i].consciousness * 1000.0f);
  }
  REQUIRE(checksum > 0);

  std::sort(samples.begin(), samples.end());
  const std::size_t p95_index = (kPasses * 95u) / 100u;
  const double p95 = samples[p95_index];
  std::printf("needs_perf: p95=%.4f ms/pass, median=%.4f ms/pass (%zu residents)\n", p95,
              samples[kPasses / 2], kResidents);
  REQUIRE(p95 < kBudgetMsPerPass);
}
