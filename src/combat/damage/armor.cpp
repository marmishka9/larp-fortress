// src/combat/damage/armor.cpp — слои и покрытие брони (M7-DAMAGE-01).
//
// Зона: src/combat/damage/** (AGENTS.md §2). Модель и единицы описаны в
// armor.hpp; здесь только операции над фиксированными массивами.

#include "armor.hpp"

#include <algorithm>

namespace nd::combat {
namespace {

float clamp01(float value) noexcept {
  if (!(value > 0.0f)) { // отсекает и NaN
    return 0.0f;
  }
  return value > 1.0f ? 1.0f : value;
}

float clamp_thickness(float value) noexcept {
  if (!(value > 0.0f)) { // NaN и отрицательная толщина -> 0
    return 0.0f;
  }
  return value;
}

bool is_nan(float value) noexcept {
  return !(value >= 0.0f) && !(value <= 0.0f);
}

float clamp_factor(float value) noexcept {
  if (is_nan(value) || value < 0.0f) {
    return 0.0f;
  }
  return value > kMaxClassResistanceFactor ? kMaxClassResistanceFactor : value;
}

} // namespace

float ArmorLayer::factor_of(DamageClass klass) const noexcept {
  const std::size_t index = damage_class_index(klass);
  return clamp_factor(class_resistance[index]);
}

bool ArmorLayer::set_factor(DamageClass klass, float factor) noexcept {
  if (is_nan(factor)) {
    return false;
  }
  class_resistance[damage_class_index(klass)] = clamp_factor(factor);
  return true;
}

bool ArmorSpec::add_layer(const ArmorLayer& layer) noexcept {
  const std::size_t limit = std::min<std::size_t>(layer_count, kMaxArmorLayers);
  if (limit >= kMaxArmorLayers) {
    return false;
  }
  if (is_nan(layer.coverage)) {
    return false;
  }

  ArmorLayer stored = layer;
  stored.material = layer.material;
  stored.thickness_m = clamp_thickness(layer.thickness_m);
  stored.coverage = clamp01(layer.coverage);
  stored.integrity = clamp01(layer.integrity);
  for (std::size_t i = 0; i < kDamageClassCount; ++i) {
    // NaN в дефе не должен протекать в горячий путь: трактуем как прежнее
    // поведение (1.0), а остальное клампим.
    stored.class_resistance[i] =
        is_nan(layer.class_resistance[i]) ? 1.0f : clamp_factor(layer.class_resistance[i]);
  }

  layers[limit] = stored;
  layer_count = static_cast<std::uint8_t>(limit + 1);
  return true;
}

void ArmorSpec::clear_layers() noexcept {
  for (std::size_t i = 0; i < kMaxArmorLayers; ++i) {
    layers[i] = ArmorLayer{};
  }
  layer_count = 0;
}

void ArmorSpec::clear() noexcept {
  clear_layers();
  for (std::size_t i = 0; i < kMaxPartCoverage; ++i) {
    coverage_overrides[i] = PartCoverage{};
  }
  coverage_override_count = 0;
}

bool ArmorSpec::set_part_coverage(BodyPartId part, float coverage) noexcept {
  if (part == 0) {
    return false;
  }
  if (is_nan(coverage)) {
    return false;
  }
  const float value = clamp01(coverage);

  const std::size_t count = std::min<std::size_t>(coverage_override_count, kMaxPartCoverage);
  for (std::size_t i = 0; i < count; ++i) {
    if (coverage_overrides[i].part == part) {
      coverage_overrides[i].coverage = value;
      return true;
    }
  }
  if (count >= kMaxPartCoverage) {
    return false;
  }
  coverage_overrides[count] = PartCoverage{part, value};
  coverage_override_count = static_cast<std::uint8_t>(count + 1);
  return true;
}

bool ArmorSpec::set_layer_factor(std::size_t layer_index, DamageClass klass,
                                 float factor) noexcept {
  if (layer_index >= std::min<std::size_t>(layer_count, kMaxArmorLayers)) {
    return false;
  }
  return layers[layer_index].set_factor(klass, factor);
}

float ArmorSpec::part_coverage_of(BodyPartId part) const noexcept {
  const std::size_t count = std::min<std::size_t>(coverage_override_count, kMaxPartCoverage);
  for (std::size_t i = 0; i < count; ++i) {
    if (coverage_overrides[i].part == part) {
      return coverage_overrides[i].coverage;
    }
  }
  return 1.0f;
}

float ArmorSpec::coverage_of(std::size_t layer_index, BodyPartId part) const noexcept {
  if (layer_index >= std::min<std::size_t>(layer_count, kMaxArmorLayers)) {
    return 0.0f;
  }
  return clamp01(layers[layer_index].coverage * part_coverage_of(part));
}

float ArmorSpec::total_thickness_m() const noexcept {
  float total = 0.0f;
  const std::size_t limit = std::min<std::size_t>(layer_count, kMaxArmorLayers);
  for (std::size_t i = 0; i < limit; ++i) {
    total += layers[i].thickness_m;
  }
  return total;
}

} // namespace nd::combat
