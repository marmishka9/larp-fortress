#pragma once

// ---------------------------------------------------------------------------
// src/combat/melee/melee.hpp — ближний бой: достижимость, попадание,
// парирование, уклонение и создание раны (задача M7-MELEE-01).
//
// Зона: src/combat/melee/** (AGENTS.md §2). Контракты
// include/contracts/{combat,entities,data,core}.hpp не меняются: система
// принимает MeleeAttack зоны, контрактные Body/Health/Wound и возвращает
// MeleeOutcome. Ни глобального состояния, ни скрытых синглтонов нет: Rng
// создаётся локально из переданного seed, поэтому исход полностью
// детерминирован парой (attack, seed).
//
// Модель (docs/SPEC.md §12.1–12.2, «Ближний бой: удары, захваты, блоки,
// уклонения»):
//   * дистанция проверяется до бросков: distance_m > reach — атака вне
//     достижимости (OutOfReach), состояние не меняется и Rng не тратится;
//   * порядок бросков фиксирован (dodge -> parry -> accuracy), поэтому один и
//     тот же seed даёт один и тот же исход, а сравнение «с парированием/без»
//     корректно: броски не зависят от порогов;
//   * шанс попадания растёт от навыка и падает от усталости атакующего и боли
//     защитника (Health::pain), ограничен [min_hit, max_hit] как в §12.2;
//   * уклонение отменяет удар целиком (урона и раны нет), парирование
//     оставляет долю урона (MeleeConfig::parry_damage_scale);
//   * попадание создаёт контрактный Wound на детерминированно выбранной части
//     тела (взвешено по BodyPart::size) и снижает Health::blood (кровопотеря
//     первого тика) и Health::consciousness (боль). Time-domain витал
//     (shock/свёртывание/смерть) остаются за entities::body (M5-BODY-01):
//     межмодульные включения src/<module>/** запрещены (AGENTS.md §2), граница
//     сознательная, как у src/combat/damage;
//   * система ничего не лечит, не отделяет части и не трогает ткани тела:
//     это боевая сторона попадания, а не медицинская.
//
// Аллокации: Wound вливается в Health::wounds до MeleeConfig::max_wounds,
// дальше заменяется самая слабая рана (без роста вектора). resolve_melee не
// аллоцирует сам.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>

#include "contracts/core.hpp"
#include "contracts/data.hpp"
#include "contracts/entities.hpp"

namespace nd::combat {

// Индекс раны, которой нет (нет попадания или рана не создана).
inline constexpr std::size_t kNoMeleeWoundIndex = static_cast<std::size_t>(-1);

// Что произошло с атакой.
enum class MeleeStatus : std::uint8_t {
  Hit = 0,        // попал, рана создана
  Miss = 1,       // в достижимости, но промах (или урона нет)
  OutOfReach = 2, // distance_m > reach: атака отклонена
  Dodged = 3,     // защитник уклонился: урона нет
  Parried = 4,    // защитник парировал: урон снижен, рана создана
};

// Описание одной атаки ближнего боя.
//
// `reach` — метры (та же единица, что distance_m в resolve_melee).
// `skill`, `fatigue`, `parry`, `dodge` — доли 0..1. `parry`/`dodge` относятся
// к защитнику и трактуются как вероятности: 1.0 — гарантированное
// парирование/уклонение (вызывающий уже учёл ловкость и стойку).
struct MeleeAttack {
  EntityId attacker = kNoEntity;
  EntityId defender = kNoEntity;
  float weapon_damage = 10.0f; // абстрактный урон оружия/удара, >= 0
  float reach = 2.0f;          // метры
  float skill = 0.5f;          // 0..1, навык атакующего
  float fatigue = 0.0f;        // 0..1, усталость атакующего
  float parry = 0.0f;          // 0..1, шанс парирования защитника
  float dodge = 0.0f;          // 0..1, шанс уклонения защитника
};

// Параметры модели. Доли 0..1, метры, секунды — как в контрактах.
struct MeleeConfig {
  // --- шанс попадания ------------------------------------------------------
  float base_hit = 0.5f;        // навык 0, без усталости и боли
  float skill_bonus = 0.45f;    // прибавка при skill == 1
  float fatigue_penalty = 0.6f; // штраф при fatigue == 1
  float pain_penalty = 0.5f;    // штраф при Health::pain == 1
  float min_hit = 0.02f;        // ограничение §12.2
  float max_hit = 0.98f;

  // --- защита --------------------------------------------------------------
  // Доля урона, оставшаяся после парирования (0.2 = 80 % погашено).
  float parry_damage_scale = 0.2f;

  // --- урон и рана ---------------------------------------------------------
  float reference_damage = 10.0f;  // weapon_damage, дающий severity 1
  float damage_skill_floor = 0.5f; // доля урона при skill == 0
  float depth_fraction = 0.5f;     // глубина раны, доля размера части при severity 1
  float min_size_fraction = 0.05f; // нижняя доля размера раны
  float size_fraction = 0.35f;     // прибавка к размеру раны при severity 1
  float bleeding_scale = 0.02f;    // bleeding при severity 1
  float wound_pain = 0.6f;         // pain при severity 1
  float wound_infection = 0.05f;   // infection при severity 1
  float nerve_scale = 0.10f;       // nerve_damage при severity 1
  // Доля боли, ушедшая в падение сознания за попадание.
  float consciousness_per_pain = 0.5f;
  float tick_seconds = 1.0f / static_cast<float>(kBaseTickHz); // первый тик кровопотери

  WoundType wound_type = WoundType::Blunt; // тип раны ближнего боя v0.2

  BodyPartId fallback_part = 1;  // часть, если Body не передан/пуст
  std::uint32_t max_wounds = 64; // потолок ран на Health (иначе замена слабейшей)
};

// Результат одной атаки.
struct MeleeOutcome {
  MeleeStatus status = MeleeStatus::Miss;
  bool hit = false;                             // рана создана
  bool parried = false;                         // удар парирован (урон снижен)
  bool dodged = false;                          // защитник уклонился (урона нет)
  float damage = 0.0f;                          // итоговый урон после парирования
  float raw_damage = 0.0f;                      // урон до парирования
  BodyPartId wound_part = 0;                    // часть с раной (0 — попадания нет)
  std::uint8_t tissue_layer = kNoTissueLayer;   // слой ткани раны
  std::size_t wound_index = kNoMeleeWoundIndex; // индекс в Health::wounds
};

// ---------------------------------------------------------------------------
// resolve_melee — детерминированное разрешение одной атаки.
//
// `body` может быть nullptr: тогда часть не выбирается по телу, рана
// создаётся на MeleeConfig::fallback_part без локализации слоя. `health`
// изменяется только при попадании (рана, кровь, боль, сознание).
// `distance_m` — метры между бойцами; отрицательное значение трактуется как
// «вплотную» (0), NaN — как «вне достижимости».
// ---------------------------------------------------------------------------
MeleeOutcome resolve_melee(const MeleeAttack& attack, float distance_m, const Body* body,
                           Health& health, std::uint64_t seed, const MeleeConfig& config = {});

// То же без тела: рана на fallback_part, без слоя ткани.
MeleeOutcome resolve_melee(const MeleeAttack& attack, float distance_m, Health& health,
                           std::uint64_t seed, const MeleeConfig& config = {});

} // namespace nd::combat
