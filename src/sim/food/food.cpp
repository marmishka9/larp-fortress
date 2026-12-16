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
//   * порча (M43-FOOD-03) — аддитивна по времени: в позиции копится
//     непрерывный остаток (дробные штуки), каждый вызов вычитает fresh * доля,
//     целые штуки = ceil(остаток); опустевшие позиции удаляются вместе с
//     остатком. Доля выводится из срока хранения FoodDef::spoilage_s, который
//     приходит колбэком, чтобы зона не зависела от data registry и не
//     дублировала таблицу консервации.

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

std::int64_t clamp_nonneg(std::int64_t value) noexcept {
  return value > 0 ? value : 0;
}

double nonneg_finite(double value) noexcept {
  if (!(value > 0.0) || !std::isfinite(value)) {
    return 0.0;
  }
  return value;
}

std::int64_t ceil_units(double value) noexcept {
  if (!(value > 0.0) || !std::isfinite(value)) {
    return 0;
  }
  const double rounded = std::ceil(value);
  const double max_value = static_cast<double>(std::numeric_limits<std::int64_t>::max());
  if (!(rounded < max_value)) {
    return std::numeric_limits<std::int64_t>::max();
  }
  return static_cast<std::int64_t>(rounded);
}

std::int64_t saturating_add(std::int64_t a, std::int64_t b) noexcept {
  const std::int64_t left = clamp_nonneg(a);
  const std::int64_t right = clamp_nonneg(b);
  const std::int64_t max_value = std::numeric_limits<std::int64_t>::max();
  if (left > max_value - right) {
    return max_value;
  }
  return left + right;
}

std::int64_t reserve_units_impl(std::int64_t future_pop,
                                std::int64_t reserve_per_resident_units) noexcept {
  const std::int64_t people = clamp_nonneg(future_pop);
  const std::int64_t per = clamp_nonneg(reserve_per_resident_units);
  if (people == 0 || per == 0) {
    return 0;
  }
  const std::int64_t max_value = std::numeric_limits<std::int64_t>::max();
  if (people > max_value / per) {
    return max_value;
  }
  return people * per;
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
    if (added == 0) {
      return 0;
    }
    const double delta = static_cast<double>(added);
    stack.count += added;
    // Добавленные штуки свежие, но лежат в общей позиции: они входят в тот же
    // непрерывный учёт (смешивается доля остатка), а не омолаживают старые.
    stack.spoil_remaining += delta;
    stack.spoil_fresh += delta;
    return added;
  }

  if (count_ >= kMaxFoodStacks) {
    return 0;
  }

  // Сдвигаем хвост, сохраняя порядок по DefId.
  for (std::size_t i = count_; i > index; --i) {
    stacks_[i] = stacks_[i - 1];
  }
  const double units = static_cast<double>(count);
  stacks_[index] = FoodStack{item, count, units, units};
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
  if (taken == stack.count) {
    // Позиция опустела: состояние порчи сбрасывается вместе с ней.
    for (std::size_t i = index; i + 1 < count_; ++i) {
      stacks_[i] = stacks_[i + 1];
    }
    --count_;
    stacks_[count_] = FoodStack{};
    return taken;
  }

  // Частичный забор сохраняет возраст оставшихся штук: уменьшаем и
  // непрерывный остаток, и свежую базу в той же пропорции.
  const double old_remaining = stack.spoil_remaining;
  const double old_fresh = stack.spoil_fresh;
  const double removed_units = static_cast<double>(taken);
  if (old_remaining > removed_units && old_fresh > 0.0) {
    const double new_remaining = old_remaining - removed_units;
    const double factor = new_remaining / old_remaining;
    double new_fresh = old_fresh * factor;
    if (new_fresh < new_remaining) {
      new_fresh = new_remaining;
    }
    stack.spoil_remaining = new_remaining;
    stack.spoil_fresh = new_fresh;
  } else {
    // Защитно для позиции без корректного учёта: считаем оставшиеся свежими.
    const double fresh_units = static_cast<double>(stack.count - taken);
    stack.spoil_remaining = fresh_units;
    stack.spoil_fresh = fresh_units;
  }
  stack.count -= taken;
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

