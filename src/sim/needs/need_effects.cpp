// src/sim/needs/need_effects.cpp — эффекты голода, жажды и сна (M5-NEEDS-02).
//
// Зона: src/sim/needs/** (AGENTS.md §2). Контракты: sim.hpp, entities.hpp.
//
// Пороги считаются по контрактному байту 0..255, а не по float need_value():
// хранилище Needs — байт, поэтому сравнение в нём детерминировано и не даёт
// «прыгающих» границ из-за округления. Соответствие шкал:
//   byte 51 = 20.0 пункта,  byte 77 = 30.2 пункта,  byte 26 = 10.2 пункта.
// Значения ниже 51 — сильная полоса, 51..76 — слабая, 77..255 — норма.
// Критическая полоса для урона здоровью — байт 0..26 (<= ~10.2 пункта), так
// что ровно выставленные 10 пунктов через set_need_value() ещё считаются
// критическими (round(10 * 2.55) == 26).
//
// Hot path: 1000 жителей, один проход — несколько десятков наносекунд на
// жителя. Ни аллокаций, ни ветвлений по контейнерам, ни глобального состояния.

#include "need_effects.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>

#include "mood.hpp"
#include "needs.hpp"

namespace nd {

static_assert(offsetof(Needs, hunger) == 0, "Needs::hunger must be NeedKind 0");
static_assert(offsetof(Needs, thirst) == 1, "Needs::thirst must be NeedKind 1");
static_assert(offsetof(Needs, sleep) == 2, "Needs::sleep must be NeedKind 2");

namespace {

// Границы полос в единицах хранения Needs (0..255). См. шапку файла.
constexpr std::uint8_t kStrongMaxByte = 50;   // <= 19.6 пункта — сильная
constexpr std::uint8_t kWeakMaxByte = 76;     // <= 29.8 пункта — слабая
constexpr std::uint8_t kCriticalMaxByte = 26; // <= 10.2 пункта — критическая

// Множители work_speed за полосу дефицита.
constexpr float kWeakWorkFactor = 0.85f;
constexpr float kStrongWorkFactor = 0.5f;

// mood_delta за полосу дефицита (отрицательный, пункты настроения).
constexpr int kWeakMoodPenalty = 3;
constexpr int kStrongMoodPenalty = 8;

// Критическая полоса: доля крови/сознания за реальную секунду. Игровые сутки —
// 60 реальных секунд (needs.hpp: kGameDayRealSeconds), поэтому голод снимает
// ~12% крови за игровой день, жажда — ~18% крови и ~6% сознания, недосып —
// ~12% сознания. Значения намеренно мягкие: смерть наступает за несколько
// игровых суток, а не за один тик.
constexpr float kStarvingBloodLossPerS = 0.002f;
constexpr float kDehydratedBloodLossPerS = 0.003f;
constexpr float kDehydratedConsciousnessLossPerS = 0.001f;
constexpr float kExhaustedConsciousnessLossPerS = 0.002f;

enum class Severity : std::uint8_t {
  None = 0,
  Weak = 1,
  Strong = 2,
};

std::uint8_t need_byte(const Needs& needs, NeedKind kind) noexcept {
  const auto* bytes = reinterpret_cast<const std::uint8_t*>(&needs);
  return bytes[static_cast<std::size_t>(kind)];
}

Severity classify(std::uint8_t storage) noexcept {
  if (storage <= kStrongMaxByte) {
    return Severity::Strong;
  }
  if (storage <= kWeakMaxByte) {
    return Severity::Weak;
  }
  return Severity::None;
}

bool critical(std::uint8_t storage) noexcept {
  return storage <= kCriticalMaxByte;
}

int mood_penalty(Severity severity) noexcept {
  switch (severity) {
  case Severity::Strong:
    return kStrongMoodPenalty;
  case Severity::Weak:
    return kWeakMoodPenalty;
  case Severity::None:
    break;
  }
  return 0;
}

float clamp01(float value) noexcept {
  if (!std::isfinite(value)) {
    return 0.0f;
  }
  if (value < 0.0f) {
    return 0.0f;
  }
  if (value > 1.0f) {
    return 1.0f;
  }
  return value;
}

float sanitize_rate(float rate) noexcept {
  return std::isfinite(rate) && rate > 0.0f ? rate : 0.0f;
}

void apply_work_penalty(float& work_speed, Severity severity) noexcept {
  switch (severity) {
  case Severity::Strong:
    work_speed *= kStrongWorkFactor;
    break;
  case Severity::Weak:
    work_speed *= kWeakWorkFactor;
    break;
  case Severity::None:
    break;
  }
}

} // namespace

NeedEffects evaluate_need_effects(const Needs& needs, const Mood& mood) noexcept {
  const std::uint8_t hunger = need_byte(needs, NeedKind::Hunger);
  const std::uint8_t thirst = need_byte(needs, NeedKind::Thirst);
  const std::uint8_t sleep = need_byte(needs, NeedKind::Sleep);

  const Severity hunger_severity = classify(hunger);
  const Severity thirst_severity = classify(thirst);
  const Severity sleep_severity = classify(sleep);

  NeedEffects effects;
  effects.starving = hunger_severity == Severity::Strong;
  effects.dehydrated = thirst_severity == Severity::Strong;
  effects.exhausted = sleep_severity == Severity::Strong;

  float work_speed = kNeedEffectMaxWorkSpeed;
  apply_work_penalty(work_speed, hunger_severity);
  apply_work_penalty(work_speed, thirst_severity);
  apply_work_penalty(work_speed, sleep_severity);
  if (work_speed < kNeedEffectMinWorkSpeed) {
    work_speed = kNeedEffectMinWorkSpeed;
  } else if (work_speed > kNeedEffectMaxWorkSpeed) {
    work_speed = kNeedEffectMaxWorkSpeed;
  }
  effects.work_speed = work_speed;

  int penalty =
      mood_penalty(hunger_severity) + mood_penalty(thirst_severity) + mood_penalty(sleep_severity);
  if (penalty > 0) {
    // Подавленный житель переносит дефицит тяжелее: mood < 0 — ×1.5.
    if (mood.mood < 0) {
      penalty = (penalty * 3) / 2;
    }
    // На грани срыва дефицит добавляет ещё немного к настроению.
    if (mood.stress >= kStressBreakRisk) {
      penalty += 2;
    }
    if (penalty > static_cast<int>(kMoodMax)) {
      penalty = static_cast<int>(kMoodMax);
    }
  }
  effects.mood_delta = static_cast<std::int16_t>(-penalty);

  // Урон здоровью — только критическая полоса 0..10.
  if (critical(hunger)) {
    effects.blood_loss_per_s += kStarvingBloodLossPerS;
  }
  if (critical(thirst)) {
    effects.blood_loss_per_s += kDehydratedBloodLossPerS;
    effects.consciousness_loss_per_s += kDehydratedConsciousnessLossPerS;
  }
  if (critical(sleep)) {
    effects.consciousness_loss_per_s += kExhaustedConsciousnessLossPerS;
  }

  return effects;
}

void apply_need_effects(Health& health, const NeedEffects& effects, float dt_seconds) noexcept {
  if (!(dt_seconds > 0.0f) || !std::isfinite(dt_seconds)) {
    return;
  }
  const float blood_loss = sanitize_rate(effects.blood_loss_per_s) * dt_seconds;
  const float consciousness_loss = sanitize_rate(effects.consciousness_loss_per_s) * dt_seconds;
  health.blood = clamp01(health.blood - blood_loss);
  health.consciousness = clamp01(health.consciousness - consciousness_loss);
}

void satisfy_need(Needs& needs, NeedKind kind, float amount) noexcept {
  if (kind == NeedKind::Count) {
    return;
  }
  if (!(amount > 0.0f) || !std::isfinite(amount)) {
    return;
  }
  set_need_value(needs, kind, need_value(needs, kind) + amount);
}

} // namespace nd
