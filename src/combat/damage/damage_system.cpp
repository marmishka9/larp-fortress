// src/combat/damage/damage_system.cpp — броня, пробитие и создание ран
// (M7-DAMAGE-01/02).
//
// Зона: src/combat/damage/** (AGENTS.md §2). Модель, единицы и граница с
// entities::body описаны в damage_system.hpp; здесь только реализация.
// apply() — горячий путь: линейный поиск части (десятки частей), слои брони
// (<= 4), фиксированные массивы; аллокаций нет, пока Health::wounds
// укладывается в capacity.

#include "damage_system.hpp"

#include <algorithm>
#include <array>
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

BodyPart* locate_part(Body& body, BodyPartId id) noexcept {
  for (BodyPart& part : body.parts) {
    if (part.id == id) {
      return &part;
    }
  }
  return nullptr;
}

// Суммарная толщина слоёв [0, layer] в метрах.
float layer_top(const BodyPart& part, std::uint8_t layer) noexcept {
  float top = 0.0f;
  const std::size_t limit =
      std::min<std::size_t>(std::min<std::size_t>(layer, part.tissue_count), kMaxTissueLayers);
  for (std::size_t i = 0; i <= limit; ++i) {
    top += part.tissues[i].thickness_m;
  }
  return top;
}

// Самый глубокий слой, которого достигает `depth` метров от поверхности.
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

// Профиль раны по типу: множители bleeding/pain/infection/nerve и флаги
// severed/arterial/fracture. Значения — боевая оценка (docs/SPEC.md §5.2,
// §12.2–12.4); абсолютные величины задаёт DamageConfig (bleeding_scale,
// reference_energy_j).
struct WoundProfile {
  float bleeding = 0.0f;
  float pain = 0.0f;
  float infection = 0.0f;
  float nerve = 0.0f;
  bool severable = false;
  bool arterial_capable = false;
  // Перелом v0.2 определён только для тупых/раздавливающих ран — ровно как
  // entities::body::has_fracture, иначе флаг DamageResult расходился бы с
  // канонической проверкой тела.
  bool fracture_capable = false;
};

constexpr std::size_t kProfileCount = static_cast<std::size_t>(WoundType::Count);

constexpr std::array<WoundProfile, kProfileCount> kProfiles{{
    /* Blunt     */ {0.05f, 0.50f, 0.00f, 0.20f, false, false, true},
    /* Cut       */ {1.00f, 0.80f, 0.05f, 0.30f, true, true, false},
    /* Stab      */ {0.80f, 0.70f, 0.08f, 0.35f, false, true, false},
    /* Gunshot   */ {1.60f, 1.00f, 0.10f, 0.50f, true, true, false},
    /* Burn      */ {0.10f, 1.00f, 0.10f, 0.30f, false, false, false},
    /* Frostbite */ {0.00f, 0.60f, 0.00f, 0.20f, false, false, false},
    /* Crush     */ {0.20f, 1.00f, 0.12f, 0.30f, true, false, true},
    /* Explosive */ {1.40f, 1.00f, 0.00f, 0.50f, true, true, false},
    /* Bite      */ {0.60f, 0.80f, 0.30f, 0.30f, true, true, false},
    /* Acid      */ {0.15f, 0.90f, 0.25f, 0.20f, false, false, false},
}};

const WoundProfile& profile_of(WoundType type) noexcept {
  const std::size_t index = static_cast<std::size_t>(type);
  return kProfiles[index < kProfileCount ? index : 0];
}

} // namespace

DamageClass damage_class_of(WoundType type) noexcept {
  switch (type) {
  case WoundType::Cut:
  case WoundType::Bite:
  case WoundType::Acid:
    return DamageClass::Cut;
  case WoundType::Stab:
  case WoundType::Gunshot:
    return DamageClass::Penetrating;
  case WoundType::Blunt:
  case WoundType::Burn:
  case WoundType::Frostbite:
  case WoundType::Crush:
  case WoundType::Explosive:
  case WoundType::Count:
    break;
  }
  return DamageClass::Blunt;
}

