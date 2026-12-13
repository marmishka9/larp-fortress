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

// true, если часть разрушена: любая severed-рана или все живые слои имеют
// integrity не выше destroyed_integrity. Часть без слоёв (орган) разрушенной
// не считается, пока не отделена.
inline bool part_layers_destroyed(const BodyPart& part, const Health& health,
                                  float destroyed_integrity) noexcept {
  if (part_severed(health, part.id)) {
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
