#pragma once

// ---------------------------------------------------------------------------
// src/economy/market/market.hpp — рынок, цены и supply/demand (M8-MARKET-01).
//
// Зона: src/economy/market/** (AGENTS.md §2). Контракт: contracts/economy.hpp.
//
// Модель (docs/SPEC.md §14):
//   * 49 товарных категорий (GoodCategory); контрактный Market — 64 слота
//     kGoodCount, первые kCategoryCount занимают категории;
//   * у каждого товара своё состояние: текущая цена, supply, demand, базовая
//     цена/объём, региональный модификатор, чувствительность к войне и сезону;
//   * ежедневное обновление (update_daily): цена тянется к цели
//     base * (demand/supply)^elasticity * регион * сезон * война * дефицит;
//     supply/demand релаксируют к своим естественным уровням;
//   * bid < ask (спред), репутация [-1, 1] двигает обе цены в пользу игрока:
//     ask падает, bid растёт, но ask >= bid всегда (арбитража нет);
//   * покупка снимает supply, продажа добавляет; цена пересчитывается на
//     ближайшем update_daily (контракт: «ежедневное обновление»).
//
// Без глобального состояния: всё состояние рынка принадлежит экземпляру
// MarketSystem. Таблица профилей товаров — compile-time константа
// (immutable), а не изменяемое глобальное состояние. Цикл обновления не
// выделяет память: goods_ растёт только в конструкторе.
// ---------------------------------------------------------------------------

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

// Базовый профиль товара. Immutable: задаёт равновесные значения, от которых
// считаются текущие цена/supply/demand.
struct GoodProfile {
  float base_price;  // равновесная цена за единицу
  float base_supply; // естественный объём предложения
  float base_demand; // естественный объём спроса
  float war_bias;    // 0..1: насколько война поднимает цену
  float season_bias; // -1..1: >0 дороже зимой, <0 дороже летом
};

// Профиль по категории. Для GoodCategory::Count и дальше — нейтральный
// fallback. Возвращает ссылку на compile-time константу.
const GoodProfile& good_profile(GoodCategory category) noexcept;

// Коэффициенты модели (единый источник истины, используются в реализации).
inline constexpr float kPriceAdaptation = 0.2f;   // доля движения к цели за день
inline constexpr float kSupplyRelax = 0.05f;      // релаксация supply к базе
inline constexpr float kDemandRelax = 0.05f;      // релаксация demand к базе
inline constexpr float kElasticity = 0.5f;        // показатель demand/supply
inline constexpr float kHalfSpread = 0.06f;       // полуспред bid/ask
inline constexpr float kReputationImpact = 0.05f; // сдвиг цены на единицу реп.
inline constexpr float kMinPriceFactor = 0.05f;   // нижняя граница к base_price
inline constexpr float kMaxPriceFactor = 20.0f;   // верхняя граница к base_price
inline constexpr float kWarPriceScale = 0.6f;     // вклад войны в цену
inline constexpr float kDeficitPriceScale = 0.5f; // вклад внешнего дефицита
inline constexpr float kSupplyEpsilon = 1e-3f;    // защита от деления на 0
inline constexpr float kMaxSupply = 1e9f;         // потолок накопленного supply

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

  // Сброс всех товаров к профилям и региональному множителю 1.0.
  void reset_defaults();

  // --- Доступ к состоянию (по индексу товара) -----------------------------
  float price(std::size_t good) const noexcept;
  float supply(std::size_t good) const noexcept;
  float demand(std::size_t good) const noexcept;
  float base_price(std::size_t good) const noexcept;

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

  // --- Правки состояния (для сценариев, сейва и тестов) -------------------
  void set_price(std::size_t good, float value) noexcept;
  void set_supply(std::size_t good, float value) noexcept;
  void set_demand(std::size_t good, float value) noexcept;
  void set_regional(std::size_t good, float multiplier) noexcept;
  void set_regional_all(float multiplier) noexcept;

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

  // Ежедневное обновление: цена -> цель, затем релаксация supply/demand.
  void update_daily() noexcept;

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
  // economy) не вызывается — свой цикл живёт здесь.
  void write_market(Market& out) const noexcept;
  void read_market(const Market& in) noexcept;

private:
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
  };

  const Good* at(std::size_t good) const noexcept;
  Good* at(std::size_t good) noexcept;

  std::uint16_t region_ = 0;
  Season season_ = Season::Spring;
  float war_ = 0.0f;
  float deficit_ = 0.0f;
  std::vector<Good> goods_;
};

} // namespace market
} // namespace nd
