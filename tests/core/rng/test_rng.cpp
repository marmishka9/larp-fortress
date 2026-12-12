// tests/core/rng/test_rng.cpp — тесты задачи M1-RNG-01 (зона tests/core/rng/**).
//
// Покрытие:
//   * fixed seed -> одинаковая последовательность, разные seed -> разные;
//   * экземпляры Rng не делят состояние (value semantics);
//   * 1e6 значений next_u32() распределены по 16 корзинам в пределах 5%;
//   * range(lo, hi) без modulo bias (грубый хи-квадрат), inclusive-границы и
//     вырожденные hi <= lo;
//   * next_float() всегда в [0, 1) и со средним ~0.5;
//   * seed_from_u64/split_rng дают детерминированные независимые фазы;
//   * скорость: 10M next_u32() < 100 мс (лучшее из 3 прогонов, грубо).
//
// Тесты не используют реальное время, кроме замера скорости, и не зависят от
// порядка запуска: каждый сид фиксирован.

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>

#include "rng.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

constexpr std::uint32_t kSampleCount = 1'000'000;
constexpr std::uint32_t kBucketCount = 16;

// Запись в volatile не даёт компилятору выбросить накопление бенчмарка.
volatile std::uint32_t g_bench_sink = 0;

} // namespace

TEST_CASE("core_rng: fixed seed reproduces the exact sequence", "[core_rng]") {
  nd::Rng first{0x123456789ABCDEF0ull};
  nd::Rng second{0x123456789ABCDEF0ull};

  for (std::uint32_t i = 0; i < 10000u; ++i) {
    REQUIRE(first.next_u32() == second.next_u32());
  }
  REQUIRE(first.state == second.state);
}

TEST_CASE("core_rng: different seeds diverge", "[core_rng]") {
  nd::Rng a = nd::seed_from_u64(1234);
  nd::Rng b = nd::seed_from_u64(5678);

  std::array<std::uint32_t, 64> sequence_a{};
  std::array<std::uint32_t, 64> sequence_b{};
  for (std::size_t i = 0; i < sequence_a.size(); ++i) {
    sequence_a[i] = a.next_u32();
    sequence_b[i] = b.next_u32();
  }
  REQUIRE(sequence_a != sequence_b);

  // Прямое агрегатное сидирование (как в контрактных тестах) тоже расходится.
  nd::Rng raw_a{1};
  nd::Rng raw_b{2};
  bool any_difference = false;
  for (std::uint32_t i = 0; i < 64u; ++i) {
    const std::uint32_t value_a = raw_a.next_u32();
    const std::uint32_t value_b = raw_b.next_u32();
    any_difference = any_difference || value_a != value_b;
  }
  REQUIRE(any_difference);
}

TEST_CASE("core_rng: instances do not share state", "[core_rng]") {
  nd::Rng base = nd::seed_from_u64(7);
  nd::Rng copy = base;

  const std::uint32_t first_draw = base.next_u32();
  REQUIRE(base.state != copy.state);
  // Копия не сдвинулась от продвижения base.
  REQUIRE(copy.next_u32() == first_draw);
}

TEST_CASE("core_rng: 1e6 outputs spread across 16 buckets", "[core_rng]") {
  nd::Rng rng = nd::seed_from_u64(0xC0FFEEull);

  std::array<std::uint32_t, kBucketCount> counts{};
  for (std::uint32_t i = 0; i < kSampleCount; ++i) {
    ++counts[rng.next_u32() >> 28u];
  }

  const std::uint32_t expected = kSampleCount / kBucketCount;
  const std::uint32_t tolerance = expected / 20u; // 5%
  bool within_tolerance = true;
  for (std::uint32_t bucket = 0; bucket < kBucketCount; ++bucket) {
    const std::uint32_t diff =
        counts[bucket] > expected ? counts[bucket] - expected : expected - counts[bucket];
    within_tolerance = within_tolerance && diff <= tolerance;
  }
  REQUIRE(within_tolerance);
}

TEST_CASE("core_rng: range has no modulo bias and respects bounds", "[core_rng]") {
  nd::Rng rng = nd::seed_from_u64(0xFEEDFACEull);

  constexpr int kLo = 0;
  constexpr int kHi = static_cast<int>(kBucketCount) - 1;

  std::array<std::uint32_t, kBucketCount> counts{};
  int seen_min = kHi;
  int seen_max = kLo;
  bool in_bounds = true;

  for (std::uint32_t i = 0; i < kSampleCount; ++i) {
    const int value = rng.range(kLo, kHi);
    in_bounds = in_bounds && value >= kLo && value <= kHi;
    ++counts[static_cast<std::size_t>(value - kLo)];
    if (value < seen_min) {
      seen_min = value;
    }
    if (value > seen_max) {
      seen_max = value;
    }
  }

  REQUIRE(in_bounds);
  REQUIRE(seen_min == kLo);
  REQUIRE(seen_max == kHi);

  const double expected = static_cast<double>(kSampleCount) / static_cast<double>(kBucketCount);
  double chi_square = 0.0;
  for (std::uint32_t count : counts) {
    const double delta = static_cast<double>(count) - expected;
    chi_square += delta * delta / expected;
  }
  // df = 15; p = 0.001 даёт критическое ~37.7. Берём 50 с запасом: это грубая
  // проверка на перекос, а не статистический тест с ложными срабатываниями.
  REQUIRE(chi_square < 50.0);
}

