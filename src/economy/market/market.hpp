#pragma once

// ---------------------------------------------------------------------------
// src/economy/market/market.hpp — рынок, цены, supply/demand (M8-MARKET-02).
//
// Зона: src/economy/market/** (AGENTS.md §2). Контракт: contracts/economy.hpp.
//
// Модель (docs/SPEC.md §14):
//   * 49 товарных категорий (GoodCategory); контрактный Market — 64 слота
//     kGoodCount, первые kCategoryCount занимают категории;
//   * у каждого товара своё состояние: текущая цена, supply, demand, базовая
//     цена/объём, региональный модификатор, чувствительность к войне и сезону,
//     эластичность и коэффициент дневного сглаживания;
//   * ежедневное обновление (update_daily): цена тянется к цели
//     base * regional * season * war * deficit * pressure(demand/supply), где
//     pressure = 1 + elasticity * (demand/supply - 1) зажата в
//     [kPressureMin, kPressureMax]. Рост спроса повышает цену, рост
//     предложения — понижает; эластичность задаёт масштаб реакции, а зажим
//     не даёт цене уйти в 0/бесконечность;
//   * дневное сглаживание: цена движется к цели на smoothing за день
//     (smoothing — из профиля категории, 0.02..1.0), поэтому шок не
//     «перескакивает» равновесие за один тик;
//   * supply/demand релаксируют к своим естественным уровням; баланс
//     (demand/supply) доступен как ratio/deficit/excess/Balance;
//   * bid < ask (спред), репутация [-1, 1] двигает обе цены в пользу игрока:
//     ask падает, bid растёт, но ask >= bid всегда (арбитража нет);
//   * опциональный дневной джиттер детерминирован от seed/day/товара:
//     одинаковые seed и число дней дают одинаковые цены на любой машине;
//   * у товара есть кольцевая история цен на фиксированное окно kHistoryDays
//     (M30-MARKET-02): update_daily пишет ровно одну точку за день, history()
//     отдаёт свежие первыми, trend() сравнивает края окна, volume() копит
//     фактические единицы сделок buy + sell;
//   * M46-ECON-01: поверх истории работают аналитика и спред. moving_average()
//     даёт среднюю цену закрытия окна, volatility() — коэффициент вариации
//     (стандартное отклонение / среднее) в [0, kMaxVolatility]. Волатильный
//     товар торгуется с более широким спредом: half-spread умножается на
//     min(1 + kVolatilitySpreadGain * volatility, kMaxSpreadFactor). Спокойный
//     рынок без истории даёт прежний kHalfSpread, поэтому арбитража по-прежнему
//     нет (ask >= bid при любой репутации).
//
// Без глобального состояния: всё состояние рынка принадлежит экземпляру
// MarketSystem. Таблица профилей товаров — compile-time константа
// (immutable), а не изменяемое глобальное состояние. Цикл обновления не
// выделяет память: goods_ (вместе с кольцами истории) растёт только в
// конструкторе.
// ---------------------------------------------------------------------------

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "contracts/economy.hpp"

