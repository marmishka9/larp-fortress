#pragma once

// ---------------------------------------------------------------------------
// src/entities/body/health_system.hpp — раны, кровопотеря и смерть
// (задача M5-BODY-01).
//
// Зона: src/entities/body/** (AGENTS.md §2). Контракты не меняются:
//   * BodyPart/Health/Wound — из include/contracts/entities.hpp;
//   * nd::DamageEvent — из include/contracts/combat.hpp (только типы,
//     модуль combat для этого не нужен).
//
// Модель (docs/SPEC.md §5.2–5.3, DF-like):
//   * попадание локализовано в одной части и одном слое ткани. Вне диапазона
//     [0, tissue_count) слой считается ошибкой адресации, и рана не
//     создаётся — health не меняется (OOB не «угадывается»);
//   * Wound хранит depth/size в метрах, bleeding — долю объёма крови в секунду
//     (0..1/с), pain/infection/nerve_damage — 0..1, severed/arterial — флаги;
//   * tick идёт на 20 Гц (kBaseTickHz): bleeding уменьшает blood, боль утихает,
//     инфекция медленно растёт, shock/consciousness пересчитываются;
//   * смерть: blood <= blood_death_threshold, shock >= shock_death, либо
//     разрушение жизненно важной части. Жизненно важная часть, несущая
//     BodyFunction::Speech, в v0.2-планах отмечена как мозг/голова и даёт
//     DeathCause::Brain; прочие — DeathCause::VitalOrgan;
//   * Health в контракте не имеет флага «мёртв», поэтому признак смерти
//     хранится рядом в BodyState (модульная структура, не контракт). Системы,
//     которые ведут смерть сами, используют перегрузки Body&/Health& и
//     death_cause().
//
// В тике нет аллокаций: wounds уже принадлежат Health, а при переполнении
// kMaxWounds новая рана вливается в самую слабую (merge), а не вытесняет
// вектор в реаллокацию.
//
// Шрамы (M43-BODY-01). heal() — явное закрытие заживших (ушитых) ран, не тик:
//   * рана закрывается, только если кровотечение остановлено (bleeding == 0)
//     и инфекция ниже heal_max_infection; иначе рана остаётся и попадает в
//     HealOutcome::deferred;
//   * severed-рана не закрывается никогда: она и есть признак отделённой
//     части (part_severed/part_detached), а не открытая рана;
//   * глубокая рана или перелом (см. ScarRules) оставляет постоянный Scar в
//     BodyState::scars: один шрам на часть, повторная рана усиливает severity;
//   * шрам не лечится: heal его не удаляет и не уменьшает, а эффективность
//     функций части считает body_factory (part_efficiency/effective_functions);
//   * шрам не убивает: death_cause() считает только кровь, шок и ткани.
// Закрытие раны не восстанавливает integrity слоёв — рубец и есть остаточный
// ущерб, который виден через шрам.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <vector>

#include "body_factory.hpp"
#include "contracts/combat.hpp"
#include "contracts/entities.hpp"

namespace nd::body {

// Индекс раны, которой нет.
inline constexpr std::size_t kInvalidWoundIndex = static_cast<std::size_t>(-1);

enum class DeathCause : std::uint8_t {
  None = 0,
  BloodLoss = 1,
  Shock = 2,
  VitalOrgan = 3,
  Brain = 4,
};

// Почему DamageEvent не превратился в рану. None — рана создана.
enum class DamageReject : std::uint8_t {
  None = 0,
  NoPart = 1,       // в теле нет BodyPart с таким id
  BadLayer = 2,     // tissue_layer вне [0, tissue_count)
  DetachedPart = 3, // часть уже отделена/разрушена
  DeadBody = 4,     // BodyState уже мёртв
  WoundLimit = 5,   // max_wounds == 0
};

// Параметры модели. Единицы: секунды, доли 0..1, джоули.
struct HealthParams {
  float tick_seconds = 1.0f / static_cast<float>(kBaseTickHz); // 0.05 с

