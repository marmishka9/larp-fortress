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
//     (байт 0..255), но без зависимости от чужой зоны: пересчёт локальный;
//   * порча (M43-FOOD-03) — floor(count * доля) штук на позицию, опустевшие
//     позиции уходят через take(); доля выводится из срока хранения
//     FoodDef::spoilage_s, который приходит колбэком, чтобы зона не зависела
//     от data registry и не дублировала таблицу консервации.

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

// Применяет порчу к каждой позиции склада: ratio_for() возвращает долю порчи
// конкретной позиции. Снимок склада делается в фиксированный массив (без
// выделения памяти), а количество меняется через take(): он и удаляет
// опустевшие позиции, и не даёт уйти в минус.
template <typename RatioFor>
std::uint32_t spoil_each(FoodStock& stock, RatioFor ratio_for) noexcept {
  const std::span<const FoodStack> stacks = stock.stacks();
  std::array<FoodStack, kMaxFoodStacks> snapshot{};
  const std::size_t count = stacks.size();
  if (count > snapshot.size()) { // защитно: не бывает, ёмкость склада та же
    return 0;
  }
  for (std::size_t i = 0; i < count; ++i) {
    snapshot[i] = stacks[i];
  }

  std::uint64_t removed = 0;
  for (std::size_t i = 0; i < count; ++i) {
    const std::uint32_t loss = spoil_amount(snapshot[i].count, ratio_for(snapshot[i]));
    if (loss == 0) {
      continue;
    }
    removed += stock.take(snapshot[i].item, loss);
  }
  constexpr std::uint64_t kRemovedMax = std::numeric_limits<std::uint32_t>::max();
  return removed > kRemovedMax ? static_cast<std::uint32_t>(kRemovedMax)
                               : static_cast<std::uint32_t>(removed);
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

float spoil_ratio_for_shelf_life(float shelf_life_s, float game_days) noexcept {
  if (!(game_days > 0.0f) || !std::isfinite(game_days)) {
    return 0.0f;
  }
  if (!(shelf_life_s > 0.0f) || !std::isfinite(shelf_life_s)) {
    return 0.0f;
  }
  // Считаем в double: сроки хранения — секунды вплоть до десятилетий, и
  // произведение game_days * 86400 не должно терять точность до floor.
  const double ratio = static_cast<double>(game_days) * static_cast<double>(kSecondsPerDay) /
                       static_cast<double>(shelf_life_s);
  if (!(ratio > 0.0)) {
    return 0.0f;
  }
  constexpr double kFloatMax = static_cast<double>(std::numeric_limits<float>::max());
  return ratio >= kFloatMax ? std::numeric_limits<float>::max() : static_cast<float>(ratio);
}

std::uint32_t spoil_amount(std::uint32_t count, float ratio) noexcept {
  if (count == 0 || !(ratio > 0.0f) || !std::isfinite(ratio)) {
    return 0;
  }
  if (ratio >= 1.0f) {
    return count;
  }
  // Считаем в double: uint32 * доля в float теряет точность на больших
  // складах, а floor нужен честный. Приведение к целому для положительного
  // числа — и есть floor.
  const double scaled = static_cast<double>(count) * static_cast<double>(ratio);
  if (scaled >= static_cast<double>(count)) {
    return count;
  }
  return static_cast<std::uint32_t>(scaled);
}

std::uint32_t spoil_food(FoodStock& stock, float ratio) noexcept {
  if (!(ratio > 0.0f) || !std::isfinite(ratio)) {
    return 0;
  }
  const float clamped = ratio > 1.0f ? 1.0f : ratio;
  return spoil_each(stock, [clamped](const FoodStack&) noexcept { return clamped; });
}

std::uint32_t spoil_day(FoodStock& stock, float game_days, float shelf_life_s) noexcept {
  const float ratio = spoil_ratio_for_shelf_life(shelf_life_s, game_days);
  if (!(ratio > 0.0f)) {
    return 0;
  }
  return spoil_food(stock, ratio);
}

std::uint32_t spoil_day(FoodStock& stock, float game_days, ShelfLifeLookup lookup,
                        const void* context) noexcept {
  if (!(game_days > 0.0f) || !std::isfinite(game_days) || lookup == nullptr) {
    return 0;
  }
  return spoil_each(stock, [game_days, lookup, context](const FoodStack& stack) noexcept {
    return spoil_ratio_for_shelf_life(lookup(stack.item, context), game_days);
  });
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
