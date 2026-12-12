#pragma once

// ---------------------------------------------------------------------------
// src/combat/damage/armor.hpp — броня: слои, материал/толщина, покрытие
// локации (задача M7-DAMAGE-01).
//
// Зона: src/combat/damage/** (AGENTS.md §2). Контракты
// include/contracts/{combat,entities,data}.hpp не меняются: броня описана
// модульными типами зоны, потому что в контрактах v0.2 её нет.
//
// Модель (docs/SPEC.md §12.2 «Броня: слои, покрытие, пробитие, рикошет,
// деградация»):
//   * ArmorSpec — набор слоёв от внешнего к внутреннему (порядок add_layer);
//     надетый бронежилет строится снаружи внутрь, и попадание проходит слои
//     именно в этом порядке;
//   * слой знает материал (DefId в пространстве DefKind::Material), толщину в
//     метрах и покрытие локации 0..1. Материал даёт твёрдость (MaterialDef::
//     hardness), толщина — масштаб сопротивления; вместе они дают resistance
//     0..1, которую считает DamageSystem (armor.hpp остаётся данными);
//   * покрытие зависит от локации: у жилета torso закрыт, голова — нет.
//     Поэтому слой несёт базовое покрытие, а ArmorSpec — переопределения по
//     BodyPartId (`set_part_coverage`). Итоговое покрытие слоя — произведение
//     базового и переопределения: 0 у части отключает слой целиком;
//   * `integrity` 0..1 — состояние слоя: он деградирует от поглощённой
//     энергии (считает DamageSystem), при 0 слой больше не держит удар. Это
//     runtime-состояние, поэтому ArmorSpec изменяемый (mutable) и передаётся
//     в DamageSystem::apply по ссылке;
//   * ёмкости фиксированные: слой не аллоцирует, ArmorSpec копируется
//     тривиально и годится для надетого снаряжения без кучи.
//
// Единицы: метры, доли 0..1, джоули — как в контрактах.
// ---------------------------------------------------------------------------

#include <array>
#include <cstddef>
#include <cstdint>

#include "contracts/core.hpp"

namespace nd::combat {

// Максимум слоёв надетой брони. Слои физически тонкие (куртка + пластина +
// подкладка), поэтому четырёх хватает; больше — уже не «носимая» броня.
inline constexpr std::size_t kMaxArmorLayers = 4;

// Максимум переопределений покрытия по частям тела (торс, голова, руки, ноги,
// кисти, стопы — 16 с запасом на кибернетику/протезы).
inline constexpr std::size_t kMaxPartCoverage = 16;

// Один слой брони.
//
// `material` — MaterialDef id (0 = «без материала»: DamageSystem берёт
// твёрдость по умолчанию из DamageConfig::default_hardness).
// `thickness_m` — толщина слоя, метры.
// `coverage` — базовая доля локации, которую слой закрывает (0..1).
// `integrity` — остаток прочности слоя (0..1); не лечится, только падает.
struct ArmorLayer {
  DefId material = kInvalidDef;
  float thickness_m = 0.0f;
  float coverage = 1.0f;
  float integrity = 1.0f;
};

// Переопределение покрытия для одной части тела.
struct PartCoverage {
  BodyPartId part = 0;
  float coverage = 0.0f;
};

// Надетый комплект брони: слои снаружи внутрь + покрытие по локациям.
//
// Покрытие слоя для части: layer.coverage * part_coverage_of(part).
// Если переопределения для части нет, part_coverage_of возвращает 1.0 —
// «базовое покрытие слоя не ограничено локацией».
struct ArmorSpec {
  std::array<ArmorLayer, kMaxArmorLayers> layers{};
  std::uint8_t layer_count = 0;
  std::array<PartCoverage, kMaxPartCoverage> coverage_overrides{};
  std::uint8_t coverage_override_count = 0;

  // Добавляет слой следующим (внутрь предыдущих). false — нет места или
  // толщина/покрытие испорчены (NaN, отрицательные). Поля чистятся до 0..1.
  bool add_layer(const ArmorLayer& layer) noexcept;

  // Убирает все слои; переопределения покрытия остаются.
  void clear_layers() noexcept;

  // Полный сброс: слои и покрытия.
  void clear() noexcept;

  // Задаёт (или обновляет) покрытие для части. false — часть 0, покрытие
  // испорчено (NaN) или таблица переполнена.
  bool set_part_coverage(BodyPartId part, float coverage) noexcept;

  // Покрытие комплекта для части: 0..1, 1.0 если переопределения нет.
  float part_coverage_of(BodyPartId part) const noexcept;

  // Итоговое покрытие слоя `layer_index` для части `part`: 0..1.
  float coverage_of(std::size_t layer_index, BodyPartId part) const noexcept;

  // Суммарная толщина слоёв, метры (для отладки/тестов).
  float total_thickness_m() const noexcept;

  bool empty() const noexcept {
    return layer_count == 0;
  }
};

} // namespace nd::combat