  float reference_energy_j = 100.0f; // энергия удара, дающая d = 1
  float bleeding_scale = 0.01f;      // доля объёма крови в секунду при severity 1
  float arterial_multiplier = 6.0f;
  float natural_clot_per_s = 0.02f; // естественное замедление кровотечения
  float infection_growth_per_s = 0.00002f;
  float pain_recovery_per_s = 0.005f;
  float shock_response_per_s = 2.0f;
  float shock_decay_per_s = 0.1f;

  float blood_death_threshold = 0.35f;
  float shock_death = 0.98f;
  float consciousness_blood_floor = 0.55f;
  float blood_consciousness_penalty = 1.5f;

  float sever_penetration = 0.9f;
  float sever_energy_fraction = 0.75f;
  float sever_depth_fraction = 0.8f;

  float vital_destroyed_integrity = kLayerDestroyedIntegrity;
  bool speech_marks_brain = true;

  // Заживление и шрамы (M43-BODY-01).
  float heal_max_infection = 0.5f; // рана с infection не ниже порога не закрывается
  ScarRules scar_rules{};          // пороги «закрытая рана оставляет шрам»

  std::uint32_t max_wounds = 64;
};

// Тело + здоровье + признак смерти. Контракты остаются чистыми: BodyState —
// удобная обёртка модуля для систем и тестов. `scars` — постоянные шрамы
// (Scar из body_factory.hpp): heal() их только добавляет/усиливает.
struct BodyState {
  Body body;
  Health health;
  std::vector<Scar> scars;
  Tick tick = 0;
  bool dead = false;
  DeathCause cause = DeathCause::None;
  Tick death_tick = 0;
};

// Что сделал heal(): закрытие заживших ран и шрамы.
struct HealOutcome {
  std::uint32_t closed = 0;         // ран закрыто
  std::uint32_t deferred = 0;       // раны в зоне, но закрывать ещё нельзя
  std::uint32_t new_scars = 0;      // шрамов создано
  std::uint32_t worsened_scars = 0; // существующих шрамов усилено
};

struct DamageOutcome {
  bool applied = false;
  DamageReject reject = DamageReject::None;
  std::size_t wound_index = kInvalidWoundIndex;
  bool lethal = false;
  DeathCause cause = DeathCause::None;
};

class HealthSystem {
public:
  explicit HealthSystem(HealthParams params = {}) noexcept : params_(params) {}

  const HealthParams& params() const noexcept {
    return params_;
  }

  // Применяет попадание. При reject == None body/health изменены атомарно:
  // сначала проверки адресации, потом рана и пересчёт витальных.
  DamageOutcome apply_damage(Body& body, Health& health, const DamageEvent& event,
                             Tick tick = 0) const;
  DamageOutcome apply_damage(BodyState& state, const DamageEvent& event) const;

  // Один тик 20 Гц (dt = params().tick_seconds). false — тело мертво.
  bool tick(Body& body, Health& health, float dt) const;
  bool tick(BodyState& state) const;

  // Причина смерти на текущий момент (None, пока тело живо).
  DeathCause death_cause(const Body& body, const Health& health) const;

  // Останавливает кровотечение (жгут/давящая повязка) на части или на всём
  // теле. Возвращает число обработанных ран; боль не убирает.
  std::uint32_t stop_bleeding(Health& health, BodyPartId part = kAllBodyParts) const;
  std::uint32_t stop_bleeding(BodyState& state, BodyPartId part = kAllBodyParts) const;

  // Закрывает зажившие раны и оставляет шрамы от глубоких (M43-BODY-01).
  // Закрываются только неотделённые раны с остановленным кровотечением и
  // инфекцией ниже heal_max_infection; шрамы не удаляются никогда.
  HealOutcome heal(Body& body, Health& health, std::vector<Scar>& scars,
                   BodyPartId part = kAllBodyParts) const;
  HealOutcome heal(BodyState& state, BodyPartId part = kAllBodyParts) const;

private:
  void advance(Health& health, float dt) const;
  void refresh_vitals(Health& health, float dt) const;
  float consciousness_of(const Health& health) const;
  std::size_t merge_slot(const Health& health) const;

  HealthParams params_;
};

} // namespace nd::body