namespace {

// Слияние раны при переполнении: рана не вытесняет вектор в реаллокацию, а
// вливается в самый слабый слот (та же политика, что в entities::body).
void merge_wound(Wound& target, const Wound& incoming) noexcept {
  target.bleeding = clamp01(target.bleeding + incoming.bleeding);
  target.pain = std::max(target.pain, incoming.pain);
  target.infection = std::max(target.infection, incoming.infection);
  target.depth = std::max(target.depth, incoming.depth);
  target.size = std::max(target.size, incoming.size);
  target.nerve_damage = std::max(target.nerve_damage, incoming.nerve_damage);
  target.severed = target.severed || incoming.severed;
  target.arterial = target.arterial || incoming.arterial;
  target.type = incoming.type;
  target.part = incoming.part;
  target.tissue_layer = incoming.tissue_layer;
  target.created_tick = incoming.created_tick;
}

} // namespace

DamageSystem::DamageSystem() noexcept {
  reset_rng();
}

DamageSystem::DamageSystem(DamageConfig config, const Registry* registry) noexcept
    : config_(config), registry_(registry) {
  reset_rng();
}

float DamageSystem::material_hardness(DefId material) const noexcept {
  if (registry_ != nullptr && material != kInvalidDef) {
    const MaterialDef* def = registry_->material(material);
    if (def != nullptr) {
      return non_negative(def->hardness);
    }
  }
  return non_negative(config_.default_hardness);
}

void DamageSystem::reset_rng() noexcept {
  rng_.state = config_.rng_seed;
}

