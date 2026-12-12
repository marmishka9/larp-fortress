// src/economy/market/market.cpp — рынок, цены и supply/demand (M8-MARKET-01).
//
// Зона: src/economy/market/** (AGENTS.md §2). Контракт: contracts/economy.hpp.
//
// Устройство:
//   * goods_ — плоский вектор состояний; индекс = номер товара. Конструктор
//     задаёт размер один раз, update_daily и торговля память не выделяют;
//   * цель цены: base * (demand/supply)^elasticity * regional * season * war *
//     deficit. Цена движется к цели на kPriceAdaptation за день — поэтому
//     дефицит поднимает цену, избыток опускает, а шок не «перескакивает»
//     равновесие за один тик;
//   * supply/demand после цены релаксируют к базовым уровням (добыча/потребле-
//     ние за день). Явно выставленные значения успевают повлиять на цену;
//   * bid/ask = price * (1 -/+ halfSpread) * (1 +/- reputation*impact).
//     Положительная репутация снижает ask и повышает bid, но ask >= bid при
//     любом reputation в [-1, 1] (проверено тестом: арбитража нет);
//   * покупка снимает supply, продажа добавляет. Цена меняется на ближайшем
//     update_daily — так контракт «ежедневное обновление» остаётся главным.
//
// Глобального изменяемого состояния нет: таблица профилей — compile-time
// константа, остальное живёт в экземпляре MarketSystem.

