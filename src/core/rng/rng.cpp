#include "contracts/core.hpp"

namespace nd {

// --- Rng -------------------------------------------------------------------

std::uint32_t Rng::next_u32() {
  // xorshift64*: состояние 0 недопустимо, подменяем константой.
  if (state == 0) {
    state = 0x9E3779B97F4A7C15ull;
  }
  state ^= state >> 12;
  state ^= state << 25;
  state ^= state >> 27;
  return static_cast<std::uint32_t>((state * 2685821657736338717ull) >> 32);
}

float Rng::next_float() {
  return static_cast<float>(next_u32()) / 4294967296.0f;
}

int Rng::range(int lo, int hi) {
  if (hi <= lo) {
    return lo;
  }
  const auto span = static_cast<std::uint32_t>(hi - lo) + 1u;
  return lo + static_cast<int>(next_u32() % span);
}

} // namespace nd
