// src/combat/melee/melee.cpp — разрешение атаки ближнего боя (M7-MELEE-01).
//
// Зона: src/combat/melee/** (AGENTS.md §2). Модель, единицы и граница с
// entities::body описаны в melee.hpp; здесь только реализация.
// resolve_melee — горячий путь: локальный PCG-генератор, линейный выбор части
// (десятки частей), фиксированный порядок трёх бросков; аллокаций нет, пока
// Health::wounds укладывается в MeleeConfig::max_wounds.

#include "melee.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace nd::combat {
namespace {

float clamp01(float value) noexcept {
  if (!(value > 0.0f)) { // отсекает NaN
    return 0.0f;
  }
  return value > 1.0f ? 1.0f : value;
}

float non_negative(float value) noexcept {
  if (!(value > 0.0f)) {
    return 0.0f;
  }
  return value;
}

// Самый глубокий слой, которого достигает `depth` метров от поверхности.
// Часть без слоёв и depth <= 0 дают kNoTissueLayer (не «угадываем» кожу).
std::uint8_t deepest_layer(const BodyPart& part, float depth) noexcept {
  if (part.tissue_count == 0 || !(depth > 0.0f)) {
    return kNoTissueLayer;
  }
  const std::size_t limit = std::min<std::size_t>(part.tissue_count, kMaxTissueLayers);
  std::uint8_t reached = 0;
  float top = 0.0f;
  for (std::size_t i = 0; i < limit; ++i) {
    top += part.tissues[i].thickness_m;
    if (depth >= top) {
      reached = static_cast<std::uint8_t>(i);
    } else {
      break;
    }
  }
  return reached;
}

// Часть тела, взвешенная по размеру: крупные части получают удар чаще.
// Нулевые/испорченные размеры не участвуют; если весов нет — первая часть.
const BodyPart* pick_part(const Body& body, Rng& rng) noexcept {
  if (body.parts.empty()) {
    return nullptr;
  }

  float total = 0.0f;
  for (const BodyPart& part : body.parts) {
    total += non_negative(part.size);
  }

  if (!(total > 0.0f)) {
    return &body.parts.front();
  }

  float roll = rng.next_float() * total;
  for (const BodyPart& part : body.parts) {
    const float weight = non_negative(part.size);
    if (!(weight > 0.0f)) {
      continue;
    }
    roll -= weight;
    if (roll < 0.0f) {
      return &part;
    }
  }
  return &body.parts.back();
}

std::size_t weakest_wound(const Health& health) noexcept {
  if (health.wounds.empty()) {
    return kNoMeleeWoundIndex;
  }
  std::size_t weakest = 0;
  float weakest_score = health.wounds[0].pain + health.wounds[0].bleeding;
  for (std::size_t i = 1; i < health.wounds.size(); ++i) {
    const float score = health.wounds[i].pain + health.wounds[i].bleeding;
    if (score < weakest_score) {
      weakest = i;
      weakest_score = score;
    }
  }
  return weakest;
}

// Пишет рану в Health. Пока есть место — push_back; иначе заменяет самую
// слабую рану, не растит вектор в реаллокацию. kNoMeleeWoundIndex — рану
// писать некуда.
std::size_t store_wound(Health& health, const Wound& wound, std::uint32_t max_wounds) {
  if (static_cast<std::uint64_t>(health.wounds.size()) < static_cast<std::uint64_t>(max_wounds)) {
    health.wounds.push_back(wound);
    return health.wounds.size() - 1;
  }
  const std::size_t weakest = weakest_wound(health);
  if (weakest == kNoMeleeWoundIndex) {
    return kNoMeleeWoundIndex;
  }
  health.wounds[weakest] = wound;
  return weakest;
}

} // namespace

