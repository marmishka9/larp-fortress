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
//     шкалой 0..100 через hunger_value()/add_hunger_points();
//   * порча (spoil_food/spoil_day) — доля от срока хранения FoodDef::spoilage_s:
//     за сутки теряется доля game_days * 86400 / shelf_life_s, потери позиции —
//     floor(count * доля) штук (см. раздел «Порча и консервация»).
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

// ---------------------------------------------------------------------------
// Порча и консервация (M43-FOOD-03).
//
// Единая модель (согласована с M6-ITEMS-01 и data): срок хранения еды задаёт
// FoodDef::spoilage_s из include/contracts/data.hpp — секунды при комнатной
// температуре. Консервация уже отражена в этом сроке в данных (мясо ~2 суток,
// сушёное ~90, пеммикан ~180, консервы ~10 лет; теги tag:preserved/tag:canned
// стоят на тех же дефах), поэтому модуль не вводит второй набор фиксированных
// множителей и не дублирует таблицу классов консервации. Модуль не читает
// Registry: соответствие DefId -> spoilage_s передаёт вызывающая сторона
// колбэком ShelfLifeLookup, поэтому зона sim/food не зависит от data.
//
// Единицы:
//   * kSecondsPerDay — секунд в игровых сутках (86400);
//   * spoil_ratio_for_shelf_life() — доля запаса за game_days суток:
//     game_days * kSecondsPerDay / shelf_life_s; spoil_amount зажимает её
//     сверху в count;
//   * непортящийся предмет, отсутствие данных или мусорный срок
//     (<= 0, NaN, ±inf) дают долю 0 — «не портится», как в items;
//   * потери позиции — floor(count * ratio) целых штук.
//
// spoil_food(stock, ratio) — низкоуровневый вход для уже посчитанной доли
// (например, с поправкой на температуру/контейнер), а не вторая модель порчи.
// ---------------------------------------------------------------------------

inline constexpr float kSecondsPerDay = 86400.0f;

// Доля порчи позиции за game_days игровых суток при сроке хранения
// shelf_life_s секунд. game_days <= 0/NaN или shelf_life_s <= 0/NaN/±inf — 0.
// Результат конечен и >= 0; для очень короткого срока может превышать 1
// (spoil_amount зажимает потери в count).
float spoil_ratio_for_shelf_life(float shelf_life_s, float game_days = 1.0f) noexcept;

// Колбэк `DefId -> срок хранения в секундах` (FoodDef::spoilage_s).
// `context` — заимствованный указатель вызывающего (например, реестр дефов);
// модуль его не владеет и не хранит. nullptr-колбэк означает «сведений нет»:
// позиции считаются непортящимися (доля 0), как неорганика в items.
// noexcept здесь намеренно нет: колбэк приходит из content/data, и навязывать
// ему спецификацию исключений — лишняя связность на границе зоны.
using ShelfLifeLookup = float (*)(DefId item, const void* context);

// Сколько штук из count потеряет позиция при доле ratio:
// floor(count * ratio), но не больше count. ratio <= 0/NaN — 0; ratio >= 1 —
// count. count == 0 — 0.
std::uint32_t spoil_amount(std::uint32_t count, float ratio) noexcept;

// Порча всего склада одной долей ratio: каждая позиция теряет
// spoil_amount(), опустевшие позиции удаляются. Возвращает суммарно
// удалённое количество (с зажимом в uint32). ratio <= 0/NaN — no-op;
// ratio > 1 трактуется как 1, чтобы склад не ушёл в минус.
std::uint32_t spoil_food(FoodStock& stock, float ratio) noexcept;

// Одна операция за game_days игровых суток при одинаковом сроке хранения
// shelf_life_s у всех позиций (например, один вид запаса): каждая позиция
// теряет spoil_amount(count, spoil_ratio_for_shelf_life(shelf_life_s,
// game_days)). Возвращает удалённое количество; game_days <= 0/NaN или
// непортящийся срок — no-op.
std::uint32_t spoil_day(FoodStock& stock, float game_days, float shelf_life_s) noexcept;

// То же, но срок хранения берётся из колбэка по DefId — так склад из свежего
// мяса и пеммикана портится по-разному (разные spoilage_s в данных), а зона
// остаётся без зависимости от data. lookup == nullptr — no-op (сведений нет).
std::uint32_t spoil_day(FoodStock& stock, float game_days, ShelfLifeLookup lookup,
                        const void* context) noexcept;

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
