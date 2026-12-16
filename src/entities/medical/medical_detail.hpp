#pragma once

// ---------------------------------------------------------------------------
// src/entities/medical/medical_detail.hpp — внутренние хелперы медицины
// (задача M7-MED-01).
//
// Зона: src/entities/medical/** (AGENTS.md §2). Заголовок приватный для зоны:
// он не публикует API, а повторяет адресацию частей тела по контрактным
// Body/Health. Дублирование с entities::body сознательное: межмодульные
// включения src/<module>/** запрещены (AGENTS.md §2), а контракт не даёт
// готовых find_part/part_destroyed. Семантика совпадает с
// entities::body::body_factory, чтобы два независимых модуля трактовали
// отделение и разрушение частей одинаково.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>

#include "contracts/data.hpp"
#include "contracts/entities.hpp"

namespace nd::medical::detail {

// 0..1 с отсечением NaN (как в остальных системах проекта).
inline float clamp01(float value) noexcept {
  if (!(value > 0.0f)) {
    return 0.0f;
  }
  return value > 1.0f ? 1.0f : value;
}

inline std::uint32_t function_bit(BodyFunction function) noexcept {
  return static_cast<std::uint32_t>(function);
}

// Доля `metres` от размера части (0..1). Без части или размера — 0. Повторяет
// body_factory::fraction_of_part, чтобы риск шрама совпадал с body-зоной.
inline float fraction_of_part(const BodyPart* part, float metres) noexcept {
  if (part == nullptr || !(part->size > 0.0f) || !(metres > 0.0f)) {
    return 0.0f;
  }
  return clamp01(metres / part->size);
}

// true, если слой структурный: последний живой слой части (кость в v0.1).
inline bool structural_layer(const BodyPart* part, std::uint8_t layer) noexcept {
  return part != nullptr && part->tissue_count > 0 && layer != kNoTissueLayer &&
         static_cast<std::uint32_t>(layer) + 1 >= part->tissue_count;
}

// Поиск части по BodyPart::id. Линейный: план человека — десятки частей, а
// карты id->index в контракте нет. nullptr — части нет.
inline const BodyPart* find_part(const Body& body, BodyPartId id) noexcept {
  for (const BodyPart& part : body.parts) {
    if (part.id == id) {
      return &part;
    }
  }
  return nullptr;
}

// true, если на части есть severed-рана.
inline bool part_severed(const Health& health, BodyPartId id) noexcept {
  for (const Wound& wound : health.wounds) {
    if (wound.part == id && wound.severed) {
      return true;
    }
  }
  return false;
}

// true, если часть отделена сама или отделён любой её предок. Повторяет
// body::part_detached (src/entities/body/body_factory.cpp:176): ампутация
// промежуточной не-vital части отделяет и жизненно важный орган-ребёнок.
// Цикл в parent (битый план) ограничен глубиной Body::parts.size() и
// трактуется как «не отделена».
inline bool part_detached(const Body& body, const Health& health, BodyPartId id) noexcept {
  BodyPartId current = id;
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

// true, если часть разрушена: отделена (сама или предок) или все живые слои
// имеют integrity не выше destroyed_integrity. Часть без слоёв (орган)
// разрушенной не считается, пока не отделена.
inline bool part_layers_destroyed(const Body& body, const BodyPart& part, const Health& health,
                                  float destroyed_integrity) noexcept {
  if (part_detached(body, health, part.id)) {
    return true;
  }
  if (part.tissue_count == 0) {
    return false;
  }
  for (std::size_t i = 0; i < part.tissue_count; ++i) {
    if (part.tissues[i].integrity > destroyed_integrity) {
      return false;
    }
  }
  return true;
}

} // namespace nd::medical::detail