#include "market.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace nd {
namespace market {
namespace {

float clampf(float value, float lo, float hi) noexcept {
  if (value < lo) {
    return lo;
  }
  if (value > hi) {
    return hi;
  }
  return value;
}

// Сезонный множитель. bias > 0 — товар дороже зимой, bias < 0 — дороже летом.
float season_multiplier(Season season, float bias) noexcept {
  float factor = 1.0f;
  switch (season) {
  case Season::Spring:
    factor = 1.0f + bias * 0.05f;
    break;
  case Season::Summer:
    factor = 1.0f - bias * 0.10f;
    break;
  case Season::Autumn:
    factor = 1.0f + bias * 0.02f;
    break;
  case Season::Winter:
    factor = 1.0f + bias * 0.25f;
    break;
  }
  return factor < 0.5f ? 0.5f : factor;
}

GoodProfile generic_profile() noexcept {
  return GoodProfile{10.0f, 100.0f, 100.0f, 0.3f, 0.0f};
}

GoodProfile profile_for_index(std::size_t index) noexcept {
  if (index < kCategoryCount) {
    return good_profile(static_cast<GoodCategory>(index));
  }
  return generic_profile();
}

} // namespace

const GoodProfile& good_profile(GoodCategory category) noexcept {
  // Immutable compile-time table: не изменяемое глобальное состояние.
  static constexpr std::array<GoodProfile, kCategoryCount> kProfiles = {{
      //  price  supply  demand  war   season
      {2.0f, 500.0f, 450.0f, 0.5f, 0.6f},  // Grain
      {4.0f, 200.0f, 220.0f, 0.4f, 0.3f},  // Meat
      {3.0f, 200.0f, 180.0f, 0.3f, 0.2f},  // Fish
      {3.0f, 150.0f, 160.0f, 0.2f, -0.6f}, // Fruit
      {2.5f, 200.0f, 200.0f, 0.3f, 0.4f},  // Vegetables
      {6.0f, 120.0f, 140.0f, 0.6f, 0.5f},  // PreservedFood
      {8.0f, 100.0f, 120.0f, 0.7f, 0.4f},  // Rations
      {15.0f, 60.0f, 70.0f, 0.3f, -0.2f},  // Spices
      {1.0f, 800.0f, 700.0f, 0.5f, 0.1f},  // Water
      {7.0f, 100.0f, 110.0f, 0.4f, 0.3f},  // Alcohol
      {9.0f, 60.0f, 70.0f, 0.2f, -0.1f},   // Tea
      {10.0f, 60.0f, 70.0f, 0.2f, -0.1f},  // Coffee
      {25.0f, 40.0f, 60.0f, 1.0f, 0.5f},   // Medicine
      {6.0f, 80.0f, 90.0f, 0.8f, 0.3f},    // Bandages
      {5.0f, 80.0f, 70.0f, 0.5f, 0.2f},    // Herbs
      {1.5f, 600.0f, 500.0f, 0.4f, 0.5f},  // Wood
      {1.0f, 700.0f, 400.0f, 0.2f, 0.0f},  // Stone
      {3.0f, 400.0f, 350.0f, 0.5f, 0.0f},  // Ore
      {6.0f, 300.0f, 280.0f, 0.8f, 0.0f},  // Metal
      {4.0f, 250.0f, 240.0f, 0.5f, 0.2f},  // Cloth
      {5.0f, 180.0f, 170.0f, 0.4f, 0.2f},  // Leather
      {8.0f, 150.0f, 140.0f, 0.7f, 0.0f},  // Chemicals
      {5.0f, 150.0f, 120.0f, 0.3f, 0.0f},  // Glass
      {3.0f, 200.0f, 150.0f, 0.2f, 0.0f},  // Ceramic
      {7.0f, 100.0f, 90.0f, 0.4f, 0.0f},   // Rubber
      {6.0f, 120.0f, 110.0f, 0.3f, 0.0f},  // Plastic
      {9.0f, 200.0f, 260.0f, 1.0f, 0.6f},  // Fuel
      {12.0f, 90.0f, 100.0f, 0.8f, 0.0f},  // MechanicalParts
      {20.0f, 60.0f, 80.0f, 0.7f, 0.0f},   // Electronics
      {14.0f, 80.0f, 90.0f, 0.6f, 0.0f},   // Batteries
      {4.0f, 150.0f, 130.0f, 0.4f, 0.0f},  // Wire
      {16.0f, 60.0f, 70.0f, 1.0f, 0.0f},   // Gunpowder
      {30.0f, 30.0f, 40.0f, 1.0f, 0.0f},   // Explosives
      {18.0f, 50.0f, 60.0f, 0.9f, 0.0f},   // MeleeWeapons
      {35.0f, 35.0f, 50.0f, 1.0f, 0.0f},   // RangedWeapons
      {12.0f, 100.0f, 120.0f, 1.0f, 0.0f}, // Ammunition
      {28.0f, 40.0f, 50.0f, 0.9f, 0.0f},   // Armor
      {10.0f, 80.0f, 90.0f, 0.6f, 0.0f},   // Tools
      {60.0f, 20.0f, 30.0f, 0.3f, -0.1f},  // Jewelry
      {50.0f, 15.0f, 20.0f, 0.2f, -0.1f},  // Art
      {12.0f, 40.0f, 45.0f, 0.2f, 0.0f},   // Books
      {3.0f, 150.0f, 120.0f, 0.2f, 0.0f},  // Paper
      {12.0f, 70.0f, 80.0f, 0.3f, 0.0f},   // Tobacco
      {40.0f, 20.0f, 35.0f, 0.5f, 0.0f},   // Narcotics
      {25.0f, 40.0f, 45.0f, 0.5f, 0.3f},   // Livestock
      {2.0f, 200.0f, 180.0f, 0.3f, 0.7f},  // Seeds
      {45.0f, 20.0f, 25.0f, 0.2f, -0.1f},  // LuxuryGoods
      {1.0f, 400.0f, 300.0f, 0.3f, 0.0f},  // Scrap
      {55.0f, 15.0f, 30.0f, 0.6f, 0.0f},   // Contraband
  }};
  static_assert(kProfiles.size() == kCategoryCount, "profile table must cover every category");

  static constexpr GoodProfile kFallback{10.0f, 100.0f, 100.0f, 0.3f, 0.0f};
  const std::size_t index = static_cast<std::size_t>(category);
  return index < kProfiles.size() ? kProfiles[index] : kFallback;
}

MarketSystem::MarketSystem(std::uint16_t region, std::size_t good_count)
    : region_(region), goods_(good_count == 0 ? kCategoryCount : good_count) {
  reset_defaults();
}

void MarketSystem::reset_defaults() {
  for (std::size_t i = 0; i < goods_.size(); ++i) {
    const GoodProfile profile = profile_for_index(i);
    Good& good = goods_[i];
    good.base_price = profile.base_price;
    good.base_supply = profile.base_supply;
    good.base_demand = profile.base_demand;
    good.war_bias = profile.war_bias;
    good.season_bias = profile.season_bias;
    good.price = profile.base_price;
    good.supply = profile.base_supply;
    good.demand = profile.base_demand;
    good.regional = 1.0f;
  }
  season_ = Season::Spring;
  war_ = 0.0f;
  deficit_ = 0.0f;
}

const MarketSystem::Good* MarketSystem::at(std::size_t good) const noexcept {
  return good < goods_.size() ? &goods_[good] : nullptr;
}

MarketSystem::Good* MarketSystem::at(std::size_t good) noexcept {
  return good < goods_.size() ? &goods_[good] : nullptr;
}

float MarketSystem::price(std::size_t good) const noexcept {
  const Good* state = at(good);
  return state != nullptr ? state->price : 0.0f;
}

float MarketSystem::supply(std::size_t good) const noexcept {
  const Good* state = at(good);
  return state != nullptr ? state->supply : 0.0f;
}

float MarketSystem::demand(std::size_t good) const noexcept {
  const Good* state = at(good);
  return state != nullptr ? state->demand : 0.0f;
}

float MarketSystem::base_price(std::size_t good) const noexcept {
  const Good* state = at(good);
  return state != nullptr ? state->base_price : 0.0f;
}

void MarketSystem::set_price(std::size_t good, float value) noexcept {
  if (Good* state = at(good); state != nullptr) {
    state->price = value > 0.0f ? value : 0.0f;
  }
}

void MarketSystem::set_supply(std::size_t good, float value) noexcept {
  if (Good* state = at(good); state != nullptr) {
    state->supply = value > 0.0f ? value : 0.0f;
  }
}

void MarketSystem::set_demand(std::size_t good, float value) noexcept {
  if (Good* state = at(good); state != nullptr) {
    state->demand = value > 0.0f ? value : 0.0f;
  }
}

void MarketSystem::set_regional(std::size_t good, float multiplier) noexcept {
  if (Good* state = at(good); state != nullptr) {
    state->regional = multiplier > 0.0f ? multiplier : 0.0f;
  }
}

void MarketSystem::set_regional_all(float multiplier) noexcept {
  const float value = multiplier > 0.0f ? multiplier : 0.0f;
  for (Good& good : goods_) {
    good.regional = value;
  }
}

void MarketSystem::set_war(float war) noexcept {
  war_ = clampf(war, 0.0f, 1.0f);
}

void MarketSystem::set_deficit(float deficit) noexcept {
  deficit_ = clampf(deficit, 0.0f, 1.0f);
}

void MarketSystem::set_season(Season season) noexcept {
  season_ = season;
}

void MarketSystem::update_daily() noexcept {
  for (Good& good : goods_) {
    const float supply_units = good.supply > kSupplyEpsilon ? good.supply : kSupplyEpsilon;
    const float ratio = good.demand > 0.0f ? good.demand / supply_units : 0.0f;
    const float pressure =
        static_cast<float>(std::pow(static_cast<double>(ratio), static_cast<double>(kElasticity)));

    const float seasonal = season_multiplier(season_, good.season_bias);
    const float war_factor = 1.0f + war_ * good.war_bias * kWarPriceScale;
    const float deficit_factor = 1.0f + deficit_ * kDeficitPriceScale;

    float target =
        good.base_price * pressure * good.regional * seasonal * war_factor * deficit_factor;
    target = clampf(target, good.base_price * kMinPriceFactor, good.base_price * kMaxPriceFactor);

    good.price += (target - good.price) * kPriceAdaptation;
    good.price =
        clampf(good.price, good.base_price * kMinPriceFactor, good.base_price * kMaxPriceFactor);

    good.supply += (good.base_supply - good.supply) * kSupplyRelax;
    if (good.supply < 0.0f) {
      good.supply = 0.0f;
    }
    good.demand += (good.base_demand - good.demand) * kDemandRelax;
    if (good.demand < 0.0f) {
      good.demand = 0.0f;
    }
  }
}

float MarketSystem::ask(std::size_t good, float reputation) const noexcept {
  const Good* state = at(good);
  if (state == nullptr) {
    return 0.0f;
  }
  const float rep = clampf(reputation, -1.0f, 1.0f);
  const float value = state->price * (1.0f + kHalfSpread) * (1.0f - rep * kReputationImpact);
  return value > 0.0f ? value : 0.0f;
}

float MarketSystem::bid(std::size_t good, float reputation) const noexcept {
  const Good* state = at(good);
  if (state == nullptr) {
    return 0.0f;
  }
  const float rep = clampf(reputation, -1.0f, 1.0f);
  const float value = state->price * (1.0f - kHalfSpread) * (1.0f + rep * kReputationImpact);
  return value > 0.0f ? value : 0.0f;
}

MarketSystem::TradeResult MarketSystem::buy(std::size_t good, float units,
                                            float reputation) noexcept {
  Good* state = at(good);
  if (state == nullptr || !(units > 0.0f)) {
    return TradeResult{};
  }
  const float available = state->supply > 0.0f ? state->supply : 0.0f;
  const float traded = units < available ? units : available;
  if (!(traded > 0.0f)) {
    return TradeResult{};
  }
  const float unit_price = ask(good, reputation);
  state->supply = available - traded;

  TradeResult result;
  result.units = traded;
  result.value = traded * unit_price;
  result.ok = true;
  return result;
}

MarketSystem::TradeResult MarketSystem::sell(std::size_t good, float units,
                                             float reputation) noexcept {
  Good* state = at(good);
  if (state == nullptr || !(units > 0.0f)) {
    return TradeResult{};
  }
  const float unit_price = bid(good, reputation);
  const float new_supply = state->supply + units;
  state->supply = new_supply < kMaxSupply ? new_supply : kMaxSupply;

  TradeResult result;
  result.units = units;
  result.value = units * unit_price;
  result.ok = true;
  return result;
}

void MarketSystem::write_market(Market& out) const noexcept {
  out.price.fill(0.0f);
  out.supply.fill(0.0f);
  out.demand.fill(0.0f);
  const std::size_t count = std::min(goods_.size(), kGoodCount);
  for (std::size_t i = 0; i < count; ++i) {
    out.price[i] = goods_[i].price;
    out.supply[i] = goods_[i].supply;
    out.demand[i] = goods_[i].demand;
  }
}

void MarketSystem::read_market(const Market& in) noexcept {
  const std::size_t count = std::min(goods_.size(), kGoodCount);
  for (std::size_t i = 0; i < count; ++i) {
    goods_[i].price = in.price[i];
    goods_[i].supply = in.supply[i];
    goods_[i].demand = in.demand[i];
  }
}

} // namespace market
} // namespace nd