namespace nd {
namespace market {

// Товарные категории (~40+, SPEC §14). Значения входят в формат данных и в
// индексацию Market; добавлять перед Count, не перенумеровывать.
enum class GoodCategory : std::uint8_t {
  Grain = 0,
  Meat = 1,
  Fish = 2,
  Fruit = 3,
  Vegetables = 4,
  PreservedFood = 5,
  Rations = 6,
  Spices = 7,
  Water = 8,
  Alcohol = 9,
  Tea = 10,
  Coffee = 11,
  Medicine = 12,
  Bandages = 13,
  Herbs = 14,
  Wood = 15,
  Stone = 16,
  Ore = 17,
  Metal = 18,
  Cloth = 19,
  Leather = 20,
  Chemicals = 21,
  Glass = 22,
  Ceramic = 23,
  Rubber = 24,
  Plastic = 25,
  Fuel = 26,
  MechanicalParts = 27,
  Electronics = 28,
  Batteries = 29,
  Wire = 30,
  Gunpowder = 31,
  Explosives = 32,
  MeleeWeapons = 33,
  RangedWeapons = 34,
  Ammunition = 35,
  Armor = 36,
  Tools = 37,
  Jewelry = 38,
  Art = 39,
  Books = 40,
  Paper = 41,
  Tobacco = 42,
  Narcotics = 43,
  Livestock = 44,
  Seeds = 45,
  LuxuryGoods = 46,
  Scrap = 47,
  Contraband = 48,
  Count = 49,
};

inline constexpr std::size_t kCategoryCount = static_cast<std::size_t>(GoodCategory::Count);

// Сезон влияет на цену через seasonal_bias профиля товара.
enum class Season : std::uint8_t {
  Spring = 0,
  Summer = 1,
  Autumn = 2,
  Winter = 3,
};

// Знак рыночного баланса товара: ratio = demand / (supply + eps).
// Balanced — ratio в пределах kBalanceDeadband от 1.
enum class Balance : std::uint8_t {
  Excess = 0,
  Balanced = 1,
  Deficit = 2,
};

// Базовый профиль товара. Immutable: задаёт равновесные значения, от которых
// считаются текущие цена/supply/demand, а также реакцию цены на дисбаланс.
struct GoodProfile {
  float base_price;  // равновесная цена за единицу, > 0
  float base_supply; // естественный объём предложения
  float base_demand; // естественный объём спроса
  float war_bias;    // 0..1: насколько война поднимает цену
  float season_bias; // -1..1: >0 дороже зимой, <0 дороже летом
  float elasticity;  // kMinElasticity..kMaxElasticity: масштаб реакции цены
  float smoothing;   // kMinSmoothing..kMaxSmoothing: доля дневного сглаживания
};

// Профиль по категории. Для GoodCategory::Count и дальше — нейтральный
// fallback. Возвращает ссылку на compile-time константу.
const GoodProfile& good_profile(GoodCategory category) noexcept;

// Коэффициенты модели (единый источник истины, используются в реализации).
inline constexpr float kPriceAdaptation = 0.2f;   // сглаживание по умолчанию
inline constexpr float kSupplyRelax = 0.05f;      // релаксация supply к базе
inline constexpr float kDemandRelax = 0.05f;      // релаксация demand к базе
inline constexpr float kElasticity = 0.5f;        // эластичность по умолчанию
inline constexpr float kHalfSpread = 0.06f;       // полуспред bid/ask
inline constexpr float kReputationImpact = 0.05f; // сдвиг цены на единицу реп.
inline constexpr float kMinPriceFactor = 0.05f;   // нижняя граница к base_price
inline constexpr float kMaxPriceFactor = 20.0f;   // верхняя граница к base_price
inline constexpr float kWarPriceScale = 0.6f;     // вклад войны в цену
inline constexpr float kDeficitPriceScale = 0.5f; // вклад внешнего дефицита
inline constexpr float kSupplyEpsilon = 1e-3f;    // защита от деления на 0
inline constexpr float kMaxSupply = 1e9f;         // потолок накопленного supply

// Границы параметров категории. Выход за них зажимается в сеттерах.
inline constexpr float kMinElasticity = 0.05f;
inline constexpr float kMaxElasticity = 1.5f;
inline constexpr float kMinSmoothing = 0.02f;
inline constexpr float kMaxSmoothing = 1.0f;

// Границы pressure(demand/supply): цена не уходит в 0 и не растёт без предела.
inline constexpr float kPressureMin = 0.1f;
inline constexpr float kPressureMax = 10.0f;

// Потолок регионального множителя: защита от inf/NaN в unit_scale.
inline constexpr float kMaxRegional = 100.0f;

// Мёртвая зона классификации баланса (в долях от ratio).
inline constexpr float kBalanceDeadband = 0.05f;

// Дневной джиттер: по умолчанию выключен, амплитуда в [0, kMaxDailyNoise].
inline constexpr float kMaxDailyNoise = 0.25f;
inline constexpr std::uint64_t kDefaultSeed = 0x9E3779B97F4A7C15ull;

// Окно истории цен: фиксированное, на товар, 30 дней. Кольцо предвыделено в
// конструкторе/reset_defaults, поэтому update_daily не аллоцирует.
inline constexpr std::size_t kHistoryDays = 30;

// Аналитика цен и волатильный спред (M46-ECON-01).
// Окно волатильности короче полной истории: реакция на свежие шоки, а не на
// месяц назад. Оба значения — чистые функции кольца, без состояния.
//
// Численное обоснование (M47-ECON-LATE, D-014):
//   * kVolatilityDays = 14 — половина 30-дневной истории: 14 точек уже гасят
//     однодневный шум, но ещё помнят недавний шок (месяц назад — нет);
//   * множитель полуспреда = min(1 + kVolatilitySpreadGain * vol, kMaxSpreadFactor).
//     Спокойный рынок (CV ~0.05..0.10) даёт 1.075..1.15, то есть полуспред
//     0.06 → 0.0645..0.069 (+7.5..15% к спреду), дневной шок ±20% на окне 14
//     даёт CV ~0.20 → 1.30 (полуспред 0.078); kVolatilitySpreadGain = 1.5 —
//     это 1.5 единицы множителя на единицу CV;
//   * потолок kMaxSpreadFactor = 2.0 достигается при vol = (2.0 - 1.0) / 1.5
//     = 0.6667: выше спред уже не растёт. При этом kHalfSpread * 2 = 0.12 < 1,
//     поэтому bid остаётся положительным (static_assert ниже);
//   * kMaxVolatility = 2.0 — потолок возврата volatility() (отображение и
//     защита от вырожденного CV), а НЕ второй предел спреда: он не влияет на
//     half_spread, потому что потолок спреда наступает уже при vol ≈ 0.667.
//     Осмысленных ручек спреда две — gain и cap; kMaxVolatility только clamp.
inline constexpr std::size_t kVolatilityDays = 14;
// kMaxVolatility — только потолок возврата volatility() (отображение и защита
// от вырожденного CV), НЕ второй балансовый предел спреда: единственный
// предел спреда — kMaxSpreadFactor (достигается уже при vol ≈ 0.667).
inline constexpr float kMaxVolatility = 2.0f;
inline constexpr float kVolatilitySpreadGain = 1.5f; // ×CV: при vol 0.667 упирается в cap 2.0
// Единственный потолок множителя полуспреда (×2).
inline constexpr float kMaxSpreadFactor = 2.0f;
static_assert(kVolatilitySpreadGain > 0.0f, "spread gain must be positive to reach its cap");
static_assert(kMaxSpreadFactor >= 1.0f, "spread factor cap must not undercut kHalfSpread");
static_assert(kHalfSpread * kMaxSpreadFactor < 1.0f,
              "max spread must stay below price: bid stays positive");

// Рынок одного региона (или одной площадки). Состояние целиком принадлежит
// экземпляру; копирование допустимо и даёт независимый рынок.
class MarketSystem {
public:
  struct TradeResult {
    float units = 0.0f; // сколько реально куплено/продано
    float value = 0.0f; // стоимость покупки или выручка продажи
    bool ok = false;    // units > 0
  };

