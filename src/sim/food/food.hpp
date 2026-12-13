#pragma once

// ---------------------------------------------------------------------------
// src/sim/food/food.hpp — еда: склад, блюда, столовая и приём пищи (M5-FOOD-01).
//
// Зона: src/sim/food/** (AGENTS.md §2). Контракты: include/contracts/core.hpp,
// include/contracts/sim.hpp (Needs), include/contracts/data.hpp (DefId).
//
// Единицы:
//   * FoodStock хранит предметы по DefId и количество в штуках. Отрицательного
//     количества не бывает: take() возвращает, сколько реально удалось взять;
//   * Meal::nutrition — пункты голода 0..100, которые блюдо восстанавливает;
//   * Meal::eat_seconds — игровые/реальные секунды до конца приёма пищи;
//   * Needs::hunger в контракте — байт 0..255, снаружи работаем с логической
//     шкалой 0..100 через hunger_value()/add_hunger_points().
//
// Детерминизм: у модуля нет глобального состояния. Порядок ингредиентов склада
// стабилен (сортировка по DefId), выбор блюда идёт по порядку каталога —
// одинаковый вход даёт одинаковый выход. Горячий путь не аллокает: склад —
// фиксированный массив, приём пищи — арифметика.
// ---------------------------------------------------------------------------

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "contracts/core.hpp"
#include "contracts/sim.hpp"

namespace nd {

// Максимум различных предметов (блюд) на одном складе. Фиксированная ёмкость
// убирает выделение памяти из горячего пути и делает поведение при переполнении
// определённым: add() нового предмета сверх лимита возвращает 0.
inline constexpr std::size_t kMaxFoodStacks = 256;

// Одна позиция склада: предмет и его количество (штуки, 1..UINT32_MAX).
struct FoodStack {
  DefId item = kInvalidDef;
  std::uint32_t count = 0;
};

// Общий склад еды. Позиции хранятся отсортированными по item, поэтому поиск
// логарифмический, а перебор stacks() стабилен по DefId.
class FoodStock {
public:
  static constexpr std::size_t capacity() noexcept {
    return kMaxFoodStacks;
  }

  // Добавляет count штук item к существующей позиции или заводит новую.
  // Возвращает реально добавленное количество: 0 для kInvalidDef/count == 0,
  // при переполнении uint32 и когда склад заполнен, а item новый.
  std::uint32_t add(DefId item, std::uint32_t count) noexcept;

  // Забирает не больше count штук item. Возвращает взятое: 0, если позиции нет
  // или count == 0. Количество никогда не уходит в минус — пустая позиция
  // удаляется.
  std::uint32_t take(DefId item, std::uint32_t count) noexcept;

  std::uint32_t count_of(DefId item) const noexcept;
  bool has(DefId item) const noexcept;

  // Сумма всех позиций; 0 для пустого склада.
  std::uint32_t total() const noexcept;
  bool empty() const noexcept;
  std::size_t stack_count() const noexcept;

  // Стабильный вид по возрастанию DefId.
  std::span<const FoodStack> stacks() const noexcept;

  void clear() noexcept;

private:
  // Индекс первого элемента с item >= запрошенного (lower_bound).
  std::size_t find_index(DefId item) const noexcept;

  std::array<FoodStack, kMaxFoodStacks> stacks_{};
  std::size_t count_ = 0;
};

// Описание блюда. `item` — предмет на складе; `nutrition` — сколько пунктов
// голода восстанавливает один приём; `eat_seconds` — сколько это занимает.
// Блюдо считается годным, если заданы item, положительные nutrition и
// eat_seconds.
struct Meal {
  DefId item = kInvalidDef;
  float nutrition = 0.0f;
  float eat_seconds = 0.0f;

  bool valid() const noexcept {
    return item != kInvalidDef && nutrition > 0.0f && eat_seconds > 0.0f;
  }
};

// Выбирает блюдо для голодного жителя. Порядок meals — это порядок меню/
// предпочтения: возвращается первое годное блюдо, которое есть на складе.
// Возвращает nullptr, если житель уже сыт (hunger >= 100), голод NaN или на
// складе нет ни одного блюда из каталога. Указатель заимствован и живёт, пока
// жив массив meals.
const Meal* choose_meal(float hunger, const FoodStock& stock, std::span<const Meal> meals) noexcept;

// Столовая с фиксированным числом мест. Место занимается на время приёма пищи
// и освобождается по его завершении. При seats == 0 столовая всегда занята.
class DiningHall {
public:
  DiningHall() noexcept = default;
  explicit DiningHall(std::uint32_t seats) noexcept : seats_(seats) {}

  std::uint32_t seats() const noexcept {
    return seats_;
  }
  std::uint32_t occupied() const noexcept {
    return occupied_;
  }
  std::uint32_t free_seats() const noexcept {
    return occupied_ < seats_ ? seats_ - occupied_ : 0;
  }
  bool full() const noexcept {
    return occupied_ >= seats_;
  }

  // Занимает одно место. false, если свободных нет.
  bool take_seat() noexcept;
  // Освобождает одно место. false, если никто не занят.
  bool free_seat() noexcept;

private:
  std::uint32_t seats_ = 0;
  std::uint32_t occupied_ = 0;
};

// Активный приём пищи одного жителя. Пока active() истинно, блюдо уже списано
// со склада, а место в столовой занято.
struct MealInProgress {
  DefId item = kInvalidDef;
  float nutrition = 0.0f;
  float eat_seconds = 0.0f;
  float eaten_seconds = 0.0f;

  bool active() const noexcept {
    return item != kInvalidDef && eaten_seconds < eat_seconds;
  }
};

// Начинает приём конкретного блюда: списывает одну штуку со склада и занимает
// место. При пустом складе или полной столовой возвращает false, ничего не
// меняя. Уже идущий приём повторно не начинается.
bool begin_meal(MealInProgress& out, const Meal& meal, FoodStock& stock, DiningHall& hall) noexcept;

// Удобная обёртка: choose_meal() + begin_meal(). false, если есть нечего/негде.
bool begin_meal(MealInProgress& out, float hunger, FoodStock& stock, DiningHall& hall,
                std::span<const Meal> meals) noexcept;

// Продвигает приём пищи на dt секунд. Пока eat_seconds не набрано, голод не
// меняется и возвращается 0. В момент завершения восстанавливает Hunger на
// nutrition (с зажимом в 0..100), освобождает место и сбрасывает MealInProgress.
// Возвращает реально восстановленные пункты голода (0, если ещё едим или
// приёма нет). dt <= 0/NaN — no-op.
float eat(MealInProgress& meal, Needs& needs, DiningHall& hall, float dt) noexcept;

// Логическое значение Hunger 0..100 из контрактного байта 0..255.
float hunger_value(const Needs& needs) noexcept;

// Прибавляет пункты голода 0..100 с округлением в единицы хранения и зажимом.
// Отрицательные/нечисловые значения игнорируются.
void add_hunger_points(Needs& needs, float points) noexcept;

} // namespace nd