MeleeOutcome resolve_melee(const MeleeAttack& attack, float distance_m, const Body* body,
                           Health& health, std::uint64_t seed, const MeleeConfig& config) {
  MeleeOutcome outcome;

  // 1. Достижимость проверяется до бросков: вне reach Rng не тратится, а
  //    состояние защитника не меняется. NaN distance — «вне достижимости».
  const float reach = non_negative(attack.reach);
  if (!(distance_m <= reach)) {
    outcome.status = MeleeStatus::OutOfReach;
    return outcome;
  }

  const float weapon_damage = non_negative(attack.weapon_damage);
  if (!(weapon_damage > 0.0f)) {
    outcome.status = MeleeStatus::Miss; // бить нечем: раны нет
    return outcome;
  }

  // 2. Фиксированный порядок бросков: dodge -> parry -> accuracy. Исход
  //    зависит только от (attack, seed), а не от ветвления.
  Rng rng{seed};
  const float dodge_roll = rng.next_float();
  const float parry_roll = rng.next_float();
  const float accuracy_roll = rng.next_float();

  // Уклонение отменяет удар целиком.
  if (dodge_roll < clamp01(attack.dodge)) {
    outcome.status = MeleeStatus::Dodged;
    outcome.dodged = true;
    return outcome;
  }

  // Шанс попадания: навык против усталости и боли защитника (§12.2).
  const float skill = clamp01(attack.skill);
  const float fatigue = clamp01(attack.fatigue);
  const float pain = clamp01(health.pain);
  float hit_chance = config.base_hit + config.skill_bonus * skill -
                     config.fatigue_penalty * fatigue - config.pain_penalty * pain;
  hit_chance = std::max(hit_chance, config.min_hit);
  hit_chance = std::min(hit_chance, config.max_hit);

  if (!(accuracy_roll < hit_chance)) {
    outcome.status = MeleeStatus::Miss;
    return outcome;
  }

  // 3. Урон: навык поднимает его от damage_skill_floor до полного, парирование
  //    оставляет только parry_damage_scale.
  const float skill_floor = clamp01(config.damage_skill_floor);
  float raw_damage = weapon_damage * (skill_floor + (1.0f - skill_floor) * skill);
  const bool parried = parry_roll < clamp01(attack.parry);
  float damage = parried ? raw_damage * clamp01(config.parry_damage_scale) : raw_damage;

  outcome.raw_damage = raw_damage;
  outcome.damage = damage;
  outcome.parried = parried;

  if (!(damage > 0.0f) || config.max_wounds == 0) {
    outcome.status = MeleeStatus::Miss; // урон нулевой/раны некуда писать
    return outcome;
  }

  // 4. Локализация: часть по размеру, слой по глубине раны.
  const BodyPart* part = body != nullptr ? pick_part(*body, rng) : nullptr;
  BodyPartId part_id = config.fallback_part;
  float part_size = 1.0f;
  std::uint8_t tissue_layer = kNoTissueLayer;
  if (part != nullptr) {
    part_id = part->id;
    part_size = part->size > 0.0f ? part->size : 1.0f;
  }

  const float reference = config.reference_damage > 0.0f ? config.reference_damage : 1.0f;
  const float severity = clamp01(damage / reference);
  const float depth = std::min(part_size, part_size * clamp01(config.depth_fraction) * severity);
  if (part != nullptr && depth > 0.0f) {
    tissue_layer = deepest_layer(*part, depth);
  }

  Wound wound;
  wound.type = config.wound_type;
  wound.part = part_id;
  wound.depth = depth;
  wound.size =
      part_size * (clamp01(config.min_size_fraction) + clamp01(config.size_fraction) * severity);
  wound.bleeding = clamp01(clamp01(config.bleeding_scale) * severity);
  wound.pain = clamp01(clamp01(config.wound_pain) * severity);
  wound.infection = clamp01(clamp01(config.wound_infection) * severity);
  wound.created_tick = 0; // тик не входит в контракт resolve_melee
  wound.tissue_layer = tissue_layer;
  wound.nerve_damage = clamp01(clamp01(config.nerve_scale) * severity);

  const std::size_t wound_index = store_wound(health, wound, config.max_wounds);
  if (wound_index == kNoMeleeWoundIndex) {
    outcome.status = MeleeStatus::Miss;
    return outcome;
  }

  // 5. Витал: кровопотеря первого тика и падение сознания от боли. Pain —
  //    сумма по всем ранам, как в entities::body.
  const Wound& created = health.wounds[wound_index];
  health.blood = clamp01(health.blood - created.bleeding * config.tick_seconds);

  float total_pain = 0.0f;
  for (const Wound& existing : health.wounds) {
    total_pain += existing.pain;
  }
  health.pain = clamp01(total_pain);
  health.consciousness =
      clamp01(health.consciousness - clamp01(config.consciousness_per_pain) * created.pain);

  outcome.status = parried ? MeleeStatus::Parried : MeleeStatus::Hit;
  outcome.hit = true;
  outcome.wound_part = part_id;
  outcome.tissue_layer = tissue_layer;
  outcome.wound_index = wound_index;
  return outcome;
}

MeleeOutcome resolve_melee(const MeleeAttack& attack, float distance_m, Health& health,
                           std::uint64_t seed, const MeleeConfig& config) {
  return resolve_melee(attack, distance_m, nullptr, health, seed, config);
}

} // namespace nd::combat
