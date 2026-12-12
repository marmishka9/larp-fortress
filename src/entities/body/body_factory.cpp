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

std::uint32_t effective_functions(const Body& body, const Health& health) noexcept {
  std::uint32_t mask = 0;
  for (const BodyPart& part : body.parts) {
    if (part_detached(body, health, part.id)) {
      continue;
    }
    if (part_destroyed(body, health, part.id)) {
      continue;
    }
    mask |= part.functions;
  }
  return mask;
}

int function_count(const Body& body, const Health& health, BodyFunction function) noexcept {
  const std::uint32_t bit = function_bit(function);
  int count = 0;
  for (const BodyPart& part : body.parts) {
    if ((part.functions & bit) == 0) {
      continue;
    }
    if (part_detached(body, health, part.id) || part_destroyed(body, health, part.id)) {
      continue;
    }
    ++count;
  }
  return count;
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
