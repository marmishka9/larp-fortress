// src/sim/mood/mood.cpp — мысли, настроение и стресс (M5-NEEDS-01).
//
// Зона: src/sim/mood/** (AGENTS.md §2). Контракт: include/contracts/sim.hpp.
//
// Никаких аллокаций и статического состояния: ThoughtBuffer — std::array
// фиксированной ёмкости, все операции — компакция на месте. Поэтому утечек
// нет по построению, а 1000 жителей × 1000 тиков укладываются в бюджет
// docs/PERFORMANCE.md §2 (потребности/эмоции: 3 мс на 1000 жителей).

#include "mood.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>

#include "needs.hpp"

namespace nd {

namespace {

int abs_weight(std::int16_t weight) noexcept {
  const int value = static_cast<int>(weight);
  return value < 0 ? -value : value;
}

float clamp_float(float value, float lo, float hi) noexcept {
  if (!std::isfinite(value)) {
    return lo;
  }
  if (value < lo) {
    return lo;
  }
  if (value > hi) {
    return hi;
  }
  return value;
}

int clamp_int(int value, int lo, int hi) noexcept {
  if (value < lo) {
    return lo;
  }
  if (value > hi) {
    return hi;
  }
  return value;
}

int round_nearest(float value) noexcept {
  return value >= 0.0f ? static_cast<int>(value + 0.5f) : static_cast<int>(value - 0.5f);
}

// Грань 0 = «не задана контентом» = нейтральные 0.5. Иначе 0..255 -> 0..1.
float facet_norm(const Personality& personality, std::uint8_t index) noexcept {
  if (index >= personality.facets.size()) {
    return 0.5f;
  }
  const std::uint8_t value = personality.facets[index];
  if (value == 0) {
    return 0.5f;
  }
  return static_cast<float>(value) / 255.0f;
}

float centered(const Personality& personality, std::uint8_t index) noexcept {
  return facet_norm(personality, index) - 0.5f; // -0.5..0.5
}

} // namespace

bool ThoughtBuffer::push(const Thought& thought) noexcept {
  if (count < kMaxThoughtsPerResident) {
    items[count] = thought;
    ++count;
    return true;
  }

  // Буфер полон: ищем самую слабую мысль. Сильная новая мысль вытесняет её,
  // слабая — отбрасывается, чтобы память не забивалась мелочью.
  const int new_weight = abs_weight(thought.weight);
  std::uint32_t weakest = 0;
  int weakest_weight = abs_weight(items[0].weight);
  for (std::uint32_t i = 1; i < count; ++i) {
    const int weight = abs_weight(items[i].weight);
    if (weight < weakest_weight) {
      weakest_weight = weight;
      weakest = i;
    }
  }
  if (new_weight > weakest_weight) {
    items[weakest] = thought;
    return true;
  }
  return false;
}

void ThoughtBuffer::remove_expired(Tick now) noexcept {
  std::uint32_t out = 0;
  for (std::uint32_t i = 0; i < count; ++i) {
    const Thought& thought = items[i];
    const bool keep = thought.expires_tick == 0 || thought.expires_tick > now;
    if (keep) {
      if (out != i) {
        items[out] = thought;
      }
      ++out;
    }
  }
  count = out;
}

PersonalityModifiers personality_modifiers(const Personality& personality,
                                           const PersonalityFacets& facets) noexcept {
  const float anxiety = centered(personality, facets.anxiety);
  const float bravery = centered(personality, facets.bravery);
  const float cheerfulness = centered(personality, facets.cheerfulness);
  const float discipline = centered(personality, facets.discipline);
  const float patience = centered(personality, facets.patience);

  PersonalityModifiers modifiers;
  modifiers.stress_gain =
      clamp_float(1.0f + 1.0f * anxiety - 0.7f * bravery - 0.3f * patience, 0.5f, 1.6f);
  modifiers.stress_relief = clamp_float(1.0f + 0.8f * bravery + 0.4f * discipline, 0.5f, 1.6f);
  modifiers.mood_bias = clamp_float(10.0f * cheerfulness, -5.0f, 5.0f);
  return modifiers;
}

void apply_thought(Mood& mood, ThoughtBuffer& thoughts, const Thought& thought) noexcept {
  // Сумма int16-полей может выйти за int16, поэтому clamp делается в int.
  const int next = static_cast<int>(mood.mood) + static_cast<int>(thought.weight);
  mood.mood = static_cast<std::int16_t>(clamp_int(next, kMoodMin, kMoodMax));
  thoughts.push(thought);
}

void tick_mood(Mood& mood, ThoughtBuffer& thoughts, const Needs& needs,
               const Personality& personality, Tick now, float game_days,
               const MoodTuning& tuning) noexcept {
  // Просроченные мысли забываются даже при нулевом шаге времени.
  thoughts.remove_expired(now);
  if (!(game_days > 0.0f) || !std::isfinite(game_days)) {
    return;
  }

  const PersonalityModifiers modifiers = personality_modifiers(personality);

  // 1) Настроение затухает к личному смещению. Дробный остаток переносится,
  // чтобы частые мелкие тики не терялись на округлении.
  const float mood_alpha = clamp_float(tuning.mood_decay_per_day * game_days / 100.0f, 0.0f, 1.0f);
  const float desired_mood = static_cast<float>(mood.mood) +
                             (modifiers.mood_bias - static_cast<float>(mood.mood)) * mood_alpha +
                             thoughts.mood_carry;
  int rounded_mood = round_nearest(desired_mood);
  if (rounded_mood < kMoodMin) {
    rounded_mood = kMoodMin;
  } else if (rounded_mood > kMoodMax) {
    rounded_mood = kMoodMax;
  }
  if ((rounded_mood == kMoodMin && desired_mood <= static_cast<float>(kMoodMin)) ||
      (rounded_mood == kMoodMax && desired_mood >= static_cast<float>(kMoodMax))) {
    thoughts.mood_carry = 0.0f;
  } else {
    thoughts.mood_carry = desired_mood - static_cast<float>(rounded_mood);
  }
  mood.mood = static_cast<std::int16_t>(rounded_mood);

  // 2) Средний дефицит восьми потребностей, 0..100.
  const NeedArray values = need_values(needs);
  float deficit = 0.0f;
  for (const float value : values) {
    deficit += kNeedMax - value;
  }
  deficit /= static_cast<float>(kNeedCount);

  // 3) Цель стресса и сближение с ней. mood уже обновлён, поэтому дефицит и
  // настроение действуют согласованно в одном тике.
  const float target =
      clamp_float(tuning.stress_baseline - static_cast<float>(mood.mood) * tuning.mood_to_stress +
                      deficit * tuning.need_deficit_stress,
                  0.0f, 100.0f);
  const float gap = target - static_cast<float>(mood.stress);
  const float scale = gap >= 0.0f ? modifiers.stress_gain : modifiers.stress_relief;
  const float stress_alpha =
      clamp_float(tuning.stress_speed_per_day * game_days / 100.0f, 0.0f, 1.0f);
  const float alpha = clamp_float(stress_alpha * scale, 0.0f, 1.0f);
  const float desired_stress =
      static_cast<float>(mood.stress) + gap * alpha + thoughts.stress_carry;
  int rounded_stress = round_nearest(desired_stress);
  if (rounded_stress < kStressMin) {
    rounded_stress = kStressMin;
  } else if (rounded_stress > kStressMax) {
    rounded_stress = kStressMax;
  }
  if ((rounded_stress == kStressMin && desired_stress <= static_cast<float>(kStressMin)) ||
      (rounded_stress == kStressMax && desired_stress >= static_cast<float>(kStressMax))) {
    thoughts.stress_carry = 0.0f;
  } else {
    thoughts.stress_carry = desired_stress - static_cast<float>(rounded_stress);
  }
  mood.stress = static_cast<std::int16_t>(rounded_stress);
}

MoodFlags mood_flags(const Mood& mood, const MoodThresholds& thresholds) noexcept {
  MoodFlags flags;
  flags.break_risk = mood.stress >= thresholds.break_risk;
  flags.breaking = mood.stress >= thresholds.breaking;
  return flags;
}

MoodLevel mood_level(const Mood& mood) noexcept {
  if (mood.stress < kStressStableMax) {
    return MoodLevel::Stable;
  }
  if (mood.stress < kStressTenseMax) {
    return MoodLevel::Tense;
  }
  if (mood.stress < kStressHighMax) {
    return MoodLevel::High;
  }
  return MoodLevel::BreakRisk;
}

} // namespace nd