float spoil_ratio_for_shelf_life(float game_days, float shelf_life_s) noexcept {
  if (!(game_days > 0.0f) || !std::isfinite(game_days)) {
    return 0.0f;
  }
  if (!(shelf_life_s > 0.0f) || !std::isfinite(shelf_life_s)) {
    return 0.0f;
  }
  // Считаем в double: сроки хранения — секунды вплоть до десятилетий, и
  // произведение game_days * 86400 не должно терять точность.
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

std::uint32_t FoodStock::spoil_stacks(float game_days, float uniform_ratio, ShelfLifeLookup lookup,
                                      const void* context) noexcept {
  std::uint64_t removed = 0;
  // Идём с конца: удаление позиции сдвигает только уже обработанный хвост,
  // поэтому индексы ещё не обработанных позиций не меняются. Снимок и
  // выделение памяти не нужны.
  for (std::size_t n = count_; n > 0; --n) {
    const std::size_t index = n - 1;
    if (index >= count_) { // защитно: не бывает при обходе с конца
      continue;
    }
    const FoodStack& stack = stacks_[index];
    const float ratio = lookup != nullptr
                            ? spoil_ratio_for_shelf_life(game_days, lookup(stack.item, context))
                            : uniform_ratio;
    if (!(ratio > 0.0f) || !std::isfinite(ratio)) {
      continue;
    }

    double remaining = stack.spoil_remaining;
    double fresh = stack.spoil_fresh;
    if (!(remaining > 0.0) || !(fresh > 0.0) || !std::isfinite(remaining) ||
        !std::isfinite(fresh)) {
      // Защитно: позиция без корректного учёта считается свежей.
      remaining = static_cast<double>(stack.count);
      fresh = remaining;
    }

    double new_remaining = 0.0;
    if (ratio < 1.0f) {
      const double loss = fresh * static_cast<double>(ratio);
      if (loss < remaining) {
        new_remaining = remaining - loss;
      }
    }
    if (!(new_remaining > 0.0)) {
      removed += stack.count;
      for (std::size_t i = index; i + 1 < count_; ++i) {
        stacks_[i] = stacks_[i + 1];
      }
      --count_;
      stacks_[count_] = FoodStack{};
      continue;
    }

    const std::uint32_t before = stack.count;
    const double rounded = std::ceil(new_remaining);
    const std::uint32_t after =
        rounded < static_cast<double>(before) ? static_cast<std::uint32_t>(rounded) : before;
    stacks_[index].count = after;
    stacks_[index].spoil_remaining = new_remaining;
    stacks_[index].spoil_fresh = fresh;
    removed += before - after;
  }
  constexpr std::uint64_t kRemovedMax = std::numeric_limits<std::uint32_t>::max();
  return removed > kRemovedMax ? static_cast<std::uint32_t>(kRemovedMax)
                               : static_cast<std::uint32_t>(removed);
}

std::uint32_t spoil_food(FoodStock& stock, float ratio) noexcept {
  if (!(ratio > 0.0f) || !std::isfinite(ratio)) {
    return 0;
  }
  return stock.spoil_stacks(0.0f, ratio, nullptr, nullptr);
}

std::uint32_t spoil_day(FoodStock& stock, float game_days, float shelf_life_s) noexcept {
  const float ratio = spoil_ratio_for_shelf_life(game_days, shelf_life_s);
  if (!(ratio > 0.0f)) {
    return 0;
  }
  return stock.spoil_stacks(game_days, ratio, nullptr, nullptr);
}

std::uint32_t spoil_day(FoodStock& stock, float game_days, ShelfLifeLookup lookup,
                        const void* context) noexcept {
  if (!(game_days > 0.0f) || !std::isfinite(game_days) || lookup == nullptr) {
    return 0;
  }
  return stock.spoil_stacks(game_days, 0.0f, lookup, context);
}

double sanitize_ema_alpha(double alpha) noexcept {
  if (!std::isfinite(alpha) || !(alpha > 0.0) || alpha > 1.0) {
    return 1.0;
  }
  return alpha;
}

double ema_next(double current, double sample, double alpha) noexcept {
  const double a = sanitize_ema_alpha(alpha);
  const double base = std::isfinite(current) ? current : 0.0;
  const double next_sample = std::isfinite(sample) ? sample : 0.0;
  const double next = base + a * (next_sample - base);
  return std::isfinite(next) ? next : next_sample;
}

std::int64_t food_need_units(std::int64_t future_pop, std::int64_t herd_feed_units,
                             std::int64_t culture_upkeep_units, double spoil_per_day,
                             double food_per_resident_per_day_units) noexcept {
  const double residents_rate = nonneg_finite(food_per_resident_per_day_units);
  const double pop = static_cast<double>(clamp_nonneg(future_pop));
  const std::int64_t residents = ceil_units(pop * residents_rate);
  std::int64_t total = saturating_add(residents, herd_feed_units);
  total = saturating_add(total, culture_upkeep_units);
  total = saturating_add(total, ceil_units(spoil_per_day));
  return total;
}

std::int64_t water_need_units(std::int64_t future_pop,
                              double water_per_resident_per_day_units) noexcept {
  const double rate = nonneg_finite(water_per_resident_per_day_units);
  const double pop = static_cast<double>(clamp_nonneg(future_pop));
  return ceil_units(pop * rate);
}

std::int64_t food_reserve_units(std::int64_t future_pop,
                                std::int64_t reserve_per_resident_units) noexcept {
  return reserve_units_impl(future_pop, reserve_per_resident_units);
}

std::int64_t water_reserve_units(std::int64_t future_pop,
                                 std::int64_t reserve_per_resident_units) noexcept {
  return reserve_units_impl(future_pop, reserve_per_resident_units);
}

double spoil_per_day_units(std::int64_t fresh_units, std::int64_t stored_units,
                           float fresh_shelf_life_s, float stored_shelf_life_s) noexcept {
  const double fresh = static_cast<double>(clamp_nonneg(fresh_units));
  const double stored = static_cast<double>(clamp_nonneg(stored_units));
  const double fresh_ratio =
      static_cast<double>(spoil_ratio_for_shelf_life(1.0f, fresh_shelf_life_s));
  const double stored_ratio =
      static_cast<double>(spoil_ratio_for_shelf_life(1.0f, stored_shelf_life_s));
  const double loss = fresh * fresh_ratio + stored * stored_ratio;
  return std::isfinite(loss) && loss > 0.0 ? loss : 0.0;
}

FoodStorage::FoodStorage(std::int64_t cap_units) noexcept {
  const std::int64_t max_cap = static_cast<std::int64_t>(std::numeric_limits<std::uint32_t>::max());
  if (cap_units <= 0) {
    cap_ = 0;
  } else if (cap_units > max_cap) {
    cap_ = max_cap;
  } else {
    cap_ = cap_units;
  }
}

std::int64_t FoodStorage::fresh() const noexcept {
  return static_cast<std::int64_t>(fresh_.count_of(kBucketItem));
}

std::int64_t FoodStorage::stored() const noexcept {
  return static_cast<std::int64_t>(stored_.count_of(kBucketItem));
}

std::int64_t FoodStorage::total() const noexcept {
  return fresh() + stored();
}

bool FoodStorage::empty() const noexcept {
  return fresh_.empty() && stored_.empty();
}

void FoodStorage::clear() noexcept {
  fresh_.clear();
  stored_.clear();
}

std::int64_t FoodStorage::add(FoodBucket bucket, std::int64_t units) noexcept {
  if (units <= 0) {
    return 0;
  }
  const std::int64_t current = total();
  if (cap_ <= current) {
    return 0;
  }
  const std::int64_t room = cap_ - current;
  std::int64_t allowed = units < room ? units : room;
  const std::int64_t max_u32 = static_cast<std::int64_t>(std::numeric_limits<std::uint32_t>::max());
  if (allowed > max_u32) {
    allowed = max_u32;
  }
  FoodStock& target = bucket == FoodBucket::Stored ? stored_ : fresh_;
  return static_cast<std::int64_t>(target.add(kBucketItem, static_cast<std::uint32_t>(allowed)));
}

std::int64_t FoodStorage::take(std::int64_t units) noexcept {
  if (units <= 0) {
    return 0;
  }
  const std::int64_t max_u32 = static_cast<std::int64_t>(std::numeric_limits<std::uint32_t>::max());
  std::int64_t remaining = units;
  std::int64_t taken = 0;

  const std::int64_t want_fresh = remaining > max_u32 ? max_u32 : remaining;
  const std::uint32_t got_fresh = fresh_.take(kBucketItem, static_cast<std::uint32_t>(want_fresh));
  taken += static_cast<std::int64_t>(got_fresh);
  remaining -= static_cast<std::int64_t>(got_fresh);

  if (remaining > 0) {
    const std::int64_t want_stored = remaining > max_u32 ? max_u32 : remaining;
    const std::uint32_t got_stored =
        stored_.take(kBucketItem, static_cast<std::uint32_t>(want_stored));
    taken += static_cast<std::int64_t>(got_stored);
  }
  return taken;
}

std::uint32_t FoodStorage::spoil_day(float game_days) noexcept {
  const std::uint32_t removed_fresh = nd::spoil_day(fresh_, game_days, kFreshShelfLifeS);
  const std::uint32_t removed_stored = nd::spoil_day(stored_, game_days, kStoredShelfLifeS);
  const std::uint64_t sum =
      static_cast<std::uint64_t>(removed_fresh) + static_cast<std::uint64_t>(removed_stored);
  constexpr std::uint64_t kMax = std::numeric_limits<std::uint32_t>::max();
  return sum > kMax ? static_cast<std::uint32_t>(kMax) : static_cast<std::uint32_t>(sum);
}

double FoodStorage::spoil_per_day(float game_days) const noexcept {
  const double fresh_ratio =
      static_cast<double>(spoil_ratio_for_shelf_life(game_days, kFreshShelfLifeS));
  const double stored_ratio =
      static_cast<double>(spoil_ratio_for_shelf_life(game_days, kStoredShelfLifeS));
  const double loss =
      static_cast<double>(fresh()) * fresh_ratio + static_cast<double>(stored()) * stored_ratio;
  return std::isfinite(loss) && loss > 0.0 ? loss : 0.0;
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