TEST_CASE("core_rng: range handles degenerate bounds", "[core_rng]") {
  nd::Rng rng = nd::seed_from_u64(5);

  REQUIRE(rng.range(5, 5) == 5);
  REQUIRE(rng.range(9, 2) == 9);
  REQUIRE(rng.range(-3, -3) == -3);
  REQUIRE(rng.range(-10, -20) == -10);

  const int int_min = std::numeric_limits<int>::min();
  const int int_max = std::numeric_limits<int>::max();

  // Полная ширина int не переполняет span (2^32) и даёт разные значения.
  const int first = rng.range(int_min, int_max);
  bool varied = false;
  for (std::uint32_t i = 0; i < 1000u; ++i) {
    varied = varied || rng.range(int_min, int_max) != first;
  }
  REQUIRE(varied);
}

TEST_CASE("core_rng: next_float is always in [0, 1)", "[core_rng]") {
  nd::Rng rng = nd::seed_from_u64(99);

  bool all_in_range = true;
  double sum = 0.0;
  for (std::uint32_t i = 0; i < kSampleCount; ++i) {
    const float value = rng.next_float();
    all_in_range = all_in_range && value >= 0.0f && value < 1.0f;
    sum += static_cast<double>(value);
  }

  REQUIRE(all_in_range);
  const double mean = sum / static_cast<double>(kSampleCount);
  REQUIRE(mean > 0.49);
  REQUIRE(mean < 0.51);
}

TEST_CASE("core_rng: seeding helpers are deterministic and independent", "[core_rng]") {
  // seed_from_u64 детерминирован.
  nd::Rng seed_a = nd::seed_from_u64(42);
  nd::Rng seed_b = nd::seed_from_u64(42);
  for (std::uint32_t i = 0; i < 32u; ++i) {
    REQUIRE(seed_a.next_u32() == seed_b.next_u32());
  }

  // Соседние корневые сиды не дают один и тот же поток.
  nd::Rng low = nd::seed_from_u64(0);
  nd::Rng high = nd::seed_from_u64(1);
  bool seed_differs = false;
  for (std::uint32_t i = 0; i < 32u; ++i) {
    const std::uint32_t value_low = low.next_u32();
    const std::uint32_t value_high = high.next_u32();
    seed_differs = seed_differs || value_low != value_high;
  }
  REQUIRE(seed_differs);

  // Разные фазы одного корня — разные потоки.
  nd::Rng phase_zero = nd::split_rng(0xABCDEFull, 0);
  nd::Rng phase_one = nd::split_rng(0xABCDEFull, 1);
  bool phase_differs = false;
  for (std::uint32_t i = 0; i < 64u; ++i) {
    const std::uint32_t value_zero = phase_zero.next_u32();
    const std::uint32_t value_one = phase_one.next_u32();
    phase_differs = phase_differs || value_zero != value_one;
  }
  REQUIRE(phase_differs);

  // Одна и та же фаза воспроизводима.
  nd::Rng phase_repeat_a = nd::split_rng(0xABCDEFull, 7);
  nd::Rng phase_repeat_b = nd::split_rng(0xABCDEFull, 7);
  for (std::uint32_t i = 0; i < 32u; ++i) {
    REQUIRE(phase_repeat_a.next_u32() == phase_repeat_b.next_u32());
  }
}

TEST_CASE("core_rng: 10M u32 draws in under 100 ms", "[core_rng][perf]") {
  constexpr std::uint32_t kDraws = 10'000'000;
  nd::Rng rng = nd::seed_from_u64(0xBEEFull);

  double best_ms = 1.0e9;
  for (int trial = 0; trial < 3; ++trial) {
    const auto start = std::chrono::steady_clock::now();

    std::uint32_t accumulator = 0;
    for (std::uint32_t i = 0; i < kDraws; ++i) {
      accumulator ^= rng.next_u32();
    }

    const auto stop = std::chrono::steady_clock::now();
    g_bench_sink = g_bench_sink ^ accumulator;

    const double elapsed_ms = std::chrono::duration<double, std::milli>(stop - start).count();
    if (elapsed_ms < best_ms) {
      best_ms = elapsed_ms;
    }
  }

  REQUIRE(best_ms < 100.0);
}
