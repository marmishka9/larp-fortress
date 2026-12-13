// src/industry/items/items.cpp — ItemStack-операции, качество, износ и порча
// (M6-ITEMS-01).
//
// Зона: src/industry/items/** (AGENTS.md §2). Контракты не меняются.
// Горячий путь: функции не аллоцируют, кроме compact_stacks (две локальные
// таблицы). Исключений и глобального состояния нет.

#include "items.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace nd {
namespace items {

namespace {

// FNV-1a по ключу слияния. Хеш используется только для поиска группы в
// compact_stacks; совпадение ключей всегда перепроверяется stacks_compatible,
// поэтому коллизии безопасны. Целочисленная арифметика детерминирована.
std::uint64_t hash_stack_key(const ItemStack& stack) noexcept {
  constexpr std::uint64_t kFnvOffset = 1469598103934665603ull;
  constexpr std::uint64_t kFnvPrime = 1099511628211ull;
  std::uint64_t hash = kFnvOffset;
  const auto mix = [&hash](std::uint64_t value) {
    hash ^= value;
    hash *= kFnvPrime;
  };
  mix(stack.def);
  mix(stack.material);
  mix(stack.quality);
  mix(stack.durability);
  mix(stack.record);
  return hash;
}

std::size_t hash_slot(std::uint64_t hash, std::size_t mask) noexcept {
  return static_cast<std::size_t>(hash) & mask;
}

} // namespace

// --- Качество --------------------------------------------------------------

std::uint8_t quality_clamp(int value) noexcept {
  if (value < static_cast<int>(kMinQuality)) {
    return kMinQuality;
  }
  if (value > static_cast<int>(kMaxQuality)) {
    return kMaxQuality;
  }
  return static_cast<std::uint8_t>(value);
}

std::uint8_t quality_clamp(double value) noexcept {
  if (!std::isfinite(value)) {
    return value > 0.0 ? kMaxQuality : kMinQuality;
  }
  if (value <= static_cast<double>(kMinQuality)) {
    return kMinQuality;
  }
  if (value >= static_cast<double>(kMaxQuality)) {
    return kMaxQuality;
  }
  return static_cast<std::uint8_t>(value + 0.5);
}

const char* quality_name(std::uint8_t quality) noexcept {
  switch (quality_clamp(static_cast<int>(quality))) {
  case 0:
    return "awful";
  case 1:
    return "poor";
  case 2:
    return "normal";
  case 3:
    return "good";
  case 4:
    return "masterwork";
  }
  return "awful";
}

std::optional<std::uint8_t> quality_from_name(std::string_view name) noexcept {
  if (name == "awful") {
    return std::uint8_t{0};
  }
  if (name == "poor") {
    return std::uint8_t{1};
  }
  if (name == "normal") {
    return std::uint8_t{2};
  }
  if (name == "good") {
    return std::uint8_t{3};
  }
  if (name == "masterwork") {
    return std::uint8_t{4};
  }
  return std::nullopt;
}

// --- Износ -----------------------------------------------------------------

std::uint16_t durability_clamp(int value, std::uint16_t max_durability) noexcept {
  if (max_durability == kNoDurabilityLimit || value <= 0) {
    return 0;
  }
  if (value >= static_cast<int>(max_durability)) {
    return max_durability;
  }
  return static_cast<std::uint16_t>(value);
}

std::uint16_t durability_clamp(double value, std::uint16_t max_durability) noexcept {
  if (max_durability == kNoDurabilityLimit) {
    return 0;
  }
  if (!std::isfinite(value)) {
    return value > 0.0 ? max_durability : 0;
  }
  if (value <= 0.0) {
    return 0;
  }
  if (value >= static_cast<double>(max_durability)) {
    return max_durability;
  }
  return static_cast<std::uint16_t>(value + 0.5);
}

float durability_fraction(std::uint16_t durability, std::uint16_t max_durability) noexcept {
  if (max_durability == kNoDurabilityLimit) {
    return 1.0f;
  }
  const std::uint16_t clamped = durability > max_durability ? max_durability : durability;
  return static_cast<float>(clamped) / static_cast<float>(max_durability);
}

void normalize_stack(ItemStack& stack, std::uint16_t max_durability) noexcept {
  stack.quality = quality_clamp(static_cast<int>(stack.quality));
  if (!occupied(stack)) {
    stack = ItemStack{};
    return;
  }
  // durability хранится uint16, поэтому int-перегрузка безопасна и не может
  // получить NaN.
  stack.durability = durability_clamp(static_cast<int>(stack.durability), max_durability);
}

// --- Стеки -----------------------------------------------------------------

bool occupied(const ItemStack& stack) noexcept {
  return stack.def != kInvalidDef && stack.count != 0;
}

bool stacks_compatible(const ItemStack& a, const ItemStack& b) noexcept {
  return a.def == b.def && a.material == b.material && a.quality == b.quality &&
         a.durability == b.durability && a.record == b.record;
}

std::uint16_t effective_stack_max(std::uint16_t stack_max) noexcept {
  if (stack_max == 0) {
    return kMaxStackCount;
  }
  return stack_max < kMaxStackCount ? stack_max : kMaxStackCount;
}

bool split_stack(ItemStack& source, std::uint8_t units, ItemStack& out) noexcept {
  if (&source == &out) {
    return false;
  }
  out = ItemStack{};
  if (!occupied(source) || units == 0 || units > source.count) {
    return false;
  }
  out = source;
  out.count = units;
  if (units == source.count) {
    // Не оставляем def != 0 с count == 0: такой слот выглядел бы занятым.
    source = ItemStack{};
  } else {
    source.count = static_cast<std::uint8_t>(source.count - units);
  }
  return true;
}

std::uint8_t merge_stacks(ItemStack& target, ItemStack& source, std::uint16_t stack_max) noexcept {
  if (&target == &source) {
    return 0;
  }
  if (!occupied(target) || !occupied(source) || !stacks_compatible(target, source)) {
    return 0;
  }
  const std::uint16_t capacity = effective_stack_max(stack_max);
  if (target.count >= capacity) {
    return 0;
  }
  const std::uint16_t room = static_cast<std::uint16_t>(capacity - target.count);
  const std::uint8_t moved = static_cast<std::uint8_t>(std::min<std::uint16_t>(room, source.count));
  target.count = static_cast<std::uint8_t>(target.count + moved);
  source.count = static_cast<std::uint8_t>(source.count - moved);
  if (source.count == 0) {
    source = ItemStack{};
  }
  return moved;
}

std::size_t compact_stacks(std::vector<ItemStack>& stacks, std::uint16_t stack_max) {
  if (stacks.empty()) {
    return 0;
  }
  const std::uint16_t capacity = effective_stack_max(stack_max);
  const std::uint8_t chunk_max = static_cast<std::uint8_t>(capacity);

  // Открытая адресация: слот -> 1-based индекс текущего (самого свежего)
  // стека группы в `out`. Различных ключей не больше числа входных записей,
  // таблица вдвое больше — пробирование всегда завершается.
  std::size_t table_size = 1;
  while (table_size < stacks.size() * 2) {
    table_size <<= 1;
  }
  std::vector<std::uint32_t> table(table_size, 0);
  const std::size_t mask = table_size - 1;

  std::vector<ItemStack> out;
  out.reserve(stacks.size());
  std::size_t removed = 0;

  for (const ItemStack& input : stacks) {
    if (!occupied(input)) {
      ++removed;
      continue;
    }

    ItemStack pending = input;
    const std::uint64_t hash = hash_stack_key(pending);
    std::size_t slot = hash_slot(hash, mask);
    std::uint32_t entry = table[slot];
    while (entry != 0 && !stacks_compatible(out[entry - 1], pending)) {
      slot = (slot + 1) & mask;
      entry = table[slot];
    }

    std::size_t group = 0;
    if (entry == 0) {
      group = out.size();
      ItemStack chunk = pending;
      chunk.count = static_cast<std::uint8_t>(std::min<std::uint16_t>(capacity, pending.count));
      pending.count = static_cast<std::uint8_t>(pending.count - chunk.count);
      out.push_back(chunk);
      table[slot] = static_cast<std::uint32_t>(group + 1);
    } else {
      group = static_cast<std::size_t>(entry - 1);
    }

    while (pending.count > 0) {
      ItemStack& current = out[group];
      if (current.count >= chunk_max) {
        // Текущий чанк группы полон: открываем следующий и делаем его
        // актуальным для ключа (старые чанки полны по построению).
        group = out.size();
        ItemStack chunk = pending;
        chunk.count = static_cast<std::uint8_t>(std::min<std::uint16_t>(capacity, pending.count));
        pending.count = static_cast<std::uint8_t>(pending.count - chunk.count);
        out.push_back(chunk);
        table[slot] = static_cast<std::uint32_t>(group + 1);
        continue;
      }
      const std::uint16_t room = static_cast<std::uint16_t>(capacity - current.count);
      const std::uint8_t moved =
          static_cast<std::uint8_t>(std::min<std::uint16_t>(room, pending.count));
      current.count = static_cast<std::uint8_t>(current.count + moved);
      pending.count = static_cast<std::uint8_t>(pending.count - moved);
    }
  }

  stacks.swap(out);
  return removed;
}

// --- Порча -----------------------------------------------------------------

SpoilageProfile spoilage_profile(const ItemDef& def) noexcept {
  if (!def.food.has_value()) {
    return SpoilageProfile{};
  }
  const float shelf_life_s = def.food->spoilage_s;
  if (!(shelf_life_s > 0.0f) || !std::isfinite(shelf_life_s)) {
    return SpoilageProfile{};
  }
  return SpoilageProfile{true, shelf_life_s};
}

bool is_perishable(const ItemDef& def) noexcept {
  return spoilage_profile(def).organic;
}

float spoilage_rate_multiplier(std::uint16_t temperature_dk) noexcept {
  const std::uint16_t reference_dk =
      temperature_dk == kInvalidTemperatureDk ? kRoomTemperatureDk : temperature_dk;
  const float steps =
      (static_cast<float>(reference_dk) - static_cast<float>(kSpoilageReferenceDk)) /
      kSpoilageDkPerQ10;
  const float rate = std::pow(kSpoilageQ10, steps);
  if (!(rate > kSpoilageFrozenRate)) { // защитно покрывает и NaN
    return kSpoilageFrozenRate;
  }
  return rate < kSpoilageMaxRate ? rate : kSpoilageMaxRate;
}

float spoilage_progress(const ItemStack& stack, float dt_seconds, std::uint16_t temperature_dk,
                        const SpoilageProfile& profile) noexcept {
  if (!profile.organic || !occupied(stack)) {
    return 0.0f;
  }
  if (!(profile.shelf_life_s > 0.0f) || !std::isfinite(profile.shelf_life_s)) {
    return 0.0f;
  }
  if (!(dt_seconds > 0.0f) || !std::isfinite(dt_seconds)) {
    return 0.0f;
  }
  const float rate = spoilage_rate_multiplier(temperature_dk);
  return (dt_seconds / profile.shelf_life_s) * rate;
}

bool spoilage_tick(const ItemStack& stack, float dt_seconds, std::uint16_t temperature_dk,
                   const SpoilageProfile& profile, float& freshness) noexcept {
  const bool perishable = profile.organic && occupied(stack) && profile.shelf_life_s > 0.0f &&
                          std::isfinite(profile.shelf_life_s);
  if (!perishable) {
    // Неорганика (и еда без срока) не портится: свежесть не трогаем.
    // Повреждённое значение приводим к «свежий», чтобы не блокировать стек
    // навсегда, но испорченным его не объявляем.
    if (!std::isfinite(freshness)) {
      freshness = 1.0f;
    }
    return false;
  }

  if (!std::isfinite(freshness)) {
    freshness = 0.0f;
  }
  const float progress = spoilage_progress(stack, dt_seconds, temperature_dk, profile);
  if (progress > 0.0f) {
    freshness -= progress;
  }
  if (!(freshness > 0.0f)) {
    freshness = 0.0f;
    return true;
  }
  if (freshness > 1.0f) {
    freshness = 1.0f;
  }
  return false;
}

bool spoilage_tick(const ItemStack& stack, float dt_seconds, std::uint16_t temperature_dk,
                   const ItemDef& def, float& freshness) noexcept {
  return spoilage_tick(stack, dt_seconds, temperature_dk, spoilage_profile(def), freshness);
}

} // namespace items
} // namespace nd
