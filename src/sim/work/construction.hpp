#pragma once

// ---------------------------------------------------------------------------
// src/sim/work/construction.hpp — стоимость, прогресс и снос (M4-WORK-01).
//
// Зона: src/sim/work/**. Контракт: include/contracts/world.hpp.
//
// ConstructionSystem — тонкий бухгалтер материалов вокруг склада:
//   * affordable() — хватает ли предметов на BuildSpec;
//   * consume()/refund() — списать/вернуть ровно item_count единиц;
//   * place()/remove() — записать/очистить тайл; при сносе вернуть материалы
//     только за тайл, помеченный kTileFlagPlayerBuilt (природное — без возврата).
//
// Почему отдельно от WorkSystem: отмена постройки обязана вернуть материалы,
// а снос — забрать их в склад. Обе операции должны быть атомарны и тестируемы
// без рабочих, тиков и доски работ.
// ---------------------------------------------------------------------------

#include <cstdint>

#include "contracts/core.hpp"
#include "contracts/world.hpp"
#include "work_types.hpp"

namespace nd {
namespace work {

class Stockpile;

// Записывает постройку в тайл (wall/floor/door/...) и ставит бит
// kTileFlagPlayerBuilt. false — координаты вне мира. Не трогает склад:
// материал списывается/возвращается отдельно.
bool place_tile(World& world, Vec3i target, const BuildSpec& spec);

// Очищает тайл до пустого (type = kTileTypeEmpty, flags = 0), в том числе
// снимает kTileFlagPlayerBuilt. false — вне мира.
bool clear_tile(World& world, Vec3i target);

// Сбор урожая (M46-WORK-01): грядка не сносится, а остаётся возделанным полом.
// Тайл становится kTileTypeFloor с material = 0 и снятыми флагами — после
// сбора повторно farm-назначение на него не создаётся (материала культуры
// больше нет), но место под следующую посадку сохраняется.
bool harvest_tile(World& world, Vec3i target);

class ConstructionSystem {
public:
  ConstructionSystem() = default;
  explicit ConstructionSystem(Stockpile* store) : store_(store) {}

  void set_store(Stockpile* store) noexcept {
    store_ = store;
  }
  Stockpile* store() const noexcept {
    return store_;
  }

  // Хватает ли на складе item_count единиц item. Нулевая цена — всегда true;
  // если цена ненулевая, а склада нет — false.
  bool affordable(const BuildSpec& spec) const noexcept;

  // Списывает цену. true — списано (в том числе при нулевой цене); false —
  // не хватает и склад не изменён.
  bool consume(const BuildSpec& spec);

  // Возвращает цену на склад. true — положено (или цена нулевая).
  bool refund(const BuildSpec& spec) const;

  // Ставит постройку и НЕ списывает материалы (цена уже списана вызывающим).
  bool place(World& world, Vec3i target, const BuildSpec& spec) const;

  // Сносит тайл и снимает kTileFlagPlayerBuilt. Возвращает item/material/
  // item_count в склад только если тайл был построен игроком; природная стена
  // очищается без возврата. false — тайл вне мира или уже пуст.
  bool remove(World& world, Vec3i target, const BuildSpec& spec) const;

private:
  Stockpile* store_ = nullptr; // borrowed; владелец — вызывающий
};

} // namespace work
} // namespace nd