  // `good_count` >= 1; по умолчанию — все категории. `region` — метка региона
  // (пока только для читаемости/сейва; модификаторы задаются отдельно).
  explicit MarketSystem(std::uint16_t region = 0, std::size_t good_count = kCategoryCount);

  std::uint16_t region() const noexcept {
    return region_;
  }
  std::size_t good_count() const noexcept {
    return goods_.size();
  }

  // Сброс товаров к профилям, регионального множителя к 1.0 и внешних
  // модификаторов/seed/дня к значениям по умолчанию.
  void reset_defaults();

  // --- Доступ к состоянию (по индексу товара) -----------------------------
  float price(std::size_t good) const noexcept;
  float supply(std::size_t good) const noexcept;
  float demand(std::size_t good) const noexcept;
  float base_price(std::size_t good) const noexcept;
  float elasticity(std::size_t good) const noexcept;
  float smoothing(std::size_t good) const noexcept;
  float regional(std::size_t good) const noexcept;

  // --- Доступ к состоянию (по категории) ----------------------------------
  static constexpr std::size_t index(GoodCategory category) noexcept {
    return static_cast<std::size_t>(category);
  }
  float price(GoodCategory good) const noexcept {
    return price(index(good));
  }
  float supply(GoodCategory good) const noexcept {
    return supply(index(good));
  }
  float demand(GoodCategory good) const noexcept {
    return demand(index(good));
  }
  float base_price(GoodCategory good) const noexcept {
    return base_price(index(good));
  }
  float elasticity(GoodCategory good) const noexcept {
    return elasticity(index(good));
  }
  float smoothing(GoodCategory good) const noexcept {
    return smoothing(index(good));
  }
  float regional(GoodCategory good) const noexcept {
    return regional(index(good));
  }

  // --- Баланс спроса и предложения ----------------------------------------
  // ratio = demand / (supply + kSupplyEpsilon); 1.0 — равновесие.
  // Нет товара по индексу — 1.0 / 0 / Balanced.
  float demand_ratio(std::size_t good) const noexcept;
  float deficit_ratio(std::size_t good) const noexcept; // max(0, ratio - 1)
  float excess_ratio(std::size_t good) const noexcept;  // max(0, 1 - ratio)
  Balance balance(std::size_t good) const noexcept;
  float demand_ratio(GoodCategory good) const noexcept {
    return demand_ratio(index(good));
  }
  float deficit_ratio(GoodCategory good) const noexcept {
    return deficit_ratio(index(good));
  }
  float excess_ratio(GoodCategory good) const noexcept {
    return excess_ratio(index(good));
  }
  Balance balance(GoodCategory good) const noexcept {
    return balance(index(good));
  }

