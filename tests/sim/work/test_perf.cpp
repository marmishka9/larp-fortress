// tests/sim/work/test_perf.cpp — бюджеты M4-WORK-01 и M41-WORK-02.
//
// Сценарий 1: 100 жителей × 100 тиков на WorkSystem. Работы — 100 копаний по
// одному work-юниту; жители стоят на своих целях. Тест ловит патологический
// горячий путь (линейный поиск в раздаче/завершении), а не точную стоимость
// реального AI. p95, а не среднее: разовые промахи кеша не должны маскировать
// хвост.
//
// Сценарий 2 (M41-WORK-02): 1000 работ × 1000 воркеров. Каждый тик раздаёт
// 1000 работ и/или завершает их; JobId/EntityId ищутся через IdIndex за O(1).
// Линейный поиск на таком масштабе давал бы ~1M сравнений за тик.
//
// Бюджет docs/PERFORMANCE.md §2 для «AI и выбор работ» — 4 мс на 0,5 Гц.
// Здесь строже по частоте (каждый вызов tick) и мягче по времени:
//   * сценарий 1: Debug 10 мс/тик (неоптимизированные векторы и проверки),
//     Release 3 мс/тик;
//   * сценарий 2: Debug 5 мс/тик, Release 3 мс/тик (acceptance M41-WORK-02).
// «Без утечек» проверяется по инвариантам: после всех тиков нет живых работ,
// все работы завершены, система разрушается через RAII без ручного free.

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "haul_system.hpp"
#include "stockpile.hpp"
#include "work_system.hpp"

namespace {
constexpr const char* kBuildConfig =
#if defined(NDEBUG)
    "Release(NDEBUG)";
#else
    "Debug";
#endif
} // namespace

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

using nd::EntityId;
using nd::Vec3i;

Vec3i tile(int x, int y = 0, int z = 0) {
  return Vec3i{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
               static_cast<std::int16_t>(z)};
}

EntityId worker(std::uint32_t id) {
  return static_cast<EntityId>(id);
}

} // namespace

TEST_CASE("sim_work: 100 residents x 100 ticks within budget and without leaks",
          "[sim_work][perf]") {
  constexpr std::size_t kResidents = 100;
  constexpr std::size_t kTicks = 100;
#if defined(NDEBUG)
  constexpr double kBudgetMsPerTick = 3.0;
#else
  constexpr double kBudgetMsPerTick = 10.0;
#endif

  nd::World world;
  world.size = tile(16, 16, 4);
  world.at(tile(0, 0, 0)).type = nd::work::kTileTypeEmpty;

  nd::JobBoard board;
  nd::work::WorkSystem system(world, board);

  std::vector<Vec3i> targets;
  targets.reserve(kResidents);
  for (std::size_t i = 0; i < kResidents; ++i) {
    const int x = static_cast<int>(i % 10);
    const int y = static_cast<int>(i / 10);
    const Vec3i target = tile(x, y, 0);
    world.at(target).type = nd::work::kTileTypeFloor;
    targets.push_back(target);
    REQUIRE(system.add_worker(worker(static_cast<std::uint32_t>(i + 1)), target));
  }
  for (const Vec3i& target : targets) {
    REQUIRE(system.add_dig(target, 3, 1) != 0);
  }

  std::vector<double> samples(kTicks);
  for (std::size_t tick = 0; tick < kTicks; ++tick) {
    const auto start = std::chrono::steady_clock::now();
    system.tick();
    const auto end = std::chrono::steady_clock::now();
    samples[tick] = std::chrono::duration<double, std::milli>(end - start).count();
  }

  REQUIRE(system.completed_count() == kResidents);
  REQUIRE(system.job_count() == 0);
  REQUIRE(system.worker_count() == kResidents);

  std::sort(samples.begin(), samples.end());
  const std::size_t p95_index = (kTicks * 95u) / 100u;
  const double p95 = samples[p95_index];
  std::printf("sim_work perf: p95=%.3f ms/tick, median=%.3f ms/tick (%zu residents, config=%s)\n",
              p95, samples[kTicks / 2], kResidents, kBuildConfig);
  REQUIRE(p95 < kBudgetMsPerTick);
}

