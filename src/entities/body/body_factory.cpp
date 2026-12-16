#include "body_factory.hpp"

#include <algorithm>
#include <array>

namespace nd::body {
namespace {

constexpr std::uint32_t function_bit(BodyFunction function) noexcept {
  return static_cast<std::uint32_t>(function);
}

// Стабильная сортировка слоёв по TissueTemplateRef::order (снаружи внутрь).
// Массив фиксированной ёмкости: без аллокаций, порядок равных order сохранён.
void sort_tissue_refs(std::array<const TissueTemplateRef*, kMaxTissueLayers>& refs,
                      std::size_t count) noexcept {
  for (std::size_t i = 1; i < count; ++i) {
    const TissueTemplateRef* key = refs[i];
    std::size_t j = i;
    while (j > 0 && refs[j - 1]->order > key->order) {
      refs[j] = refs[j - 1];
      --j;
    }
    refs[j] = key;
  }
}

float sanitized_thickness(float metres) noexcept {
  return metres > 0.0f ? metres : 0.0f;
}

float clamp01(float value) noexcept {
  if (!(value > 0.0f)) { // отсекает и NaN
    return 0.0f;
  }
  return value > 1.0f ? 1.0f : value;
}

// Доля `metres` от размера части (0..1). Без части или размера — 0.
float fraction_of_part(const BodyPart* part, float metres) noexcept {
  if (part == nullptr || !(part->size > 0.0f) || !(metres > 0.0f)) {
    return 0.0f;
  }
  return clamp01(metres / part->size);
}

// true, если слой структурный (последний живой слой части: кость в v0.1).
bool structural_layer(const BodyPart* part, std::uint8_t layer) noexcept {
  return part != nullptr && part->tissue_count > 0 && layer != kNoTissueLayer &&
         layer + 1 >= part->tissue_count;
}

void fill_fast_tissues(const BodyPartDef& def, BodyPart& part) noexcept {
  part.tissue_count = kDefaultTissueLayerCount;
  for (std::size_t i = 0; i < kDefaultTissueLayerCount; ++i) {
    part.tissues[i].thickness_m = sanitized_thickness(def.fast_tissue_thickness_m[i]);
    part.tissues[i].integrity = 1.0f;
  }
}

void fill_relative_tissues(const BodyPartDef& def, BodyPart& part) noexcept {
  std::array<const TissueTemplateRef*, kMaxTissueLayers> refs{};
  const std::size_t count = std::min(def.tissues.size(), kMaxTissueLayers);
  for (std::size_t i = 0; i < count; ++i) {
    refs[i] = &def.tissues[i];
  }
  sort_tissue_refs(refs, count);

  part.tissue_count = static_cast<std::uint8_t>(count);
  for (std::size_t i = 0; i < count; ++i) {
    const float relative = refs[i]->thickness_relative;
    part.tissues[i].thickness_m =
        sanitized_thickness(relative * def.relative_size * kRelativeTissueScaleM);
    part.tissues[i].integrity = 1.0f;
  }
}

} // namespace

Body build_body(const BodyPlanDef& plan, BodyBuildReport* report) {
  BodyBuildReport local;
  BodyBuildReport& stats = report != nullptr ? *report : local;

  Body body;
  body.plan = plan.id;
  body.parts.reserve(plan.parts.size());

  for (const BodyPartDef& def : plan.parts) {
    if (def.id == 0 || find_part(body, def.id) != nullptr) {
      ++stats.duplicate_parts;
      stats.ok = false;
      continue;
    }

    BodyPart part;
    part.id = def.id;
    part.parent = def.parent;
    part.size = def.relative_size > 0.0f ? def.relative_size : 1.0f;
    part.functions = def.functions;
    part.vital = def.vital;

    if (def.has_fast_tissues) {
      fill_fast_tissues(def, part);
    } else if (!def.tissues.empty()) {
      if (def.tissues.size() > kMaxTissueLayers) {
        ++stats.overfull_tissues;
        stats.ok = false;
      }
      fill_relative_tissues(def, part);
    } else {
      part.tissue_count = 0;
      ++stats.empty_tissues;
    }

    body.parts.push_back(part);
  }

  // Родители проверяются после сборки: план может ссылаться на часть,
  // объявленную ниже. Часть с parent == своему id тоже битая.
  for (BodyPart& part : body.parts) {
    if (part.parent == 0) {
      continue;
    }
    const BodyPart* parent = find_part(body, part.parent);
    if (parent == nullptr || parent->id == part.id) {
      part.parent = 0;
      ++stats.unknown_parents;
      stats.ok = false;
    }
  }

  stats.parts = static_cast<std::uint32_t>(body.parts.size());
  return body;
}

const BodyPart* find_part(const Body& body, BodyPartId id) noexcept {
  for (const BodyPart& part : body.parts) {
    if (part.id == id) {
      return &part;
    }
  }
  return nullptr;
}

BodyPart* find_part(Body& body, BodyPartId id) noexcept {
  for (BodyPart& part : body.parts) {
    if (part.id == id) {
      return &part;
    }
  }
  return nullptr;
}

std::size_t find_part_index(const Body& body, BodyPartId id) noexcept {
  for (std::size_t i = 0; i < body.parts.size(); ++i) {
    if (body.parts[i].id == id) {
      return i;
    }
  }
  return kInvalidPartIndex;
}

bool tissue_layer_valid(const BodyPart& part, std::uint8_t layer) noexcept {
  return layer < part.tissue_count;
}

bool part_severed(const Health& health, BodyPartId id) noexcept {
  for (const Wound& wound : health.wounds) {
    if (wound.part == id && wound.severed) {
      return true;
    }
  }
  return false;
}

bool part_detached(const Body& body, const Health& health, BodyPartId id) noexcept {
  BodyPartId current = id;
  // Ограничение глубины защищает от цикла parent в битом плане.
  for (std::size_t depth = 0; depth <= body.parts.size(); ++depth) {
    const BodyPart* part = find_part(body, current);
    if (part == nullptr) {
      return false;
    }
    if (part_severed(health, part->id)) {
      return true;
    }
    if (part->parent == 0 || part->parent == part->id) {
      return false;
    }
    current = part->parent;
  }
  return false;
}

bool part_destroyed(const Body& body, const Health& health, BodyPartId id,
                    float destroyed_integrity) noexcept {
  const BodyPart* part = find_part(body, id);
  if (part == nullptr) {
    return false;
  }
  if (part_severed(health, id)) {
    return true;
  }
  if (part->tissue_count == 0) {
    return false;
  }
  for (std::size_t i = 0; i < part->tissue_count; ++i) {
    if (part->tissues[i].integrity > destroyed_integrity) {
      return false;
    }
  }
  return true;
}

// --- Шрамы (M43-BODY-01) ---------------------------------------------------

const Scar* find_scar(std::span<const Scar> scars, BodyPartId part) noexcept {
  for (const Scar& scar : scars) {
    if (scar.part == part) {
      return &scar;
    }
  }
  return nullptr;
}

float scar_penalty(std::span<const Scar> scars, BodyPartId part) noexcept {
  float penalty = 0.0f;
  for (const Scar& scar : scars) {
    if (scar.part == part) {
      penalty += clamp01(scar.severity);
    }
  }
  // Кап 0.5 (D-015, кноб scar_max_penalty01): сумма severity не опускает
  // живую часть ниже 0.5 — функции Grip/Movement не теряются от шрамов.
  return penalty > kScarMaxPenalty ? kScarMaxPenalty : penalty;
}

bool leaves_scar(const Body& body, const Wound& wound, const ScarRules& rules) noexcept {
  if (wound.severed) {
    return false; // отделённой части шрам не нужен: её уже нет
  }
  const BodyPart* part = find_part(body, wound.part);
  if (part == nullptr) {
    return false;
  }
  if (structural_layer(part, wound.tissue_layer)) {
    return true; // перелом: рана дошла до кости/структурного слоя
  }
  return fraction_of_part(part, wound.depth) >= rules.depth_fraction ||
         fraction_of_part(part, wound.size) >= rules.size_fraction;
}

float scar_severity(const Body& body, const Wound& wound, const ScarRules& rules) noexcept {
  const BodyPart* part = find_part(body, wound.part);
  if (part == nullptr) {
    return 0.0f;
  }
  const float depth = fraction_of_part(part, wound.depth);
  const float size = fraction_of_part(part, wound.size);
  const float floor = clamp01(rules.severity_floor);
  return clamp01(floor + (1.0f - floor) * 0.5f * (depth + size));
}

bool add_scar(std::vector<Scar>& scars, BodyPartId part, float severity, WoundType source,
              std::uint8_t tissue_layer) {
  const float add = clamp01(severity);
  for (Scar& scar : scars) {
    if (scar.part != part) {
      continue;
    }
    const float sum = clamp01(scar.severity) + add;
    // Кап 0.5 (D-015): существующий шрам усиливается не выше kScarMaxPenalty.
    scar.severity = sum > kScarMaxPenalty ? kScarMaxPenalty : sum;
    if (tissue_layer != kNoTissueLayer &&
        (scar.tissue_layer == kNoTissueLayer || tissue_layer > scar.tissue_layer)) {
      scar.tissue_layer = tissue_layer;
    }
    return false;
  }
  Scar scar;
  scar.part = part;
  scar.severity = add > kScarMaxPenalty ? kScarMaxPenalty : add;
  scar.source = source;
  scar.tissue_layer = tissue_layer;
  scar.permanent = true;
  scars.push_back(scar);
  return true;
}

float part_efficiency(const Body& body, const Health& health, std::span<const Scar> scars,
                      BodyPartId id) noexcept {
  if (find_part(body, id) == nullptr) {
    return 0.0f;
  }
  // Нулевая эффективность — только ампутация/некроз. Сумма шрамов капается в
  // kScarMaxPenalty = 0.5 (D-004/D-015), поэтому живая часть сохраняет
  // эффективность >= 0.5 и функции Grip/Movement не теряет.
  if (part_detached(body, health, id) || part_destroyed(body, health, id)) {
    return 0.0f;
  }
  return std::max(1.0f - kScarMaxPenalty, 1.0f - scar_penalty(scars, id));
}

float function_efficiency(const Body& body, const Health& health, std::span<const Scar> scars,
                          BodyFunction function) noexcept {
  const std::uint32_t bit = function_bit(function);
  float best = 0.0f;
  for (const BodyPart& part : body.parts) {
    if ((part.functions & bit) == 0) {
      continue;
    }
    const float efficiency = part_efficiency(body, health, scars, part.id);
    if (efficiency > best) {
      best = efficiency;
    }
  }
  return best;
}

std::uint32_t effective_functions(const Body& body, const Health& health,
                                  std::span<const Scar> scars, float min_efficiency) noexcept {
  std::uint32_t mask = 0;
  for (const BodyPart& part : body.parts) {
    if (part_efficiency(body, health, scars, part.id) >= min_efficiency) {
      mask |= part.functions;
    }
  }
  return mask;
}

int function_count(const Body& body, const Health& health, std::span<const Scar> scars,
                   BodyFunction function, float min_efficiency) noexcept {
  const std::uint32_t bit = function_bit(function);
  int count = 0;
  for (const BodyPart& part : body.parts) {
    if ((part.functions & bit) == 0) {
      continue;
    }
    if (part_efficiency(body, health, scars, part.id) >= min_efficiency) {
      ++count;
    }
  }
  return count;
}

bool part_destroyed(const Body& body, const Health& health, std::span<const Scar> scars,
                    BodyPartId id, float destroyed_integrity, float lost_efficiency) noexcept {
  if (find_part(body, id) == nullptr) {
    return false;
  }
  if (part_destroyed(body, health, id, destroyed_integrity)) {
    return true;
  }
  const float efficiency = part_efficiency(body, health, scars, id);
  if (lost_efficiency > 0.0f) {
    // Совпадает с effective_functions: функция есть, пока efficiency >= порога.
    return efficiency < lost_efficiency;
  }
  return efficiency <= 0.0f; // нулевая эффективность нерабочая всегда
}

// Версии без шрамов: пустой список даёт эффективность 1 у целой части и 0 у
// отделённой/разрушенной, поэтому поведение совпадает с v0.1.
std::uint32_t effective_functions(const Body& body, const Health& health) noexcept {
  return effective_functions(body, health, {}, kScarFunctionLostEfficiency);
}

int function_count(const Body& body, const Health& health, BodyFunction function) noexcept {
  return function_count(body, health, {}, function, kScarFunctionLostEfficiency);
}

bool has_fracture(const Body& body, const Health& health, BodyPartId id) noexcept {
  const BodyPart* part = find_part(body, id);
  if (part == nullptr || part->tissue_count == 0) {
    return false;
  }
  const std::uint8_t structural = static_cast<std::uint8_t>(part->tissue_count - 1);
  for (const Wound& wound : health.wounds) {
    if (wound.part != id || wound.severed) {
      continue;
    }
    if (wound.type != WoundType::Blunt && wound.type != WoundType::Crush) {
      continue;
    }
    if (wound.tissue_layer != kNoTissueLayer && wound.tissue_layer >= structural) {
      return true;
    }
  }
  return false;
}

} // namespace nd::body