  // --- Правки состояния (для сценариев, сейва и тестов) -------------------
  // Все значения санируются: цена зажимается в [base*min, base*max],
  // supply/demand — не меньше 0, NaN не сохраняется.
  void set_price(std::size_t good, float value) noexcept;
  void set_supply(std::size_t good, float value) noexcept;
  void set_demand(std::size_t good, float value) noexcept;
  void set_regional(std::size_t good, float multiplier) noexcept;
  void set_regional_all(float multiplier) noexcept;
  void set_elasticity(std::size_t good, float value) noexcept;
  void set_smoothing(std::size_t good, float value) noexcept;

  void set_price(GoodCategory good, float value) noexcept {
    set_price(index(good), value);
  }
  void set_supply(GoodCategory good, float value) noexcept {
    set_supply(index(good), value);
  }
  void set_demand(GoodCategory good, float value) noexcept {
    set_demand(index(good), value);
  }
  void set_regional(GoodCategory good, float multiplier) noexcept {
    set_regional(index(good), multiplier);
  }
  void set_elasticity(GoodCategory good, float value) noexcept {
    set_elasticity(index(good), value);
  }
  void set_smoothing(GoodCategory good, float value) noexcept {
    set_smoothing(index(good), value);
  }

  // Внешние модификаторы всего рынка. war/deficit зажимаются в [0, 1].
  void set_war(float war) noexcept;
  void set_deficit(float deficit) noexcept;
  void set_season(Season season) noexcept;
  float war() const noexcept {
    return war_;
  }
  float deficit() const noexcept {
    return deficit_;
  }
  Season season() const noexcept {
    return season_;
  }

  // --- Детерминированное дневное обновление -------------------------------
  // seed и day входят только в джиттер (daily_noise > 0): одинаковые seed,
  // day и число вызовов update_daily дают одинаковые цены.
  std::uint64_t seed() const noexcept {
    return seed_;
  }
  void set_seed(std::uint64_t seed) noexcept {
    seed_ = seed;
  }
  std::uint32_t day() const noexcept {
    return day_;
  }
  void set_day(std::uint32_t day) noexcept {
    day_ = day;
  }
  float daily_noise() const noexcept {
    return daily_noise_;
  }
  void set_daily_noise(float amplitude) noexcept;

  // Ежедневное обновление: цена -> цель (с джиттером при daily_noise > 0),
  // затем релаксация supply/demand. В кольцевую историю каждого товара
  // записывается ровно одна точка (цена закрытия дня). day() растёт на 1.
  void update_daily() noexcept;

  // --- История цен и объёмов (M30-MARKET-02) ------------------------------
  // Пишет до min(capacity, kHistoryDays) последних цен товара, свежие первыми,
  // и возвращает число записанных элементов. Нет товара, out == nullptr или
  // capacity == 0 — 0.
  std::size_t history(std::size_t good, float* out, std::size_t capacity) const noexcept;
  // trend = (свежая цена - самая старая цена окна days) / самая старая цена.
  // Окно = min(days, записанных точек). 0 при <2 точках в окне и при
  // oldest <= 0. Положительный — рост, отрицательный — падение.
  float trend(std::size_t good, std::size_t days) const noexcept;
  // Суммарный объём сделок (фактические units buy + sell) с последнего
  // reset_history()/reset_defaults().
  double volume(std::size_t good) const noexcept;
  // Очищает кольца и объёмы (тесты, загрузка сейва). Память не перевыделяет:
  // окно создано в конструкторе и переиспользуется.
  void reset_history() noexcept;

  // --- Аналитика цен (M46-ECON-01) ----------------------------------------
  // Среднее арифметическое до `days` свежих цен закрытия. Окно =
  // min(days, записанных точек). 0 при пустой истории, days == 0 или
  // несуществующем товаре.
  float moving_average(std::size_t good, std::size_t days) const noexcept;
  // Коэффициент вариации цен окна: stddev / mean, зажатый в [0, kMaxVolatility].
  // 0 при < 2 точках, days < 2, mean <= 0 или несуществующем товаре.
  float volatility(std::size_t good, std::size_t days) const noexcept;

