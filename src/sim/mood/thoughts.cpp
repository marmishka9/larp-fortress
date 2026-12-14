// src/sim/mood/thoughts.cpp — затухание мыслей, доминанта и сводка
// (M30-MOOD-02).
//
// Зона: src/sim/mood/** (AGENTS.md §2). Контракт include/contracts/sim.hpp не
// меняется: операции читают и компактируют ThoughtBuffer на месте.
//
// Горячий путь (1000 буферов × 1000 шагов): ни одной аллокации, ни одного
// роста ёмкости. Все функции — чистые операции над std::array фиксированного
// размера, поэтому бюджет docs/PERFORMANCE.md §2 (эмоции/мысли) не страдает.

#include "mood.hpp"

#include <cstdint>

namespace nd {

namespace {

int abs_weight(std::int16_t weight) noexcept {
  const int value = static_cast<int>(weight);
  return value < 0 ? -value : value;
}

// count валиден по построению, но буфер приходит извне (сейв, отладка), а
// выход за items[] — это UB. Поэтому чтение защищено тем же клампом, что и в
// breaks.cpp.
std::uint32_t clamped_count(const ThoughtBuffer& thoughts) noexcept {
  return thoughts.count < kMaxThoughtsPerResident ? thoughts.count : kMaxThoughtsPerResident;
}

} // namespace

void decay_thoughts(ThoughtBuffer& thoughts, std::int16_t amount) noexcept {
  // Отрицательное затухание усилило бы мысли, поэтому трактуется как no-op.
  if (amount <= 0) {
    return;
  }
  const int step = static_cast<int>(amount);
  const std::uint32_t count = clamped_count(thoughts);

  std::uint32_t out = 0;
  for (std::uint32_t i = 0; i < count; ++i) {
    const Thought& src = thoughts.items[i];
    const int magnitude = abs_weight(src.weight);
    const int next = magnitude > step ? magnitude - step : 0;
    if (next == 0) {
      continue; // мысль забыта: вес дошёл до нуля
    }
    Thought& dst = thoughts.items[out];
    dst = src;
    dst.weight = static_cast<std::int16_t>(src.weight < 0 ? -next : next);
    ++out;
  }
  thoughts.count = out;
}

const Thought* dominant_thought(const ThoughtBuffer& thoughts) noexcept {
  const std::uint32_t count = clamped_count(thoughts);
  if (count == 0) {
    return nullptr;
  }

  std::uint32_t best = 0;
  int best_weight = abs_weight(thoughts.items[0].weight);
  for (std::uint32_t i = 1; i < count; ++i) {
    const int weight = abs_weight(thoughts.items[i].weight);
    // Строго больше: при равенстве остаётся более ранняя мысль.
    if (weight > best_weight) {
      best_weight = weight;
      best = i;
    }
  }
  return &thoughts.items[best];
}

ThoughtSummary summarize(const ThoughtBuffer& thoughts) noexcept {
  ThoughtSummary summary;
  const std::uint32_t count = clamped_count(thoughts);
  for (std::uint32_t i = 0; i < count; ++i) {
    const std::int16_t weight = thoughts.items[i].weight;
    if (weight > 0) {
      ++summary.positive;
    } else if (weight < 0) {
      ++summary.negative;
    } else {
      ++summary.neutral;
    }
  }
  return summary;
}

} // namespace nd
