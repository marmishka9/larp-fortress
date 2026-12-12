// src/industry/belts/belts.cpp — конвейеры и вставки (M6-BELT-01).
//
// Зона: src/industry/belts/** (AGENTS.md §2). Контракт: contracts/industry.hpp.
//
// Устройство:
//   * слоты сегмента — плоский массив 0..length*4-1; индекс растёт по ходу
//     движения, поэтому сдвиг — это проход от конца к началу, где каждый
//     предмет может уехать не дальше, чем на `move` слотов и не дальше, чем
//     на один слот до следующего предмета. Отсюда бесплатно получаются и
//     запрет «перепрыгнуть», и пробка: упёршийся в конец предмет держит всех;
//   * сдвиг целыми слотами: 2 тайла/с * 4 слота = 8 слотов/с, остаток
//     копится в `phase` (принадлежит BeltSystem). Один проход по слотам
//     считает и статистику (stacks/units), поэтому тик не делает второй обход;
//   * переносы по связям выполняются после сдвига всех сегментов: предмет,
//     уехавший на конец ленты, может переехать на следующую в том же тике;
//   * перенос атомарный: `insert_front` пишет приёмник и только после успеха
//     источник очищается. Ни одной ветки, где предмет копируется без очистки
//     или снимается без места в приёмнике.
//
// Аллокации в горячем пути: нет. Все векторы растут только в add_segment /
// add_link; tick не выделяет память.

#include "belts.hpp"

#include <cstddef>
#include <utility>

