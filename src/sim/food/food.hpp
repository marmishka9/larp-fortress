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
//     за game_days суток накапливается доля game_days * 86400 / shelf_life_s;
//     потеря аддитивна по времени (N дневных вызовов эквивалентны одному
//     вызову за N суток), целые штуки списываются по мере накопления
//     непрерывного остатка позиции (см. раздел «Порча и консервация»).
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
// spoil_remaining/spoil_fresh — внутренний непрерывный учёт аддитивной порчи
// (M43-FOOD-03) в штуках (дробное значение). spoil_fresh — исходное «свежее»
// количество (с учётом добавлений), spoil_remaining — непрерывный остаток:
// видимые штуки на складе равны ceil(spoil_remaining), а потеря за вызов
// (spoil_fresh * доля) вычитается из spoil_remaining. Поля не часть логического
// API (снаружи видны только item/count): они сбрасываются при создании позиции,
// её опустошении/удалении и в clear(), копируются вместе со складом и потому
// не зависят от порядка вызовов и адресов. Инвариант:
// count - 1 < spoil_remaining <= count <= spoil_fresh.
struct FoodStack {
  DefId item = kInvalidDef;
  std::uint32_t count = 0;
  double spoil_remaining = 0.0;
  double spoil_fresh = 0.0;
};

// Колбэк `DefId -> срок хранения в секундах` (FoodDef::spoilage_s).
// `context` — заимствованный указатель вызывающего (например, реестр дефов);
// модуль его не владеет и не хранит. nullptr-колбэк означает «сведений нет»:
// позиции считаются непортящимися (доля 0), как неорганика в items.
// noexcept здесь намеренно нет: колбэк приходит из content/data, и навязывать
// ему спецификацию исключений — лишняя связность на границе зоны.
using ShelfLifeLookup = float (*)(DefId item, const void* context);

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
  friend std::uint32_t spoil_food(FoodStock& stock, float ratio) noexcept;
  friend std::uint32_t spoil_day(FoodStock& stock, float game_days, float shelf_life_s) noexcept;
  friend std::uint32_t spoil_day(FoodStock& stock, float game_days, ShelfLifeLookup lookup,
                                 const void* context) noexcept;

  // Индекс первого элемента с item >= запрошенного (lower_bound).
  std::size_t find_index(DefId item) const noexcept;

  // Общий шаг порчи всех позиций (M43-FOOD-03). lookup == nullptr — ко всем
  // позициям применяется uniform_ratio; иначе доля позиции вычисляется как
  // spoil_ratio_for_shelf_life(game_days, lookup(item, context)). Возвращает
  // суммарно удалённое количество штук.
  std::uint32_t spoil_stacks(float game_days, float uniform_ratio, ShelfLifeLookup lookup,
                             const void* context) noexcept;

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
// Порча аддитивна по времени:
//   * kSecondsPerDay — секунд в игровых сутках (86400);
//   * spoil_ratio_for_shelf_life(game_days, shelf_life_s) — доля запаса за
//     game_days суток: game_days * kSecondsPerDay / shelf_life_s;
//   * непортящийся предмет, отсутствие данных или мусорный срок
//     (<= 0, NaN, ±inf) дают долю 0 — «не портится», как в items;
//   * в каждой позиции FoodStack хранится непрерывный остаток
//     (spoil_remaining, дробные штуки) и исходное свежее количество
//     (spoil_fresh). Вызов с долей ratio вычитает spoil_fresh * ratio из
//     spoil_remaining; видимые целые штуки = ceil(spoil_remaining). Поэтому
//     дробная потеря не теряется: 100 шт. пеммикана (срок 180 сут) за 180
//     дневных вызовов теряют всё, как и при одном вызове на 180 сут; N
//     дневных вызовов и разовый вызов за N суток совпадают в пределах
//     округления float-доли и double-накопления.
//   * позиция опустошается, когда spoil_remaining доходит до 0, и удаляется
//     вместе с состоянием порчи. add() к живой позиции добавляет свежие
//     штуки в тот же учёт (возраст смешивается), take() сохраняет долю
//     остатка; при полном изъятии/обнулении позиции остаток сбрасывается.
//
// spoil_food(stock, ratio) — низкоуровневый вход для уже посчитанной доли
// (например, с поправкой на температуру/контейнер), а не вторая модель порчи.
// ---------------------------------------------------------------------------

inline constexpr float kSecondsPerDay = 86400.0f;