TEST_CASE("sim_work: 1000 jobs x 1000 workers stay indexed and within budget", "[sim_work][perf]") {
  constexpr std::size_t kWorkers = 1000;
  constexpr std::size_t kWaves = 32;
  constexpr std::size_t kTicks = kWaves * 2;
#if defined(NDEBUG)
  constexpr double kBudgetMsPerTick = 3.0;
#else
  constexpr double kBudgetMsPerTick = 5.0;
#endif

  nd::World world;
  world.size = tile(52, 22, 2);
  world.at(tile(0, 0, 0)).type = nd::work::kTileTypeEmpty;

  nd::JobBoard board;
  nd::work::WorkSystem system(world, board);

  std::vector<Vec3i> targets;
  targets.reserve(kWorkers);
  for (std::size_t i = 0; i < kWorkers; ++i) {
    const int x = static_cast<int>(i % 50);
    const int y = static_cast<int>(i / 50);
    const Vec3i target = tile(x, y, 0);
    world.at(target).type = nd::work::kTileTypeFloor;
    targets.push_back(target);
    REQUIRE(system.add_worker(worker(static_cast<std::uint32_t>(i + 1)), target));
  }

  // Каждая волна: 1000 новых работ, один тик на раздачу и один на завершение.
  // Все тики «горячие» — p95 не размывается простоями.
  std::vector<double> samples;
  samples.reserve(kTicks);
  for (std::size_t wave = 0; wave < kWaves; ++wave) {
    for (const Vec3i& target : targets) {
      world.at(target).type = nd::work::kTileTypeFloor;
      REQUIRE(system.add_dig(target, 3, 1) != 0);
    }
    REQUIRE(system.job_count() == kWorkers);
    for (int step = 0; step < 2; ++step) {
      const auto start = std::chrono::steady_clock::now();
      system.tick();
      const auto end = std::chrono::steady_clock::now();
      samples.push_back(std::chrono::duration<double, std::milli>(end - start).count());
    }
    REQUIRE(system.job_count() == 0);
  }

  REQUIRE(system.completed_count() == kWaves * kWorkers);
  REQUIRE(system.worker_count() == kWorkers);

  std::sort(samples.begin(), samples.end());
  const std::size_t p95_index = (samples.size() * 95u) / 100u;
  const double p95 = samples[p95_index];
  std::printf("sim_work scale perf: p95=%.3f ms/tick, median=%.3f ms/tick (%zu jobs x %zu "
              "workers, config=%s)\n",
              p95, samples[samples.size() / 2], kWorkers, kWorkers, kBuildConfig);
  REQUIRE(p95 < kBudgetMsPerTick);
}

TEST_CASE("sim_work: designating 512 tiles with 10k live jobs stays within budget",
          "[sim_work][perf]") {
  // M46-WORK-01: дубликат (kind,target) ищется через detail::TargetIndex за
  // O(1). Линейный скан по всем назначениям на 10k живых работ давал ~10k
  // сравнений на один клик разметки (прямоугольник 512 тайлов — 5M сравнений),
  // это плавно уходит в многомиллисекундный подлаг UI. Бюджет — на один
  // вызов add_dig при 10k уже живых назначениях.
  constexpr std::size_t kLive = 10000;
  constexpr std::size_t kAdds = 512;
#if defined(NDEBUG)
  constexpr double kBudgetMsPerCall = 0.05;
#else
  constexpr double kBudgetMsPerCall = 0.15;
#endif

  nd::World world;
  world.size = tile(128, 88, 1);
  world.at(tile(0, 0, 0)).type = nd::work::kTileTypeEmpty;

  nd::JobBoard board;
  nd::work::WorkSystem system(world, board);

  const auto to_tile = [](std::size_t index) {
    return tile(static_cast<int>(index % 128), static_cast<int>(index / 128), 0);
  };
  for (std::size_t i = 0; i < kLive; ++i) {
    const Vec3i target = to_tile(i);
    world.at(target).type = nd::work::kTileTypeFloor;
    REQUIRE(system.add_dig(target, 3, 1) != 0);
  }
  REQUIRE(system.job_count() == kLive);

  std::vector<double> samples;
  samples.reserve(kAdds);
  nd::JobId first_id = 0;
  for (std::size_t i = 0; i < kAdds; ++i) {
    const Vec3i target = to_tile(kLive + i);
    world.at(target).type = nd::work::kTileTypeFloor;
    const auto start = std::chrono::steady_clock::now();
    const nd::JobId id = system.add_dig(target, 3, 1);
    const auto end = std::chrono::steady_clock::now();
    REQUIRE(id != 0);
    if (i == 0) {
      first_id = id;
    }
    samples.push_back(std::chrono::duration<double, std::milli>(end - start).count());
  }
  REQUIRE(first_id != 0);
  REQUIRE(system.job_count() == kLive + kAdds);

  // Повторная разметка уже размеченного тайла тоже O(1) и возвращает тот же id,
  // а не только совпадает с designation_at (M47-WORK-FOLLOWUP).
  const Vec3i existing = to_tile(kLive);
  const nd::JobId repeated = system.add_dig(existing, 3, 1);
  REQUIRE(repeated != 0);
  REQUIRE(repeated == first_id);
  REQUIRE(repeated == system.designation_at(nd::work::DesignationKind::Dig, existing));
  REQUIRE(system.job_count() == kLive + kAdds);

  std::sort(samples.begin(), samples.end());
  const std::size_t p95_index = (samples.size() * 95u) / 100u;
  const double p95 = samples[p95_index];
  std::printf("sim_work designate perf: p95=%.4f ms/add, median=%.4f ms/add (%zu live jobs, "
              "%zu adds, config=%s)\n",
              p95, samples[samples.size() / 2], kLive, kAdds, kBuildConfig);
  REQUIRE(p95 < kBudgetMsPerCall);
}

