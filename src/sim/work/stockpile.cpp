// src/sim/work/stockpile.cpp — склад переноски/стройки (M4-WORK-01).
//
// Зона: src/sim/work/**. Никаких аллокаций в горячем пути, кроме роста вектора
// при первом добавлении; take/erase работают по плотному массиву стеков.

#include "stockpile.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace nd {
namespace work {

namespace {

constexpr std::uint32_t kMaxStackCount = 255;

bool same_kind(const ItemStack& a, const ItemStack& b) noexcept {
  return a.def == b.def && a.material == b.material && a.quality == b.quality &&
         a.durability == b.durability && a.record == b.record;
}

} // namespace

Stockpile::Stockpile(Vec3i pos, std::size_t max_stacks) : pos_(pos), max_stacks_(max_stacks) {}

bool Stockpile::add(const ItemStack& stack) {
  if (stack.count == 0) {
    return false;
  }
  for (ItemStack& existing : stacks_) {
    if (!same_kind(existing, stack)) {
      continue;
    }
    const std::uint32_t total =
        static_cast<std::uint32_t>(existing.count) + static_cast<std::uint32_t>(stack.count);
    if (total <= kMaxStackCount) {
      existing.count = static_cast<std::uint8_t>(total);
      return true;
    }
    const std::uint32_t room = kMaxStackCount - static_cast<std::uint32_t>(existing.count);
    if (room == 0) {
      continue;
    }
    existing.count = static_cast<std::uint8_t>(kMaxStackCount);
    ItemStack rest = stack;
    rest.count = static_cast<std::uint8_t>(static_cast<std::uint32_t>(stack.count) - room);
    return add(rest);
  }
  if (max_stacks_ != 0 && stacks_.size() >= max_stacks_) {
    return false;
  }
  stacks_.push_back(stack);
  return true;
}

bool Stockpile::take(DefId def, std::uint16_t count, ItemStack& out) {
  // ItemStack::count — один байт; один вызов не может вернуть больше 255.
  if (count == 0 || count > 255 || def == 0) {
    return false;
  }
  std::uint32_t available = 0;
  for (const ItemStack& stack : stacks_) {
    if (stack.def == def) {
      available += stack.count;
    }
  }
  if (available < count) {
    return false;
  }

  ItemStack result;
  result.def = def;
  result.count = static_cast<std::uint8_t>(count);
  bool meta_set = false;
  std::uint16_t remaining = count;
  std::size_t write = 0;
  for (std::size_t read = 0; read < stacks_.size(); ++read) {
    ItemStack& stack = stacks_[read];
    if (stack.def != def || remaining == 0) {
      if (write != read) {
        stacks_[write] = stack;
      }
      ++write;
      continue;
    }
    if (!meta_set) {
      result.material = stack.material;
      result.quality = stack.quality;
      result.durability = stack.durability;
      result.record = stack.record;
      meta_set = true;
    }
    const std::uint8_t take_now =
        static_cast<std::uint8_t>(std::min<std::uint16_t>(stack.count, remaining));
    remaining = static_cast<std::uint16_t>(remaining - take_now);
    if (take_now < stack.count) {
      stack.count = static_cast<std::uint8_t>(stack.count - take_now);
      if (write != read) {
        stacks_[write] = stack;
      }
      ++write;
    }
    // Иначе стек полностью списан и в новый массив не попадает.
  }
  stacks_.resize(write);
  out = result;
  return true;
}

std::uint32_t Stockpile::count_of(DefId def) const noexcept {
  std::uint32_t total = 0;
  for (const ItemStack& stack : stacks_) {
    if (stack.def == def) {
      total += stack.count;
    }
  }
  return total;
}

} // namespace work
} // namespace nd