// Доля порчи позиции за game_days игровых суток при сроке хранения
// shelf_life_s секунд. game_days <= 0/NaN или shelf_life_s <= 0/NaN/±inf — 0.
// Порядок аргументов тот же, что у spoil_day(stock, game_days, shelf_life_s).
// Результат конечен и >= 0; для очень короткого срока может превышать 1
// (доля >= 1 трактуется как полная порча позиции).
float spoil_ratio_for_shelf_life(float game_days, float shelf_life_s) noexcept;

// Сколько штук из count потеряла бы свежая позиция за одну операцию с долей
// ratio: floor(count * ratio), но не больше count. ratio <= 0/NaN — 0;
// ratio >= 1 — count; count == 0 — 0. Вспомогательная одномоментная формула;
// накопительный остаток ведёт сам FoodStock в spoil_food/spoil_day.
std::uint32_t spoil_amount(std::uint32_t count, float ratio) noexcept;

// Порча всего склада одной долей ratio: из непрерывного остатка каждой
// позиции вычитается spoil_fresh * ratio, целые штуки списываются по мере
// пересечения границы, опустевшие позиции удаляются. Несколько вызовов
// складываются: 10 вызовов с ratio 0.05 эквивалентны одному с 0.5.
// Возвращает суммарно удалённое количество (с зажимом в uint32).
// ratio <= 0/NaN/±inf — no-op; ratio >= 1 съедает позиции целиком.
std::uint32_t spoil_food(FoodStock& stock, float ratio) noexcept;

// Одна операция за game_days игровых суток при одинаковом сроке хранения
// shelf_life_s у всех позиций (например, один вид запаса): доля каждой
// позиции — spoil_ratio_for_shelf_life(game_days, shelf_life_s), применяется
// аддитивно, как в spoil_food. Возвращает удалённое количество; game_days
// <= 0/NaN или непортящийся срок — no-op.
std::uint32_t spoil_day(FoodStock& stock, float game_days, float shelf_life_s) noexcept;

// То же, но срок хранения берётся из колбэка по DefId — так склад из свежего
// мяса и пеммикана портится по-разному (разные spoilage_s в данных), а зона
// остаётся без зависимости от data. lookup == nullptr или game_days <= 0/NaN —
// no-op (сведений нет). Порядок аргументов: game_days, затем срок.
std::uint32_t spoil_day(FoodStock& stock, float game_days, ShelfLifeLookup lookup,
                        const void* context) noexcept;

// ---------------------------------------------------------------------------
// Дневной баланс еды/воды (M47-FOOD-01, D-012/D-019).
//
// Единицы — целые «порции еды»/«порции воды», как в складской витрине.
// Формулы гейта миграции:
//   * food_need_units(pop, herd_feed, upkeep, spoil_per_day, food_rate) =
//     ceil(pop * food_rate) + herd_feed + upkeep + ceil(spoil_per_day);
//   * water_need_units(pop, water_rate) = ceil(pop * water_rate);
//   * food_reserve_units(pop, per_resident = 2) = pop * per_resident;
//   * water_reserve_units(pop, per_resident = 1) = pop * per_resident.
// Мусорные/отрицательные входы санитизируются в 0 (NaN/±inf -> 0), переполнение
// int64 насыщается. Все функции чистые, без глобального состояния.
//
// EMA зачисленного урожая/продукции: alpha = 2 / (harvest_ema_days + 1) = 0.25
// при 7 сутках, гейт открывается после migration_ema_warmup_days = 3 отсчётов.
// EmaState стартует с value = 0 и применяет alpha к каждому отсчёту:
// от 100,0,0,0 alpha=0.25 даёт 25.0, 18.75, 14.0625, 10.546875.
// ---------------------------------------------------------------------------

inline constexpr double kHarvestEmaAlpha = 0.25;
inline constexpr std::uint32_t kHarvestEmaDays = 7;
inline constexpr std::uint32_t kMigrationEmaWarmupDays = 3;
inline constexpr float kFreshShelfLifeDays = 14.0f;
inline constexpr float kStoredShelfLifeDays = 180.0f;
inline constexpr float kFreshShelfLifeS = kFreshShelfLifeDays * kSecondsPerDay;
inline constexpr float kStoredShelfLifeS = kStoredShelfLifeDays * kSecondsPerDay;
inline constexpr std::int64_t kFoodCapUnits = 2000;

