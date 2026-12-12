#pragma once

// ---------------------------------------------------------------------------
// src/economy/market/contract_system.hpp — базовые контракты (M8-MARKET-01).
//
// Зона: src/economy/market/** (AGENTS.md §2). Контракт: contracts/economy.hpp.
//
// Базовая модель (docs/SPEC.md §14): контракты доставки, закупки и охраны.
// Контракт несёт вид, фракцию, награду (ItemStack), дедлайн (tick) и прогресс;
// ContractSystem хранит их в стабильном по id векторе, двигает progress и
// проверяет дедлайн/выдачу награды.
//
// Сознательно вне зоны этой задачи:
//   * фракционная симуляция (репутация, отношения, генерация предложений) —
//     отдельная задача;
//   * проверка содержимого ItemStack::reward и начисление предметов в мир —
//     это делает вызывающая сторона после успешного claim();
//   * караваны и маршруты — отдельная зона (caravans/trade).
//
// Идентификаторы стабильны: entries_ только растёт, id = 1-based индекс.
// Владение — вектор целиком принадлежит ContractSystem, утечек нет (RAII).
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <vector>

#include "contracts/economy.hpp"

namespace nd {
namespace market {

class ContractSystem {
public:
  using Id = std::uint32_t;
  static constexpr Id kInvalidId = 0;

  // Добавляет контракт с целевым прогрессом `required` (для Delivery/Purchase
  // это число единиц; для Escort — единицы escort-прогресса). Возвращает id.
  Id add(const Contract& contract, std::uint32_t required);

  // Заимствованный контракт по id; nullptr для kInvalidId/вне диапазона.
  const Contract* get(Id id) const noexcept;
  std::uint32_t required(Id id) const noexcept;

  // Продвигает прогресс, зажимая его в required. Возвращает true, когда
  // контракт стал выполнен. Для уже выданного/неизвестного id — false.
  bool advance(Id id, std::uint32_t units) noexcept;

  bool complete(Id id) const noexcept;
  // deadline == 0 — без срока (никогда не истекает).
  bool expired(Id id, Tick now) const noexcept;
  bool claimed(Id id) const noexcept;
  bool claimable(Id id, Tick now) const noexcept;

  // Выдаёт награду: true — контракт выполнен, не истёк и ещё не выдан.
  // Отметка claimed необратима; начисление reward — за вызывающей стороной.
  bool claim(Id id, Tick now) noexcept;

  std::size_t count() const noexcept {
    return entries_.size();
  }
  // Не выданы и не истекли на момент now.
  std::size_t active_count(Tick now) const noexcept;

private:
  struct Entry {
    Contract contract;
    std::uint32_t required = 0;
    bool claimed = false;
  };

  const Entry* entry(Id id) const noexcept;
  Entry* entry(Id id) noexcept;

  std::vector<Entry> entries_;
};

} // namespace market
} // namespace nd
