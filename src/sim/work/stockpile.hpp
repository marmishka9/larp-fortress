#pragma once

// ---------------------------------------------------------------------------
// src/sim/work/stockpile.hpp — склад для переноски и стройки (M4-WORK-01).
//
// Зона: src/sim/work/**. Контракт: include/contracts/data.hpp (ItemStack).
//
// Склад — это упрощённая модель «зоны хранения»: позиция на карте и плотный
// список стеков. Ленты и стеллажи появятся в industry; sim нужен ровно один
// интерфейс: «сколько предметов», «взять N», «положить стек». Стеки
// объединяются по (def, material, quality, durability, record); count всегда
// ≤ 255, потому что это поле ItemStack.
//
// Владение: Stockpile — обычный value-объект, который держит владелец
// (тест, WorkSystem через ConstructionSystem, HaulSystem через указатель).
// Системы только заимствуют его и не освобождают.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <vector>

#include "contracts/core.hpp"
#include "contracts/data.hpp"
#include "contracts/world.hpp"

namespace nd {
namespace work {

class Stockpile {
public:
  Stockpile() = default;
  explicit Stockpile(Vec3i pos, std::size_t max_stacks = 0);

  Vec3i pos() const noexcept {
    return pos_;
  }
  void set_pos(Vec3i pos) noexcept {
    pos_ = pos;
  }

  // 0 = без ограничения на число стеков.
  std::size_t max_stacks() const noexcept {
    return max_stacks_;
  }
  void set_max_stacks(std::size_t max_stacks) noexcept {
    max_stacks_ = max_stacks;
  }

  // Кладёт стек, при необходимости разбивая/объединяя по 255. false — нет
  // места и слить целиком нельзя. Частичное добавление возвращает true.
  bool add(const ItemStack& stack);

  // Списывает ровно `count` единиц предмета `def`. Если суммарно меньше —
  // возвращает false и НИЧЕГО не меняет (атомарно). `out` получает count и
  // метаданные первого списанного стека.
  bool take(DefId def, std::uint16_t count, ItemStack& out);

  // Суммарное количество предмета `def` по всем стекам.
  std::uint32_t count_of(DefId def) const noexcept;

  std::size_t stack_count() const noexcept {
    return stacks_.size();
  }
  bool empty() const noexcept {
    return stacks_.empty();
  }

  const std::vector<ItemStack>& stacks() const noexcept {
    return stacks_;
  }
  void clear() noexcept {
    stacks_.clear();
  }

private:
  Vec3i pos_{};
  std::size_t max_stacks_ = 0;
  std::vector<ItemStack> stacks_;
};

} // namespace work
} // namespace nd
