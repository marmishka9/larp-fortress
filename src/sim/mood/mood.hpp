#pragma once

// ---------------------------------------------------------------------------
// src/sim/mood/mood.hpp — мысли, настроение и стресс (M5-NEEDS-01).
//
// Зона: src/sim/mood/** (AGENTS.md §2). Контракт: include/contracts/sim.hpp.
//
// Модель (docs/SPEC.md §6.3):
//   * мысль — пара weight/expires_tick; apply_thought сразу сдвигает mood на
//     weight и кладёт мысль в краткосрочную память жителя;
//   * expires_tick == 0 означает «без срока» (долгая память); иначе мысль
//     удаляется на первом tick_mood, где now >= expires_tick;
//   * mood -100..100 затухает к личному смещению (Personality), стресс
//     0..100 стремится к цели, зависящей от mood и дефицита потребностей;
//   * стресс >= 80 — флаг break_risk (docs/SPEC.md §6.3: 80..100 риск срыва),
//     стресс 100 — breaking.
//
// Память мыслей фиксированной ёмкости: в горячем пути (1000 жителей,
// 1000 тиков) нет аллокаций, а утечек нет по построению (std::array внутри
// ThoughtBuffer). Мысли слабеют со временем (decay_thoughts) и забываются при
// нулевом весе; dominant_thought/summarize читают буфер без копирования.
// Глобального состояния нет: Mood/ThoughtBuffer/Needs/Personality приходят
// параметрами.
// ---------------------------------------------------------------------------

#include <array>
#include <cstddef>
#include <cstdint>

#include "contracts/sim.hpp"

namespace nd {

inline constexpr std::int16_t kMoodMin = -100;
inline constexpr std::int16_t kMoodMax = 100;
inline constexpr std::int16_t kStressMin = 0;
inline constexpr std::int16_t kStressMax = 100;

// Границы полос стресса из docs/SPEC.md §6.3.
inline constexpr std::int16_t kStressStableMax = 20;
inline constexpr std::int16_t kStressTenseMax = 50;
inline constexpr std::int16_t kStressHighMax = 80;
inline constexpr std::int16_t kStressBreakRisk = 80;

inline constexpr std::uint32_t kMaxThoughtsPerResident = 32;
inline constexpr std::uint32_t kMaxThoughts = kMaxThoughtsPerResident;

// Краткосрочная память мыслей. Ёмкость фиксирована; при переполнении
// сохраняется более сильная по |weight| мысль, слабая отбрасывается. Порядок
// мыслей не важен: tick_mood только вычищает просроченные.
struct ThoughtBuffer {
  std::array<Thought, kMaxThoughtsPerResident> items{};
  std::uint32_t count = 0;

  // Дробные остатки mood/stress. Mood в контракте целочисленный, а тик может
  // менять его меньше чем на единицу; без остатка малые шаги «залипали» бы на
  // округлении. Остаток переносится в следующий вызов tick_mood.
  float mood_carry = 0.0f;
  float stress_carry = 0.0f;

  std::uint32_t size() const noexcept {
    return count;
  }
  bool empty() const noexcept {
    return count == 0;
  }

  const Thought& at(std::uint32_t index) const noexcept {
    return items[index];
  }
  Thought& at(std::uint32_t index) noexcept {
    return items[index];
  }
  const Thought& operator[](std::uint32_t index) const noexcept {
    return items[index];
  }
  Thought& operator[](std::uint32_t index) noexcept {
    return items[index];
  }

  void clear() noexcept {
    count = 0;
    mood_carry = 0.0f;
    stress_carry = 0.0f;
  }

  // Добавляет мысль. Если буфер полон, место занимает мысль с большим
  // |weight|; новая слабая мысль отбрасывается. Возвращает true, если мысль
  // осталась в буфере.
  bool push(const Thought& thought) noexcept;

  // Удаляет мысли с expires_tick != 0 и expires_tick <= now, сохраняя
  // оставшиеся в начале массива (compaction без аллокаций).
  void remove_expired(Tick now) noexcept;
};

// Сводка мыслей по знаку weight (M30-MOOD-02). Мысль с weight == 0 считается
// нейтральной, поэтому positive + negative + neutral == size().
struct ThoughtSummary {
  std::uint32_t positive = 0;
  std::uint32_t negative = 0;
  std::uint32_t neutral = 0;
};

// Затухание мыслей: |weight| каждой мысли уменьшается на amount к нулю, знак
// сохраняется, мысли с нулевым весом удаляются. Порядок оставшихся мыслей не
// меняется, count и ёмкость буфера не растут. amount <= 0 — no-op.
// Компакция на месте, без аллокаций.
void decay_thoughts(ThoughtBuffer& thoughts, std::int16_t amount) noexcept;

// Самая сильная мысль: максимальный |weight|, при равенстве — первая в
// буфере. nullptr на пустом буфере. Указатель валиден до мутации буфера.
const Thought* dominant_thought(const ThoughtBuffer& thoughts) noexcept;

// Счётчики мыслей по знаку weight. Нулевой вес — neutral.
ThoughtSummary summarize(const ThoughtBuffer& thoughts) noexcept;

// Параметры настроения. Значения — проценты сближения с целью за игровой
// день: 25 означает «за сутки пройти четверть пути».
struct MoodTuning {
  float mood_decay_per_day = 25.0f;   // затухание mood к личному смещению
  float stress_speed_per_day = 50.0f; // сближение стресса с целью
  float need_deficit_stress = 0.7f;   // пунктов стресса на 1.0 среднего дефицита
  float stress_baseline = 20.0f;      // цель стресса при mood 0 и полных потребностях
  float mood_to_stress = 0.5f;        // вклад mood в цель стресса
};

struct MoodThresholds {
  std::int16_t break_risk = kStressBreakRisk;
  std::int16_t breaking = kStressMax;
};

struct MoodFlags {
  bool break_risk = false;
  bool breaking = false;