  std::size_t history(GoodCategory good, float* out, std::size_t capacity) const noexcept {
    return history(index(good), out, capacity);
  }
  float trend(GoodCategory good, std::size_t days) const noexcept {
    return trend(index(good), days);
  }
  double volume(GoodCategory good) const noexcept {
    return volume(index(good));
  }
  float moving_average(GoodCategory good, std::size_t days) const noexcept {
    return moving_average(index(good), days);
  }
  float volatility(GoodCategory good, std::size_t days) const noexcept {
    return volatility(index(good), days);
  }

  // --- Торговля -----------------------------------------------------------
  // ask — цена, по которой игрок покупает у рынка; bid — по которой продаёт.
  // reputation [-1, 1]: положительная выгодна игроку (ask ниже, bid выше).
  float ask(std::size_t good, float reputation = 0.0f) const noexcept;
  float bid(std::size_t good, float reputation = 0.0f) const noexcept;
  float ask(GoodCategory good, float reputation = 0.0f) const noexcept {
    return ask(index(good), reputation);
  }
  float bid(GoodCategory good, float reputation = 0.0f) const noexcept {
    return bid(index(good), reputation);
  }

  // Покупка/продажа `units` единиц. Покупка не больше доступного supply.
  TradeResult buy(std::size_t good, float units, float reputation = 0.0f) noexcept;
  TradeResult sell(std::size_t good, float units, float reputation = 0.0f) noexcept;
  TradeResult buy(GoodCategory good, float units, float reputation = 0.0f) noexcept {
    return buy(index(good), units, reputation);
  }
  TradeResult sell(GoodCategory good, float units, float reputation = 0.0f) noexcept {
    return sell(index(good), units, reputation);
  }

  // --- Совместимость с контрактным Market ---------------------------------
  // Первые min(good_count, kGoodCount) товаров пишутся/читаются в массивы
  // контракта; остальные слоты обнуляются. Market::update_daily (модуль
  // economy) не вызывается — свой цикл живёт здесь. read_market санирует
  // значения: цена зажимается в границы товара, supply/demand — не меньше 0.
  void write_market(Market& out) const noexcept;
  void read_market(const Market& in) noexcept;

private:
  // Кольцевая история товара: фиксированное окно, предвыделено вместе с
  // goods_. head — позиция следующей записи, count — заполнено (<= окна).
  // Свежая точка — ring_slot(*this, 0).
  struct DayHistory {
    std::array<float, kHistoryDays> prices{};
    double volume = 0.0;    // накопленные единицы сделок (buy + sell)
    std::uint32_t head = 0; // позиция следующей записи
    std::uint32_t count = 0;
  };

  struct Good {
    float price = 0.0f;
    float supply = 0.0f;
    float demand = 0.0f;
    float base_price = 1.0f;
    float base_supply = 0.0f;
    float base_demand = 0.0f;
    float regional = 1.0f;
    float war_bias = 0.0f;
    float season_bias = 0.0f;
    float elasticity = kElasticity;
    float smoothing = kPriceAdaptation;
    float min_price = 0.0f;
    float max_price = 0.0f;
    float unit_scale = 1.0f; // кэш base*regional*season*war*deficit
    DayHistory day_history;
  };

  // Слот кольца, отстоящий от свежей точки на `back` дней (0 — свежая).
  static std::size_t ring_slot(const DayHistory& history, std::size_t back) noexcept;

  const Good* at(std::size_t good) const noexcept;
  Good* at(std::size_t good) noexcept;

  // Внутренняя запись цены закрытия дня в кольцо товара. Вызывается из
  // update_daily ровно один раз на товар; не аллоцирует.
  void record_day(std::size_t good) noexcept;

  // Полуспред товара с поправкой на волатильность: kHalfSpread *
  // min(1 + gain * volatility(kVolatilityDays), kMaxSpreadFactor). При пустой
  // истории возвращает базовый kHalfSpread, то есть прежнее поведение.
  float half_spread(std::size_t good) const noexcept;

  // Пересчитывает кэш unit_scale товара из текущих глобальных модификаторов.
  void recompute_scale(Good& good) noexcept;
  void recompute_scales() noexcept;

  std::uint16_t region_ = 0;
  Season season_ = Season::Spring;
  float war_ = 0.0f;
  float deficit_ = 0.0f;
  std::uint64_t seed_ = kDefaultSeed;
  std::uint32_t day_ = 0;
  float daily_noise_ = 0.0f;
  std::vector<Good> goods_;
};

} // namespace market
} // namespace nd