TEST_CASE("sim_work: 512 haul trips x 512 workers stay indexed and within budget",
          "[sim_work][perf]") {
  // M46-WORK-01: HaulSystem ищет JobId/EntityId через detail::IdIndex. До этого
  // tick() был O(N·M): на 512×512 это ~260k сравнений дважды за тик только на
  // поиск, и это прямо нарушало docs/PERFORMANCE.md §10 (O(n²)/линейный поиск
  // в горячем пути). Бюджет — тот же порядок, что у сценариев WorkSystem.
  constexpr std::size_t kTrips = 512;
  constexpr std::size_t kTicks = 12;
#if defined(NDEBUG)
  constexpr double kBudgetMsPerTick = 3.0;
#else
  constexpr double kBudgetMsPerTick = 6.0;
#endif

  nd::World world;
  world.size = tile(8, 8, 4);
  world.at(tile(0, 0, 0)).type = nd::work::kTileTypeEmpty;

  nd::work::Stockpile source(tile(1, 1, 0));
  nd::work::Stockpile dest(tile(4, 1, 0));
  nd::ItemStack stack;
  stack.def = 10;
  stack.count = 255;
  REQUIRE(source.add(stack));
  REQUIRE(source.add(stack));
  stack.count = 2;
  REQUIRE(source.add(stack));
  REQUIRE(source.count_of(10) == kTrips);

  nd::JobBoard board;
  nd::work::HaulSystem haul(world, board);
  for (std::size_t i = 0; i < kTrips; ++i) {
    REQUIRE(haul.add_worker(worker(static_cast<std::uint32_t>(i + 1)), tile(1, 1, 0)));
  }
  for (std::size_t i = 0; i < kTrips; ++i) {
    REQUIRE(haul.queue(source, dest, 10, 1) != 0);
  }
  REQUIRE(haul.job_count() == kTrips);

  std::vector<double> samples;
  samples.reserve(kTicks);
  for (std::size_t tick = 0; tick < kTicks; ++tick) {
    const auto start = std::chrono::steady_clock::now();
    haul.tick();
    const auto end = std::chrono::steady_clock::now();
    samples.push_back(std::chrono::duration<double, std::milli>(end - start).count());
  }

  REQUIRE(haul.completed_count() == kTrips);
  REQUIRE(haul.job_count() == 0);
  REQUIRE(haul.worker_count() == kTrips);
  REQUIRE(source.count_of(10) == 0);
  REQUIRE(dest.count_of(10) == kTrips);

  std::sort(samples.begin(), samples.end());
  const std::size_t p95_index = (samples.size() * 95u) / 100u;
  const double p95 = samples[p95_index];
  std::printf("sim_work haul perf: p95=%.3f ms/tick, median=%.3f ms/tick (%zu trips x %zu "
              "workers, config=%s)\n",
              p95, samples[samples.size() / 2], kTrips, kTrips, kBuildConfig);
  REQUIRE(p95 < kBudgetMsPerTick);
}