  bool any() const noexcept {
    return break_risk || breaking;
  }
};

// Полоса стресса: Stable 0..20, Tense 20..50, High 50..80, BreakRisk 80..100.
enum class MoodLevel : std::uint8_t {
  Stable = 0,
  Tense = 1,
  High = 2,
  BreakRisk = 3,
};

// Индексы граней личности. Порядок 50 граней задаётся реестром data, а не
// этим модулем; значения по умолчанию соответствуют перечислению
// docs/SPEC.md §6.2 (альтруизм, тревожность, храбрость, весёлость, ...).
// Content может передать свои индексы, не меняя код.
struct PersonalityFacets {
  std::uint8_t anxiety = 1;      // тревожность: выше — сильнее стресс
  std::uint8_t bravery = 2;      // храбрость: выше — слабее стресс
  std::uint8_t cheerfulness = 3; // весёлость: сдвигает mood вверх
  std::uint8_t discipline = 5;   // дисциплина: помогает снимать стресс
  std::uint8_t patience = 13;    // терпение: гасит накопление стресса
};

struct PersonalityModifiers {
  float stress_gain = 1.0f;   // множитель роста стресса
  float stress_relief = 1.0f; // множитель спада стресса
  float mood_bias = 0.0f;     // личное смещение mood, -5..5
};

// Грань 0 трактуется как «не задана» и считается нейтральной (0.5): контракт
// Personality по умолчанию нулевой, а реальные 0..255 приходят из контента.
PersonalityModifiers personality_modifiers(const Personality& personality,
                                           const PersonalityFacets& facets = {}) noexcept;

// Сразу применяет вес мысли к mood (clamp -100..100) и запоминает мысль.
// Просроченные мысли удаляются в tick_mood, а не здесь.
void apply_thought(Mood& mood, ThoughtBuffer& thoughts, const Thought& thought) noexcept;

// Тик настроения:
//   1) удаляет просроченные мысли;
//   2) mood сближается с личным смещением;
//   3) стресс сближается с целью:
//        target = clamp(baseline - mood * mood_to_stress
//                        + mean_deficit * need_deficit_stress, 0, 100)
//      где mean_deficit = среднее (100 - need) по восьми потребностям;
//      рост стресса масштабируется personality stress_gain, спад — stress_relief.
//
// game_days <= 0 или NaN: выполняется только очистка просроченных мыслей.
void tick_mood(Mood& mood, ThoughtBuffer& thoughts, const Needs& needs,
               const Personality& personality, Tick now, float game_days,
               const MoodTuning& tuning = {}) noexcept;

MoodFlags mood_flags(const Mood& mood, const MoodThresholds& thresholds = {}) noexcept;
MoodLevel mood_level(const Mood& mood) noexcept;

// Безсостоятельная система для планировщика: параметры хранятся в объекте,
// состояние жителя приходит параметром.
class MoodSystem {
public:
  MoodSystem() = default;
  explicit MoodSystem(MoodTuning tuning) noexcept : tuning_(tuning) {}

  const MoodTuning& tuning() const noexcept {
    return tuning_;
  }
  void set_tuning(MoodTuning tuning) noexcept {
    tuning_ = tuning;
  }

  void apply_thought(Mood& mood, ThoughtBuffer& thoughts, const Thought& thought) const noexcept {
    nd::apply_thought(mood, thoughts, thought);
  }

  void tick(Mood& mood, ThoughtBuffer& thoughts, const Needs& needs, const Personality& personality,
            Tick now, float game_days) const noexcept {
    nd::tick_mood(mood, thoughts, needs, personality, now, game_days, tuning_);
  }

  MoodFlags flags(const Mood& mood, const MoodThresholds& thresholds = {}) const noexcept {
    return mood_flags(mood, thresholds);
  }

  MoodLevel level(const Mood& mood) const noexcept {
    return mood_level(mood);
  }

private:
  MoodTuning tuning_{};
};

} // namespace nd
