#include "rng.hpp"

#include <cstdint>

namespace nd {
namespace {

// PCG32 (Melissa O'Neill, pcg-random.org): 64-битное LCG-состояние плюс
// 32-битный перестановочный выход. Множитель и стандартный нечётный
// инкремент — референсные константы; поток фиксирован, поэтому генератор
// полностью помещается в `Rng::state`.
constexpr std::uint64_t kPcgMultiplier = 0x5851F42D4C957F2Dull;
constexpr std::uint64_t kPcgIncrement = 0xDA3E39CB94B95BDBull;

} // namespace

std::uint32_t Rng::next_u32() {
  const std::uint64_t old = state;
  state = old * kPcgMultiplier + kPcgIncrement;

  const auto xorshifted = static_cast<std::uint32_t>(((old >> 18u) ^ old) >> 27u);
  const auto rot = static_cast<std::uint32_t>(old >> 59u);
  // Вращение вправо на rot из [0, 31]. При rot == 0 сдвиг на 0, без UB:
  // (0u - rot) & 31u == 0.
  return (xorshifted >> rot) | (xorshifted << ((0u - rot) & 31u));
}

float Rng::next_float() {
  // Верхние 24 бита — ровно мантисса float: результат в [0, 1) без деления на
  // 2^32 и без возможности округлиться до 1.0f.
  return static_cast<float>(next_u32() >> 8u) * (1.0f / 16777216.0f);
}

int Rng::range(int lo, int hi) {
  if (hi <= lo) {
    return lo;
  }
  const std::uint64_t span =
      static_cast<std::uint64_t>(static_cast<std::int64_t>(hi) - static_cast<std::int64_t>(lo)) +
      1ull;
  // Тянем 32-битные числа из [0, 2^32) и отбрасываем хвост, который не
  // делится на span. Так остаток `% span` равномерен (rejection sampling,
  // без modulo bias). При span == 2^32 отбрасывать нечего.
  std::uint64_t draw = next_u32();
  if (span < (1ull << 32u)) {
    const std::uint64_t threshold = (1ull << 32u) % span;
    while (draw < threshold) {
      draw = next_u32();
    }
  }
  return static_cast<int>(static_cast<std::int64_t>(lo) + static_cast<std::int64_t>(draw % span));
}

std::uint64_t splitmix64(std::uint64_t& state) noexcept {
  state += kSplitMix64Gamma;
  std::uint64_t z = state;
  z = (z ^ (z >> 30u)) * 0xBF58476D1CE4E5B9ull;
  z = (z ^ (z >> 27u)) * 0x94D049BB133111EBull;
  return z ^ (z >> 31u);
}

Rng seed_from_u64(std::uint64_t seed) noexcept {
  std::uint64_t mixer = seed;
  Rng rng{};
  rng.state = splitmix64(mixer);
  return rng;
}

Rng split_rng(std::uint64_t root_seed, std::uint64_t phase) noexcept {
  // Фаза входит в сид через гамму, затем splitmix64 размывает соседние фазы,
  // чтобы системы с phase=0,1,2... не получали коррелированные потоки.
  std::uint64_t mixer = root_seed + phase * kSplitMix64Gamma;
  Rng rng{};
  rng.state = splitmix64(mixer);
  return rng;
}

} // namespace nd