// Санитизация alpha EMA в (0, 1]: NaN/±inf, <= 0 и > 1 дают 1.0.
double sanitize_ema_alpha(double alpha) noexcept;

// Один шаг EMA: next = current + alpha * (sample - current). Нечисловые
// current/sample трактуются как 0; результат конечен.
double ema_next(double current, double sample, double alpha = kHarvestEmaAlpha) noexcept;

// Фильтр EMA с числом отсчётов (для гейта прогрева). Первый отсчёт — обычный
// шаг от нуля, поэтому после < warmup_days гейт миграции закрыт.
struct EmaState {
  double value = 0.0;
  std::uint32_t samples = 0;

  void reset() noexcept {
    value = 0.0;
    samples = 0;
  }

  double sample(double sample_value, double alpha = kHarvestEmaAlpha) noexcept {
    value = ema_next(value, sample_value, alpha);
    ++samples;
    return value;
  }

  bool warmed_up(std::uint32_t warmup_days = kMigrationEmaWarmupDays) const noexcept {
    return samples >= warmup_days;
  }
};

// Целые потребности/резервы гейта миграции (см. формулы выше).
std::int64_t food_need_units(std::int64_t future_pop, std::int64_t herd_feed_units,
                             std::int64_t culture_upkeep_units, double spoil_per_day = 0.0,
                             double food_per_resident_per_day_units = 1.0) noexcept;
std::int64_t water_need_units(std::int64_t future_pop,
                              double water_per_resident_per_day_units = 1.0) noexcept;
std::int64_t food_reserve_units(std::int64_t future_pop,
                                std::int64_t reserve_per_resident_units = 2) noexcept;
std::int64_t water_reserve_units(std::int64_t future_pop,
                                 std::int64_t reserve_per_resident_units = 1) noexcept;

// Средняя дробная суточная порча ведер (1/14 свежего + 1/180 хранимого от
// целых порций). Это оценка для гейта; сама порча ведёт FoodStorage через
// spoil_day/FoodStack (D-019) и списывает ceil-переходы.
double spoil_per_day_units(std::int64_t fresh_units, std::int64_t stored_units,
                           float fresh_shelf_life_s = kFreshShelfLifeS,
                           float stored_shelf_life_s = kStoredShelfLifeS) noexcept;

// Ведро склада еды (M47, D-012/D-019).
enum class FoodBucket : std::uint8_t { Fresh = 0, Stored = 1 };

// Склад еды из двух ведер fresh (срок 14 сут) и stored (180 сут), общий
// потолок kFoodCapUnits (по умолчанию 2000). Каждое ведро — FoodStock с одной
// позицией, поэтому порча, накопление double-остатка, ceil видимых порций,
// смешивание возраста при добавлении и частичный забор идут существующей
// моделью D-019 (spoil_day/FoodStack), без второй формулы порчи.
// Потребление (take) берёт сначала fresh, затем stored; переполнение при add
// не принимается (вызывающий считает его потерями).
class FoodStorage {
public:
  static constexpr std::int64_t kDefaultCapUnits = kFoodCapUnits;

  FoodStorage() noexcept = default;
  explicit FoodStorage(std::int64_t cap_units) noexcept;

  std::int64_t cap() const noexcept {
    return cap_;
  }
  std::int64_t fresh() const noexcept;
  std::int64_t stored() const noexcept;
  std::int64_t total() const noexcept;
  bool empty() const noexcept;

  void clear() noexcept;

  // Кладёт units в ведро с учётом общего потолка; возвращает принятое
  // количество (остаток сверх потолка не принят — это потери у вызывающего).
  // Неизвестное значение enum трактуется как Fresh; units <= 0 — 0.
  std::int64_t add(FoodBucket bucket, std::int64_t units) noexcept;

  // Списывает units: сначала fresh, затем stored. Возвращает реально взятое.
  std::int64_t take(std::int64_t units) noexcept;

  // Порча обоих ведер за game_days (по умолчанию 1 сутки) по D-019.
  // Возвращает суммарно списанные целые порции.
  std::uint32_t spoil_day(float game_days = 1.0f) noexcept;

  // Дробная средняя потеря за game_days суток (fresh * доля + stored * доля)
  // для оценки spoil_per_day в food_need_units.
  double spoil_per_day(float game_days = 1.0f) const noexcept;

private:
  static constexpr DefId kBucketItem = 1;
  FoodStock fresh_;
  FoodStock stored_;
  std::int64_t cap_ = kDefaultCapUnits;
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