DamageResult DamageSystem::apply(const DamageEvent& event, Body& body, Health& health,
                                 ArmorSpec& armor, Tick tick) {
  DamageResult result;

  const DamageClass damage_class = damage_class_of(event.type);
  result.damage_class = damage_class;

  const float energy_in = non_negative(event.energy_j);
  const float penetration_in = clamp01(event.penetration);
  result.energy_in_j = energy_in;
  result.energy_out_j = energy_in;
  result.penetration_in = penetration_in;
  result.penetration_out = penetration_in;
  result.wound_type = event.type;

  if (!(energy_in > 0.0f)) {
    result.status = DamageStatus::NoImpact;
    return result;
  }

  BodyPart* part = locate_part(body, event.part);
  if (part == nullptr) {
    result.status = DamageStatus::NoBody;
    return result;
  }

  const BodyPartId part_id = part->id;
  const float part_size = part->size > 0.0f ? part->size : 1.0f;

  float energy_left = energy_in;
  float penetration_left = penetration_in;
  float absorbed_total = 0.0f;

  const std::size_t layer_limit = std::min<std::size_t>(armor.layer_count, kMaxArmorLayers);
  for (std::size_t i = 0; i < layer_limit; ++i) {
    ArmorLayer& layer = armor.layers[i];
    const float coverage = armor.coverage_of(i, part_id);
    if (!(coverage > 0.0f)) {
      continue; // слой не закрывает эту локацию
    }
    if (coverage < 1.0f && rng_.next_float() >= coverage) {
      continue; // частичное покрытие: бросок мимо слоя
    }

    const float integrity = clamp01(layer.integrity);
    const float hardness = material_hardness(layer.material);
    const float thickness_ratio =
        non_negative(layer.thickness_m) / std::max(config_.reference_thickness_m, 1e-6f);
    const float class_factor = layer.factor_of(damage_class);
    const float resistance =
        clamp01(clamp01(clamp01(hardness / std::max(config_.reference_hardness, 1e-6f)) *
                        clamp01(thickness_ratio)) *
                integrity * class_factor);

    const float absorbed_penetration = std::min(penetration_left, resistance);
    penetration_left = non_negative(penetration_left - absorbed_penetration);

    // Слой, который остановил удар, забирает всю оставшуюся энергию: за ним
    // ничего не летит. Иначе поглощает долю, равную resistance.
    const float absorb_fraction = penetration_left > 0.0f ? resistance : 1.0f;
    const float absorbed = non_negative(energy_left * clamp01(absorb_fraction));
    energy_left = non_negative(energy_left - absorbed);

    const float capacity =
        std::max(config_.min_layer_capacity_j, config_.armor_energy_capacity_j * thickness_ratio);
    if (absorbed > 0.0f) {
      layer.integrity = std::max(0.0f, integrity - absorbed / std::max(capacity, 1e-3f));
    }

    absorbed_total += absorbed;
    result.covered = true;
    ++result.layers_struck;

    ArmorLayerResult& record = result.layers[i];
    record.layer = static_cast<std::uint8_t>(i);
    record.struck = true;
    record.resistance = resistance;
    record.class_factor = class_factor;
    record.absorbed_j = absorbed;
    record.integrity = clamp01(layer.integrity);

    if (!(penetration_left > 0.0f)) {
      break; // удар остановлен этим слоем
    }
  }

  result.absorbed_j = absorbed_total;

  if (result.covered && !(penetration_left > 0.0f)) {
    // Пробития нет: в тело уходит только тупая травма от поглощённой энергии.
    result.stopped = true;
    result.energy_out_j = non_negative(absorbed_total * clamp01(config_.stop_blunt_fraction));
    result.penetration_out = 0.0f;
    result.wound_type = WoundType::Blunt;
  } else {
    result.energy_out_j = energy_left;
    result.penetration_out = penetration_left;
  }

  if (result.energy_out_j < config_.min_wound_energy_j) {
    result.status = result.stopped ? DamageStatus::Stopped : DamageStatus::NoImpact;
    return result;
  }

  if (config_.max_wounds == 0) {
    result.status = DamageStatus::WoundLimit;
    return result;
  }

  const float damage = clamp01(result.energy_out_j / std::max(config_.reference_energy_j, 1.0f));
  float depth =
      std::min(non_negative(result.penetration_out * config_.penetration_depth_m), part_size);
  if (!(depth > 0.0f)) {
    depth = 0.0f;
  }

  std::uint8_t reached = kNoTissueLayer;
  if (depth > 0.0f) {
    reached = deepest_layer(*part, depth);
    // Броня может только укоротить глубину: слой из события — верхняя граница
    // (combat уже локализовал попадание без учёта нашей брони).
    if (event.tissue_layer != kNoTissueLayer && reached != kNoTissueLayer) {
      reached = std::min(reached, event.tissue_layer);
    }
  }

  const WoundProfile& profile = profile_of(result.wound_type);
  const float severity = clamp01(damage * (0.3f + 0.7f * clamp01(depth / part_size)));

  const bool severed = profile.severable && part->parent != 0 &&
                       result.penetration_out >= config_.sever_penetration &&
                       damage >= config_.sever_energy_fraction &&
                       depth >= part_size * config_.sever_depth_fraction;

  // Перелом v0.2: тупая/раздавливающая рана дошла до структурного (последнего)
  // слоя части. `body::has_fracture` проверяет ровно это по Wound, поэтому флаг
  // результата и каноническая проверка тела не расходятся. Резервный путь —
  // часть без слоёв (тогда смотрим depth/size).
  const std::uint8_t structural_layer =
      part->tissue_count > 0 ? static_cast<std::uint8_t>(part->tissue_count - 1) : kNoTissueLayer;
  const bool reached_structure = structural_layer != kNoTissueLayer && reached != kNoTissueLayer &&
                                 reached >= structural_layer;
  const bool fracture = profile.fracture_capable && !severed &&
                        damage >= config_.fracture_min_damage &&
                        (reached_structure || depth >= part_size * config_.fracture_depth_fraction);

  const bool arterial = !severed && profile.arterial_capable &&
                        result.penetration_out >= config_.arterial_penetration &&
                        damage >= config_.arterial_damage &&
                        depth >= part_size * config_.arterial_depth_fraction;

  Wound wound;
  wound.type = result.wound_type;
  wound.part = part_id;
  wound.depth = depth;
  wound.size = std::min(part_size, part_size * (0.05f + 0.35f * damage));
  const float arterial_scale = arterial ? config_.arterial_multiplier : 1.0f;
  wound.bleeding = clamp01(profile.bleeding * severity * config_.bleeding_scale * arterial_scale);
  wound.pain = clamp01(profile.pain * severity);
  wound.infection = clamp01(profile.infection * severity);
  wound.created_tick = static_cast<std::uint32_t>(tick);
  wound.tissue_layer = reached;
  wound.severed = severed;
  wound.arterial = arterial;
  wound.nerve_damage = severed ? 1.0f : clamp01(profile.nerve * severity);
  if (severed) {
    wound.pain = std::max(wound.pain, 0.8f);
  }

  // Суммарная боль и (только при переполнении) слабейшая рана считаются одним
  // проходом: apply не делает второй цикл по wound vector в горячем пути.
  const bool at_capacity = static_cast<std::uint64_t>(health.wounds.size()) >=
                           static_cast<std::uint64_t>(config_.max_wounds);
  float pain_before = 0.0f;
  std::size_t weakest = kNoWoundIndex;
  float weakest_score = 0.0f;
  for (std::size_t i = 0; i < health.wounds.size(); ++i) {
    const Wound& existing = health.wounds[i];
    pain_before += existing.pain;
    if (at_capacity) {
      const float score = existing.pain + existing.bleeding;
      if (weakest == kNoWoundIndex || score < weakest_score) {
        weakest = i;
        weakest_score = score;
      }
    }
  }

  float pain_after = pain_before;
  if (!at_capacity) {
    health.wounds.push_back(wound);
    result.wound_index = health.wounds.size() - 1;
    pain_after += wound.pain;
  } else {
    if (weakest == kNoWoundIndex) {
      result.status = DamageStatus::WoundLimit;
      return result;
    }
    const float previous_pain = health.wounds[weakest].pain;
    merge_wound(health.wounds[weakest], wound);
    result.wound_index = weakest;
    pain_after = pain_before - previous_pain + health.wounds[weakest].pain;
  }

  // Разрушение слоёв тканей: внешние пробиты насквозь, целевой — на долю
  // толщины. Как и рана, это следствие попадания; лечение не делаем.
  if (reached != kNoTissueLayer) {
    const std::size_t limit = std::min<std::size_t>(
        std::min<std::size_t>(reached, part->tissue_count), kMaxTissueLayers - 1);
    for (std::size_t i = 0; i <= limit; ++i) {
      const float breach =
          (severed || i < reached)
              ? 1.0f
              : clamp01(depth / std::max(layer_top(*part, static_cast<std::uint8_t>(i)), 1e-6f));
      const float loss = breach * (0.5f + 0.5f * damage);
      part->tissues[i].integrity = std::max(0.0f, part->tissues[i].integrity - loss);
    }
  }
  if (severed) {
    const std::size_t limit = std::min<std::size_t>(part->tissue_count, kMaxTissueLayers);
    for (std::size_t i = 0; i < limit; ++i) {
      part->tissues[i].integrity = 0.0f;
    }
  }

  // Health: первый тик кровопотери и суммарная боль. Shock/consciousness —
  // time-domain витал, их пересчитывает тик entities::body.
  const Wound& created = health.wounds[result.wound_index];
  health.blood = clamp01(health.blood - created.bleeding * config_.tick_seconds);
  health.pain = clamp01(pain_after);

  result.applied = true;
  result.severed = severed;
  result.arterial = arterial;
  result.fracture = fracture;
  result.tissue_layer = created.tissue_layer;
  result.status = DamageStatus::Applied;
  return result;
}

DamageResult DamageSystem::apply(const DamageEvent& event, Body& body, Health& health, Tick tick) {
  ArmorSpec none;
  return apply(event, body, health, none, tick);
}

} // namespace nd::combat
