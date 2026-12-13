// src/sim/mood/breaks.cpp — психические срывы (M5-MOOD-02).
//
// Зона: src/sim/mood/** (AGENTS.md §2). Контракт: include/contracts/sim.hpp.
//
// Горячий путь: 1000 жителей × 1 вызов tick_break. Аллокаций нет, состояние
// приходит параметром, мысли читаются из ThoughtBuffer без копирования. Срыв
// завершается за ограниченное время, поэтому система не «залипает».

#include "breaks.hpp"

#include <cmath>
#include <cstdint>

namespace nd {

namespace {

int clamp_int(int value, int lo, int hi) noexcept {
  if (value < lo) {
    return lo;
  }
  if (value > hi) {
    return hi;
  }
  return value;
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

int round_nearest(float value) noexcept {
  return value >= 0.0f ? static_cast<int>(value + 0.5f) : static_cast<int>(value - 0.5f);
}

Tick ticks_for_days(float days) noexcept {
  if (!(days > 0.0f) || !std::isfinite(days)) {
    return 0;
  }
  const float ticks = days * static_cast<float>(kTicksPerGameDay);
  // Защита от переполнения Tick при испорченных настройках: больше ~833 суток
  // пауза не нужна.
  if (ticks >= 1.0e6f) {
    return static_cast<Tick>(1.0e6f);
  }
  return static_cast<Tick>(round_nearest(ticks));
}

} // namespace

const char* mental_break_name(MentalBreak type) noexcept {
  switch (type) {
  case MentalBreak::Rage:
    return "rage";
  case MentalBreak::Panic:
    return "panic";
  case MentalBreak::Stupor:
    return "stupor";
  case MentalBreak::Flee:
    return "flee";
  case MentalBreak::None:
    return "none";
  }
  return "none";
}

MentalBreak break_type_for(std::int16_t stress, std::uint8_t hunger, float pain,
                           const BreakTuning& tuning) noexcept {
  const int level = clamp_int(static_cast<int>(stress), kStressMin, kStressMax);
  const float pain01 = clamp_float(pain, kPainMin, kPainMax);

  // 1) Сильная боль — ярость, независимо от стресса.
  if (pain01 >= tuning.pain_crisis) {
    return MentalBreak::Rage;
  }
  // 2) Критический голод — ступор; предельный стресс превращает его в ярость.
  if (hunger <= tuning.hunger_crisis) {
    return level >= tuning.terror ? MentalBreak::Rage : MentalBreak::Stupor;
  }
  // 3) Стресс ниже порога риска срыва не запускает.
  if (level < tuning.break_risk) {
    return MentalBreak::None;
  }
  if (level >= tuning.breaking) {
    return MentalBreak::Rage;
  }
  if (level >= tuning.terror) {
    return MentalBreak::Flee;
  }
  return MentalBreak::Panic;
}

float break_duration_days(MentalBreak type, std::int16_t stress,
                          const BreakTuning& tuning) noexcept {
  float base = 0.0f;
  switch (type) {
  case MentalBreak::Rage:
    base = tuning.rage_days;
    break;
  case MentalBreak::Panic:
    base = tuning.panic_days;
    break;
  case MentalBreak::Stupor:
    base = tuning.stupor_days;
    break;
  case MentalBreak::Flee:
    base = tuning.flee_days;
    break;
  case MentalBreak::None:
    return 0.0f;
  }
  base = clamp_float(base, 0.0f, 30.0f);

  // Тяжесть: доля пройденного пути от порога риска до предельного стресса.
  const int range =
      clamp_int(static_cast<int>(tuning.breaking) - static_cast<int>(tuning.break_risk), 1,
                static_cast<int>(kStressMax));
  const int overflow =
      clamp_int(static_cast<int>(stress) - static_cast<int>(tuning.break_risk), 0, range);
  const float severity = static_cast<float>(overflow) / static_cast<float>(range);
  const float bonus = clamp_float(tuning.severity_bonus, 0.0f, 4.0f);
  return base * (1.0f + bonus * severity);
}

int positive_thought_weight(const ThoughtBuffer& thoughts) noexcept {
  const std::uint32_t count =
      thoughts.count < kMaxThoughtsPerResident ? thoughts.count : kMaxThoughtsPerResident;
  int total = 0;
  for (std::uint32_t i = 0; i < count; ++i) {
    const int weight = static_cast<int>(thoughts.items[i].weight);
    if (weight > 0) {
      total += weight;
    }
  }
  return total;
}

float recovery_speed(const ThoughtBuffer& thoughts, bool resting,
                     const BreakTuning& tuning) noexcept {
  float speed = 1.0f;
  if (resting) {
    speed += clamp_float(tuning.rest_recovery, 0.0f, 10.0f);
  }
  const float thought_factor = static_cast<float>(positive_thought_weight(thoughts)) *
                               clamp_float(tuning.thought_recovery, 0.0f, 1.0f);
  speed += thought_factor;
  const float max_speed = clamp_float(tuning.max_recovery, 1.0f, 20.0f);
  return clamp_float(speed, 1.0f, max_speed);
}

bool maybe_start_break(BreakState& state, const Mood& mood, const Needs& needs, float pain,
                       Tick now, const BreakTuning& tuning) noexcept {
  if (state.active() || now < state.cooldown_until) {
    return false;
  }
  const MentalBreak type = break_type_for(mood.stress, needs.hunger, pain, tuning);
  if (type == MentalBreak::None) {
    return false;
  }
  state.type = type;
  state.started_tick = now;
  state.duration_days = break_duration_days(type, mood.stress, tuning);
  state.remaining_days = state.duration_days;
  return true;
}

bool tick_break(BreakState& state, Mood& mood, const ThoughtBuffer& thoughts, bool resting,
                Tick now, float game_days, const BreakTuning& tuning) noexcept {
  if (!state.active()) {
    return false;
  }
  if (!(game_days > 0.0f) || !std::isfinite(game_days)) {
    return false;
  }

  const float speed = recovery_speed(thoughts, resting, tuning);
  state.remaining_days -= game_days * speed;
  if (state.remaining_days > 0.0f) {
    return false;
  }

  // Срыв закончился: восстановление снимает часть стресса и включает паузу.
  state.remaining_days = 0.0f;
  state.type = MentalBreak::None;

  const Tick cooldown = ticks_for_days(tuning.cooldown_days);
  state.cooldown_until = now + (cooldown > 0 ? cooldown : 1);

  const int stress =
      clamp_int(static_cast<int>(mood.stress) - static_cast<int>(tuning.relief_stress), kStressMin,
                kStressMax);
  mood.stress = static_cast<std::int16_t>(stress);
  return true;
}

} // namespace nd
