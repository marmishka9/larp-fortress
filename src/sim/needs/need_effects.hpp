#pragma once

// ---------------------------------------------------------------------------
// src/sim/needs/need_effects.hpp — эффекты голода, жажды и сна (M5-NEEDS-02).
//
// Зона: src/sim/needs/** (AGENTS.md §2). Контракты: include/contracts/sim.hpp
// (Needs, Mood), include/contracts/entities.hpp (Health), data.hpp (NeedKind).
//
// Модель (docs/SPEC.md §6.1, §6.3):
//   * дефицит голода/жажды/сна делится на полосы:
//       30..100 — норма,  20..30 — слабый эффект,  0..20 — сильный;
//     полоса оценивается по контрактному байту 0..255, поэтому граница
//     совпадает с need_value() с точностью до округления (±0.2 пункта);
//   * work_speed — множитель скорости работы: 1.0 без дефицита, 0.85 за
//     каждую слабую полосу, 0.5 за каждую сильную; произведение зажимается
//     в [0.2, 1.0], чтобы житель никогда не «замирал» полностью;
//   * mood_delta — неположительная поправка настроения: -3 за слабую полосу,
//     -8 за сильную на каждую потребность. Уже подавленный житель (mood < 0)
//     переживает дефицит в 1.5 раза сильнее, на грани срыва (стресс >= 80) —
//     ещё -2: сигнатура принимает Mood, чтобы не разрывать связь с §6.3;
//   * урон здоровью — только в критической полосе 0..10: голод списывает
//     кровь, жажда — кровь и сознание, недосып — сознание. Вне 0..10
//     blood_loss_per_s и consciousness_loss_per_s равны 0.
//
// Всё детерминировано, без глобального состояния и аллокаций: функции
// принимают состояние жителя параметром и работают на фиксированных полях.
// ---------------------------------------------------------------------------

#include <cstdint>

#include "contracts/entities.hpp"
#include "contracts/sim.hpp"

namespace nd {

// Logical thresholds on the 0..100 need scale (see need_value). A need is in
// the weak band while `value < 30`, in the strong band while `value < 20`, and
// critical (health damage) while `value <= 10`.
inline constexpr float kNeedEffectWeak = 30.0f;
inline constexpr float kNeedEffectStrong = 20.0f;
inline constexpr float kNeedEffectCritical = 10.0f;

// Work speed multiplier bounds. A creature with every tracked need depleted
// stays at 0.2 (slow but still able to act), never at 0.
inline constexpr float kNeedEffectMinWorkSpeed = 0.2f;
inline constexpr float kNeedEffectMaxWorkSpeed = 1.0f;

// Result of evaluating needs/mood for one resident. Plain data: no pointers,
// no allocation, trivially copyable, safe to store in a component.
//
//   * work_speed — multiplier applied to job progress, 0.2..1.0;
//   * mood_delta — non-positive mood change for the next mood tick, -100..0;
//   * blood_loss_per_s / consciousness_loss_per_s — fraction of the 0..1
//     Health vitals lost per REAL second; non-zero only in the critical band;
//   * starving/dehydrated/exhausted — the need is in the strong band (< 20).
struct NeedEffects {
  float work_speed = kNeedEffectMaxWorkSpeed;
  std::int16_t mood_delta = 0;
  float blood_loss_per_s = 0.0f;
  float consciousness_loss_per_s = 0.0f;
  bool starving = false;
  bool dehydrated = false;
  bool exhausted = false;
};

// Evaluates the effect layer for one resident. Pure function: the same
// (needs, mood) pair always yields the same NeedEffects.
NeedEffects evaluate_need_effects(const Needs& needs, const Mood& mood) noexcept;

// Applies the health part of the effects for `dt_seconds` of real time.
// blood/consciousness are decremented by rate * dt and clamped to 0..1.
// dt <= 0, NaN or +inf are a no-op; non-finite or negative rates are treated
// as 0; a non-finite stored vital is normalised to 0. Never produces NaN.
void apply_need_effects(Health& health, const NeedEffects& effects, float dt_seconds) noexcept;

// Restores one need by `amount` points on the 0..100 scale (food, drink,
// sleep). Result is clamped to 0..100. amount <= 0, NaN or +inf is a no-op;
// NeedKind::Count is a no-op.
void satisfy_need(Needs& needs, NeedKind kind, float amount) noexcept;

} // namespace nd
