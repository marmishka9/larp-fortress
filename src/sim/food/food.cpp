// src/sim/food/food.cpp — еда: склад, столовая и приём пищи (M5-FOOD-01).
//
// Зона: src/sim/food/** (AGENTS.md §2). Контракты: include/contracts/core.hpp,
// include/contracts/sim.hpp (Needs).
//
// Ключевые правила:
//   * склад отсортирован по DefId, поиск — двоичный, изменение — сдвиг;
//   * take() никогда не возвращает больше, чем было, и удаляет опустевшую
//     позицию, поэтому отрицательного количества не существует;
//   * блюдо — это запись каталога: предмет, пункты голода и время еды;
//   * приём пищи списывает блюдо и занимает место в столовой сразу, а Hunger
//     восстанавливается только по истечении eat_seconds;
//   * голод восстанавливается в той же единице хранения, что и sim/needs
//     (байт 0..255), но без зависимости от чужой зоны: пересчёт локальный.

#include "food.hpp"

#include <cmath>
#include <limits>

namespace nd {

namespace {

// Логическая шкала голода 0..100 и её контрактное хранение 0..255.
constexpr float kHungerMax = 100.0f;
constexpr float kHungerStorageMax = 255.0f;
constexpr float kStoragePerPoint = kHungerStorageMax / kHungerMax; // 2.55
constexpr float kPointPerStorage = kHungerMax / kHungerStorageMax; // ~0.392

// Перевод прибавки 0..100 в единицы хранения с округлением и зажимом.
int storage_delta(float points) noexcept {
  if (!(points > 0.0f) || !std::isfinite(points)) {
    return 0;
  }
  const float scaled = points * kStoragePerPoint;
  if (scaled >= 255.0f) {
    return 255;
  }
  return static_cast<int>(scaled + 0.5f);
}

bool finite_positive(float value) noexcept {
  return value > 0.0f && std::isfinite(value);
}

} // namespace

std::size_t FoodStock::find_index(DefId item) const noexcept {
  std::size_t lo = 0;
  std::size_t hi = count_;
  while (lo < hi) {
    const std::size_t mid = lo + (hi - lo) / 2;
    if (stacks_[mid].item < item) {
      lo = mid + 1;
    } else {
      hi = mid;
    }
  }
  return lo;
}

std::uint32_t FoodStock::add(DefId item, std::uint32_t count) noexcept {
  if (item == kInvalidDef || count == 0) {
    return 0;
  }

  const std::size_t index = find_index(item);
  if (index < count_ && stacks_[index].item == item) {
    FoodStack& stack = stacks_[index];
    const std::uint32_t room = std::numeric_limits<std::uint32_t>::max() - stack.count;
    const std::uint32_t added = count < room ? count : room;
    stack.count += added;
    return added;
  }

  if (count_ >= kMaxFoodStacks) {
    return 0;
  }

  // Сдвигаем хвост, сохраняя порядок по DefId.
  for (std::size_t i = count_; i > index; --i) {
    stacks_[i] = stacks_[i - 1];
  }
  stacks_[index] = FoodStack{item, count};
  ++count_;
  return count;
}

std::uint32_t FoodStock::take(DefId item, std::uint32_t count) noexcept {
  if (item == kInvalidDef || count == 0) {
    return 0;
  }

  const std::size_t index = find_index(item);
  if (index >= count_ || stacks_[index].item != item) {
    return 0;
  }

  FoodStack& stack = stacks_[index];
  const std::uint32_t taken = count < stack.count ? count : stack.count;
  stack.count -= taken;
  if (stack.count == 0) {
    for (std::size_t i = index; i + 1 < count_; ++i) {
      stacks_[i] = stacks_[i + 1];
    }
    --count_;
    stacks_[count_] = FoodStack{};
  }
  return taken;
}

std::uint32_t FoodStock::count_of(DefId item) const noexcept {
  if (item == kInvalidDef) {
    return 0;
  }
  const std::size_t index = find_index(item);
  if (index < count_ && stacks_[index].item == item) {
    return stacks_[index].count;
  }
  return 0;
}

bool FoodStock::has(DefId item) const noexcept {
  return count_of(item) > 0;
}

std::uint32_t FoodStock::total() const noexcept {
  std::uint32_t sum = 0;
  for (std::size_t i = 0; i < count_; ++i) {
    const std::uint32_t count = stacks_[i].count;
    const std::uint32_t room = std::numeric_limits<std::uint32_t>::max() - sum;
    sum += count < room ? count : room;
  }
  return sum;
}

bool FoodStock::empty() const noexcept {
  return count_ == 0;
}

std::size_t FoodStock::stack_count() const noexcept {
  return count_;
}

std::span<const FoodStack> FoodStock::stacks() const noexcept {
  return std::span<const FoodStack>(stacks_.data(), count_);
}

void FoodStock::clear() noexcept {
  stacks_ = {};
  count_ = 0;
}

const Meal* choose_meal(float hunger, const FoodStock& stock,
                        std::span<const Meal> meals) noexcept {
  // Сытый (или NaN) не выбирает блюдо.
  if (!(hunger < kHungerMax)) {
    return nullptr;
  }
  for (const Meal& meal : meals) {
    if (!meal.valid()) {
      continue;
    }
    if (stock.has(meal.item)) {
      return &meal;
    }
  }
  return nullptr;
}

bool DiningHall::take_seat() noexcept {
  if (full()) {
    return false;
  }
  ++occupied_;
  return true;
}

bool DiningHall::free_seat() noexcept {
  if (occupied_ == 0) {
    return false;
  }
  --occupied_;
  return true;
}

bool begin_meal(MealInProgress& out, const Meal& meal, FoodStock& stock,
                DiningHall& hall) noexcept {
  if (out.active() || !meal.valid() || hall.full()) {
    return false;
  }
  if (stock.take(meal.item, 1) == 0) {
    return false;
  }
  if (!hall.take_seat()) {
    // Защита от рассогласования: место не досталось — возвращаем предмет.
    stock.add(meal.item, 1);
    return false;
  }

  out.item = meal.item;
  out.nutrition = meal.nutrition;
  out.eat_seconds = meal.eat_seconds;
  out.eaten_seconds = 0.0f;
  return true;
}

bool begin_meal(MealInProgress& out, float hunger, FoodStock& stock, DiningHall& hall,
                std::span<const Meal> meals) noexcept {
  const Meal* meal = choose_meal(hunger, stock, meals);
  return meal != nullptr && begin_meal(out, *meal, stock, hall);
}

float eat(MealInProgress& meal, Needs& needs, DiningHall& hall, float dt) noexcept {
  if (!meal.active() || !finite_positive(dt)) {
    return 0.0f;
  }

  meal.eaten_seconds += dt;
  if (meal.eaten_seconds < meal.eat_seconds) {
    return 0.0f;
  }

  const std::uint8_t before = needs.hunger;
  add_hunger_points(needs, meal.nutrition);
  const float restored = static_cast<float>(needs.hunger - before) * kPointPerStorage;

  hall.free_seat();
  meal.item = kInvalidDef;
  meal.nutrition = 0.0f;
  meal.eat_seconds = 0.0f;
  meal.eaten_seconds = 0.0f;
  return restored;
}

float hunger_value(const Needs& needs) noexcept {
  return static_cast<float>(needs.hunger) * kPointPerStorage;
}

void add_hunger_points(Needs& needs, float points) noexcept {
  const int delta = storage_delta(points);
  if (delta <= 0) {
    return;
  }
  const int value = static_cast<int>(needs.hunger) + delta;
  needs.hunger = static_cast<std::uint8_t>(value > 255 ? 255 : value);
}

} // namespace nd