namespace nd {
namespace belts {

int segment_slots(const BeltSegment& segment) noexcept {
  const int length = segment.length > BeltSegment::MAX_LEN ? BeltSegment::MAX_LEN : segment.length;
  return length * kSlotsPerTile;
}

bool occupied(const ItemStack& stack) noexcept {
  return stack.def != kInvalidDef && stack.count != 0;
}

ItemStack make_stack(DefId def, DefId material, std::uint8_t count, std::uint8_t quality,
                     std::uint16_t durability, std::uint32_t record) noexcept {
  ItemStack stack;
  stack.def = def;
  stack.material = material;
  stack.quality = quality;
  stack.durability = durability;
  stack.record = record;
  stack.count = count;
  return stack;
}

int front_index(const BeltSegment& segment) noexcept {
  const int slots = segment_slots(segment);
  for (int i = slots - 1; i >= 0; --i) {
    if (occupied(segment.slots[static_cast<std::size_t>(i)])) {
      return i;
    }
  }
  return -1;
}

bool front_stack(const BeltSegment& segment, ItemStack& out) noexcept {
  const int index = front_index(segment);
  if (index < 0) {
    return false;
  }
  out = segment.slots[static_cast<std::size_t>(index)];
  return true;
}

bool take_front(BeltSegment& segment, ItemStack& out) noexcept {
  const int index = front_index(segment);
  if (index < 0) {
    return false;
  }
  const std::size_t slot = static_cast<std::size_t>(index);
  out = segment.slots[slot];
  segment.slots[slot] = ItemStack{};
  return true;
}

bool insert_front(BeltSegment& segment, const ItemStack& stack) noexcept {
  if (!occupied(stack) || segment_slots(segment) <= 0) {
    return false;
  }
  ItemStack& slot = segment.slots[0];
  if (occupied(slot)) {
    return false; // вход занят: пробка, предмет остаётся у отправителя
  }
  slot = stack;
  return true;
}

ShiftResult advance(BeltSegment& segment, float& phase, float dt_seconds) noexcept {
  ShiftResult result;
  const int slots = segment_slots(segment);
  if (slots <= 0) {
    phase = 0.0f;
    return result;
  }

  // Отрицательное время и NaN в тик не попадают; защищаемся, чтобы не
  // уехать назад и не залипнуть с NaN в фазе навсегда.
  if (!(dt_seconds > 0.0f)) {
    dt_seconds = 0.0f;
  }
  phase += dt_seconds * kSpeedSlotsPerSec;
  if (!(phase > 0.0f)) { // NaN от испорченного dt
    phase = 0.0f;
  }
  const float max_phase = static_cast<float>(slots);
  if (phase > max_phase) {
    phase = max_phase; // лента не длиннее slots, больше не «накопить» полезно
  }
  int move = static_cast<int>(phase);
  if (move > slots) {
    move = slots;
  }
  if (move > 0) {
    phase -= static_cast<float>(move);
  }

  // `block` — позиция предмета впереди после его сдвига (slots = за концом).
  // Идём от конца к началу: то, что впереди, уже окончательно стоит на месте.
  int block = slots;
  std::uint32_t moved = 0;
  std::uint32_t stacks = 0;
  std::uint64_t units = 0;

  for (int i = slots - 1; i >= 0; --i) {
    const std::size_t slot = static_cast<std::size_t>(i);
    const ItemStack& stack = segment.slots[slot];
    if (!occupied(stack)) {
      continue;
    }
    ++stacks;
    units += stack.count;

    int target = i + move;
    if (target > block - 1) {
      target = block - 1; // не дальше, чем за предметом впереди
    }
    if (target < i) {
      target = i; // назад не двигаем (на случай переполнения block)
    }
    if (target > i) {
      segment.slots[static_cast<std::size_t>(target)] = stack;
      segment.slots[slot] = ItemStack{};
      ++moved;
    }
    block = target;
  }

  result.moved_stacks = moved;
  result.stacks = stacks;
  result.units = units;
  return result;
}

ShiftResult recount(const BeltSegment& segment) noexcept {
  // Второй проход по слотам без записи: используется для статистики после
  // правок извне (BeltSystem::segment) и при добавлении сегмента.
  ShiftResult result;
  const int slots = segment_slots(segment);
  for (int i = 0; i < slots; ++i) {
    const ItemStack& stack = segment.slots[static_cast<std::size_t>(i)];
    if (!occupied(stack)) {
      continue;
    }
    ++result.stacks;
    result.units += stack.count;
  }
  return result;
}

bool inserter_accepts(const Inserter& inserter, const ItemStack& stack, TagMatcher matcher,
                      void* context) noexcept {
  if (!occupied(stack)) {
    return false;
  }
  if (inserter.filter_item != kInvalidDef && stack.def != inserter.filter_item) {
    return false;
  }
  if (inserter.tag_mask != 0) {
    if (matcher == nullptr) {
      return false; // маска без источника тегов: проверить нечем
    }
    if (!matcher(context, stack.def, inserter.tag_mask)) {
      return false;
    }
  }
  return true;
}

bool inserter_tick(Inserter& inserter, float dt_seconds) noexcept {
  if (inserter.cooldown > 0.0f && dt_seconds > 0.0f) {
    inserter.cooldown -= dt_seconds;
    if (inserter.cooldown < 0.0f) {
      inserter.cooldown = 0.0f;
    }
  }
  return inserter.cooldown <= kCooldownEpsilon;
}

bool inserter_update(Inserter& inserter, float dt_seconds, BeltSegment& from, BeltSegment& to,
                     TagMatcher matcher, void* context) noexcept {
  if (!inserter_tick(inserter, dt_seconds)) {
    return false;
  }
  const int index = front_index(from);
  if (index < 0) {
    return false;
  }
  const std::size_t slot = static_cast<std::size_t>(index);
  const ItemStack stack = from.slots[slot];
  if (!inserter_accepts(inserter, stack, matcher, context)) {
    return false;
  }
  if (!insert_front(to, stack)) {
    return false; // приёмник занят: предмет остаётся на источнике
  }
  from.slots[slot] = ItemStack{}; // снимаем только после успешной укладки
  inserter.cooldown = kTransferSeconds;
  return true;
}

bool inserter_update(Inserter& inserter, float dt_seconds, BeltSegment& from,
                     std::vector<ItemStack>& dst, std::size_t capacity, TagMatcher matcher,
                     void* context) noexcept {
  if (!inserter_tick(inserter, dt_seconds)) {
    return false;
  }
  const int index = front_index(from);
  if (index < 0) {
    return false;
  }
  const std::size_t slot = static_cast<std::size_t>(index);
  const ItemStack stack = from.slots[slot];
  if (!inserter_accepts(inserter, stack, matcher, context)) {
    return false;
  }
  if (dst.size() >= capacity) {
    return false; // контейнер/станок полон
  }
  dst.push_back(stack);
  from.slots[slot] = ItemStack{};
  inserter.cooldown = kTransferSeconds;
  return true;
}

// --- BeltSystem -----------------------------------------------------------

BeltSystem::BeltSystem(std::size_t segment_capacity) {
  segments_.reserve(segment_capacity);
  phases_.reserve(segment_capacity);
}

std::uint32_t BeltSystem::add_segment(const BeltSegment& segment) {
  const std::uint32_t index = static_cast<std::uint32_t>(segments_.size());
  segments_.push_back(segment);
  phases_.push_back(0.0f);
  stats_.segments = static_cast<std::uint32_t>(segments_.size());

  const ShiftResult counts = belts::recount(segment);
  stats_.stacks += counts.stacks;
  stats_.units += counts.units;
  return index;
}

BeltSegment* BeltSystem::segment(std::uint32_t index) noexcept {
  return index < segments_.size() ? &segments_[index] : nullptr;
}

const BeltSegment* BeltSystem::segment(std::uint32_t index) const noexcept {
  return index < segments_.size() ? &segments_[index] : nullptr;
}

bool BeltSystem::add_link(std::uint32_t from, std::uint32_t to) {
  if (from == to || from >= segments_.size() || to >= segments_.size()) {
    return false;
  }
  for (Outgoing& outgoing : outgoing_) {
    if (outgoing.from == from) {
      outgoing.to.push_back(to);
      return true;
    }
  }
  Outgoing created;
  created.from = from;
  created.to.push_back(to);
  outgoing_.push_back(std::move(created));
  return true;
}

std::size_t BeltSystem::link_count() const noexcept {
  std::size_t count = 0;
  for (const Outgoing& outgoing : outgoing_) {
    count += outgoing.to.size();
  }
  return count;
}

void BeltSystem::tick(float dt_seconds) {
  std::uint32_t moved = 0;
  std::uint32_t stacks = 0;
  std::uint64_t units = 0;

  for (std::size_t i = 0; i < segments_.size(); ++i) {
    const ShiftResult shifted = advance(segments_[i], phases_[i], dt_seconds);
    moved += shifted.moved_stacks;
    stacks += shifted.stacks;
    units += shifted.units;
  }

  stats_.moved_stacks = moved;
  stats_.stacks = stacks;
  stats_.units = units;

  // Один перенос на источник за тик: сплиттер чередует выходы курсором,
  // слияние забирает вход первым, кто успел, остальные ждут (пробка).
  for (Outgoing& outgoing : outgoing_) {
    const std::size_t outputs = outgoing.to.size();
    if (outputs == 0) {
      continue;
    }
    BeltSegment& from = segments_[outgoing.from];
    for (std::size_t k = 0; k < outputs; ++k) {
      const std::size_t choice = (outgoing.cursor + k) % outputs;
      BeltSegment& to = segments_[outgoing.to[choice]];
      const int index = front_index(from);
      if (index < 0) {
        break; // выходу конец ленты ещё не доехал
      }
      const std::size_t slot = static_cast<std::size_t>(index);
      const ItemStack stack = from.slots[slot];
      if (!insert_front(to, stack)) {
        continue; // этот выход занят — попробуем следующий (split)
      }
      from.slots[slot] = ItemStack{};
      outgoing.cursor = static_cast<std::uint32_t>((outgoing.cursor + k + 1) % outputs);
      ++stats_.transfers;
      break;
    }
  }

  ++stats_.ticks;
  stats_.segments = static_cast<std::uint32_t>(segments_.size());
}

void BeltSystem::recount() noexcept {
  std::uint32_t stacks = 0;
  std::uint64_t units = 0;
  for (const BeltSegment& segment_ref : segments_) {
    const ShiftResult counts = belts::recount(segment_ref);
    stacks += counts.stacks;
    units += counts.units;
  }
  stats_.stacks = stacks;
  stats_.units = units;
  stats_.segments = static_cast<std::uint32_t>(segments_.size());
}

} // namespace belts
} // namespace nd
