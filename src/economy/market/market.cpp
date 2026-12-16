// src/economy/market/market.cpp — рынок, цены и supply/demand (M8-MARKET-02).
//
// Зона: src/economy/market/** (AGENTS.md §2). Контракт: contracts/economy.hpp.
//
// Устройство:
//   * goods_ — плоский вектор состояний; индекс = номер товара. Конструктор
//     задаёт размер один раз, update_daily и торговля память не выделяют;
//   * у товара кэшируется unit_scale = base * regional * season * war *
//     deficit. Кэш пересчитывается только в сеттерах модификаторов, поэтому
//     дневной цикл — это ratio, pressure, target, сглаживание и релаксация;
//   * pressure = 1 + elasticity * (demand/supply - 1), зажата в
//     [kPressureMin, kPressureMax]: спрос поднимает цену, предложение
//     опускает, эластичность задаёт масштаб, зажим не даёт 0/бесконечности;
//   * цена тянется к target на smoothing за день (дневное сглаживание),
//     поэтому шок не перескакивает равновесие за один тик;
//   * supply/demand после цены релаксируют к базовым уровням (добыча/потребле-
//     ние за день) выпуклой комбинацией с базой, поэтому остаются >= 0;
//   * опциональный джиттер: mix64(seed, day, good) -> [-0.5, 0.5], умножается
//     на амплитуду. При daily_noise == 0 (по умолчанию) ветка не выполняется;
//   * bid/ask = price * (1 -/+ halfSpread) * (1 +/- reputation*impact).
//     Положительная репутация снижает ask и повышает bid, но ask >= bid при
//     любом reputation в [-1, 1] (проверено тестом: арбитража нет);
//   * M46-ECON-01: halfSpread растёт с волатильностью истории
//     (kVolatilityDays, коэффициент вариации): шоки прошлых дней делают рынок
//     менее ликвидным. Множитель ограничен kMaxSpreadFactor, поэтому
//     halfSpread < 1 и bid остаётся положительным; рынок без истории получает
//     базовый kHalfSpread; moving_average/volatility — чистые функции кольца;
//   * покупка снимает supply, продажа добавляет. Цена меняется на ближайшем
//     update_daily — так контракт «ежедневное обновление» остаётся главным;
//   * кольцевая история (M30-MARKET-02): у товара фиксированное окно
//     kHistoryDays цен; update_daily пишет туда одну точку (цена закрытия
//     дня), buy/sell копят фактические units в volume. Кольцо предвыделено
//     вместе с goods_, поэтому дневной цикл память не выделяет.
//
// Глобального изменяемого состояния нет: таблица профилей — compile-time
// константа, остальное живёт в экземпляре MarketSystem.

#include "market.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace nd {
namespace market {
namespace {

// NaN-safe зажим: NaN и всё, что ниже lo, превращается в lo.
float clampf(float value, float lo, float hi) noexcept {
  if (!(value >= lo)) {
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
  return GoodProfile{10.0f, 100.0f, 100.0f, 0.3f, 0.0f, kElasticity, kPriceAdaptation};
}

GoodProfile profile_for_index(std::size_t index) noexcept {
  if (index < kCategoryCount) {
    return good_profile(static_cast<GoodCategory>(index));
  }
  return generic_profile();
}

// Финализатор splitmix64: быстрый и платформенно-независимый.
std::uint64_t mix64(std::uint64_t value) noexcept {
  value += 0x9E3779B97F4A7C15ull;
  value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ull;
  value = (value ^ (value >> 27)) * 0x94D049BB133111EBull;
  return value ^ (value >> 31);
}

// Детерминированный джиттер дня: [-0.5, 0.5] от seed, day и индекса товара.
float daily_noise_unit(std::uint64_t seed, std::uint32_t day, std::size_t good) noexcept {
  std::uint64_t hash = seed ^ ((static_cast<std::uint64_t>(day) + 1ull) * 0x9E3779B97F4A7C15ull) ^
                       ((static_cast<std::uint64_t>(good) + 1ull) * 0xD1B54A32D192ED03ull);
  hash = mix64(hash);
  return static_cast<float>(hash >> 40) * (1.0f / 16777215.0f) - 0.5f;
}

} // namespace

const GoodProfile& good_profile(GoodCategory category) noexcept {
  // Immutable compile-time table: не изменяемое глобальное состояние.
  static constexpr std::array<GoodProfile, kCategoryCount> kProfiles = {{
      //  price  supply  demand  war   season  elastic  smooth
      {2.0f, 500.0f, 450.0f, 0.5f, 0.6f, 0.55f, 0.18f},  // Grain
      {4.0f, 200.0f, 220.0f, 0.4f, 0.3f, 0.60f, 0.20f},  // Meat
      {3.0f, 200.0f, 180.0f, 0.3f, 0.2f, 0.50f, 0.20f},  // Fish
      {3.0f, 150.0f, 160.0f, 0.2f, -0.6f, 0.55f, 0.22f}, // Fruit
      {2.5f, 200.0f, 200.0f, 0.3f, 0.4f, 0.55f, 0.20f},  // Vegetables
      {6.0f, 120.0f, 140.0f, 0.6f, 0.5f, 0.50f, 0.18f},  // PreservedFood
      {8.0f, 100.0f, 120.0f, 0.7f, 0.4f, 0.45f, 0.16f},  // Rations
      {15.0f, 60.0f, 70.0f, 0.3f, -0.2f, 0.40f, 0.22f},  // Spices
      {1.0f, 800.0f, 700.0f, 0.5f, 0.1f, 0.65f, 0.20f},  // Water
      {7.0f, 100.0f, 110.0f, 0.4f, 0.3f, 0.50f, 0.22f},  // Alcohol
      {9.0f, 60.0f, 70.0f, 0.2f, -0.1f, 0.40f, 0.20f},   // Tea
      {10.0f, 60.0f, 70.0f, 0.2f, -0.1f, 0.40f, 0.20f},  // Coffee
      {25.0f, 40.0f, 60.0f, 1.0f, 0.5f, 0.70f, 0.15f},   // Medicine
      {6.0f, 80.0f, 90.0f, 0.8f, 0.3f, 0.60f, 0.18f},    // Bandages
      {5.0f, 80.0f, 70.0f, 0.5f, 0.2f, 0.50f, 0.20f},    // Herbs
      {1.5f, 600.0f, 500.0f, 0.4f, 0.5f, 0.45f, 0.18f},  // Wood
      {1.0f, 700.0f, 400.0f, 0.2f, 0.0f, 0.40f, 0.20f},  // Stone
      {3.0f, 400.0f, 350.0f, 0.5f, 0.0f, 0.50f, 0.20f},  // Ore
      {6.0f, 300.0f, 280.0f, 0.8f, 0.0f, 0.55f, 0.20f},  // Metal
      {4.0f, 250.0f, 240.0f, 0.5f, 0.2f, 0.50f, 0.20f},  // Cloth
      {5.0f, 180.0f, 170.0f, 0.4f, 0.2f, 0.50f, 0.20f},  // Leather
      {8.0f, 150.0f, 140.0f, 0.7f, 0.0f, 0.45f, 0.22f},  // Chemicals
      {5.0f, 150.0f, 120.0f, 0.3f, 0.0f, 0.45f, 0.22f},  // Glass
      {3.0f, 200.0f, 150.0f, 0.2f, 0.0f, 0.40f, 0.22f},  // Ceramic
      {7.0f, 100.0f, 90.0f, 0.4f, 0.0f, 0.45f, 0.22f},   // Rubber
      {6.0f, 120.0f, 110.0f, 0.3f, 0.0f, 0.45f, 0.22f},  // Plastic
      {9.0f, 200.0f, 260.0f, 1.0f, 0.6f, 0.60f, 0.20f},  // Fuel
      {12.0f, 90.0f, 100.0f, 0.8f, 0.0f, 0.50f, 0.20f},  // MechanicalParts
      {20.0f, 60.0f, 80.0f, 0.7f, 0.0f, 0.55f, 0.22f},   // Electronics
      {14.0f, 80.0f, 90.0f, 0.6f, 0.0f, 0.50f, 0.22f},   // Batteries
      {4.0f, 150.0f, 130.0f, 0.4f, 0.0f, 0.45f, 0.22f},  // Wire
      {16.0f, 60.0f, 70.0f, 1.0f, 0.0f, 0.50f, 0.25f},   // Gunpowder
      {30.0f, 30.0f, 40.0f, 1.0f, 0.0f, 0.55f, 0.25f},   // Explosives
      {18.0f, 50.0f, 60.0f, 0.9f, 0.0f, 0.50f, 0.22f},   // MeleeWeapons
      {35.0f, 35.0f, 50.0f, 1.0f, 0.0f, 0.60f, 0.25f},   // RangedWeapons
      {12.0f, 100.0f, 120.0f, 1.0f, 0.0f, 0.55f, 0.22f}, // Ammunition
      {28.0f, 40.0f, 50.0f, 0.9f, 0.0f, 0.50f, 0.22f},   // Armor
      {10.0f, 80.0f, 90.0f, 0.6f, 0.0f, 0.45f, 0.20f},   // Tools
      {60.0f, 20.0f, 30.0f, 0.3f, -0.1f, 0.30f, 0.15f},  // Jewelry
      {50.0f, 15.0f, 20.0f, 0.2f, -0.1f, 0.25f, 0.12f},  // Art
      {12.0f, 40.0f, 45.0f, 0.2f, 0.0f, 0.35f, 0.18f},   // Books
      {3.0f, 150.0f, 120.0f, 0.2f, 0.0f, 0.40f, 0.20f},  // Paper
      {12.0f, 70.0f, 80.0f, 0.3f, 0.0f, 0.40f, 0.20f},   // Tobacco
      {40.0f, 20.0f, 35.0f, 0.5f, 0.0f, 0.60f, 0.25f},   // Narcotics
      {25.0f, 40.0f, 45.0f, 0.5f, 0.3f, 0.50f, 0.20f},   // Livestock
      {2.0f, 200.0f, 180.0f, 0.3f, 0.7f, 0.55f, 0.18f},  // Seeds
      {45.0f, 20.0f, 25.0f, 0.2f, -0.1f, 0.30f, 0.15f},  // LuxuryGoods
      {1.0f, 400.0f, 300.0f, 0.3f, 0.0f, 0.40f, 0.20f},  // Scrap
      {55.0f, 15.0f, 30.0f, 0.6f, 0.0f, 0.70f, 0.25f},   // Contraband
  }};
  static_assert(kProfiles.size() == kCategoryCount, "profile table must cover every category");

  static constexpr GoodProfile kFallback{10.0f, 100.0f,      100.0f,          0.3f,
                                         0.0f,  kElasticity, kPriceAdaptation};
  const std::size_t index = static_cast<std::size_t>(category);
  return index < kProfiles.size() ? kProfiles[index] : kFallback;
}

MarketSystem::MarketSystem(std::uint16_t region, std::size_t good_count)
    : region_(region), goods_(good_count == 0 ? kCategoryCount : good_count) {
  reset_defaults();
}

void MarketSystem::reset_defaults() {
  season_ = Season::Spring;
  war_ = 0.0f;
  deficit_ = 0.0f;
  seed_ = kDefaultSeed;
  day_ = 0;
  daily_noise_ = 0.0f;

  for (std::size_t i = 0; i < goods_.size(); ++i) {
    const GoodProfile profile = profile_for_index(i);
    Good& good = goods_[i];

    good.base_price = profile.base_price > 0.0f ? profile.base_price : 1.0f;
    good.base_supply = clampf(profile.base_supply, 0.0f, kMaxSupply);
    good.base_demand = clampf(profile.base_demand, 0.0f, kMaxSupply);
    good.war_bias = clampf(profile.war_bias, 0.0f, 1.0f);
    good.season_bias = clampf(profile.season_bias, -1.0f, 1.0f);
    good.elasticity = clampf(profile.elasticity, kMinElasticity, kMaxElasticity);
    good.smoothing = clampf(profile.smoothing, kMinSmoothing, kMaxSmoothing);
    good.regional = 1.0f;
    good.min_price = good.base_price * kMinPriceFactor;
    good.max_price = good.base_price * kMaxPriceFactor;
    good.price = good.base_price;
    good.supply = good.base_supply;
    good.demand = good.base_demand;
    recompute_scale(good);
  }

  reset_history();
}

const MarketSystem::Good* MarketSystem::at(std::size_t good) const noexcept {
  return good < goods_.size() ? &goods_[good] : nullptr;
}

MarketSystem::Good* MarketSystem::at(std::size_t good) noexcept {
  return good < goods_.size() ? &goods_[good] : nullptr;
}

void MarketSystem::recompute_scale(Good& good) noexcept {
  const float seasonal = season_multiplier(season_, good.season_bias);
  const float war_factor = 1.0f + war_ * good.war_bias * kWarPriceScale;
  const float deficit_factor = 1.0f + deficit_ * kDeficitPriceScale;
  const float regional = good.regional > 0.0f ? good.regional : 0.0f;
  good.unit_scale = good.base_price * regional * seasonal * war_factor * deficit_factor;
}

void MarketSystem::recompute_scales() noexcept {
  for (Good& good : goods_) {
    recompute_scale(good);
  }
}

std::size_t MarketSystem::ring_slot(const DayHistory& history, std::size_t back) noexcept {
  // head — позиция следующей записи, поэтому свежая точка — head - 1.
  return (static_cast<std::size_t>(history.head) + kHistoryDays - 1 - back) % kHistoryDays;
}

void MarketSystem::record_day(std::size_t good) noexcept {
  Good* state = at(good);
  if (state == nullptr) {
    return;
  }
  DayHistory& ring = state->day_history;
  ring.prices[ring.head] = state->price;
  ++ring.head;
  if (ring.head >= kHistoryDays) {
    ring.head = 0;
  }
  if (ring.count < kHistoryDays) {
    ++ring.count;
  }
}

std::size_t MarketSystem::history(std::size_t good, float* out,
                                  std::size_t capacity) const noexcept {
  const Good* state = at(good);
  if (state == nullptr || out == nullptr || capacity == 0 || state->day_history.count == 0) {
    return 0;
  }
  const DayHistory& ring = state->day_history;
  const std::size_t written = std::min<std::size_t>(ring.count, capacity);
  for (std::size_t i = 0; i < written; ++i) {
    out[i] = ring.prices[ring_slot(ring, i)];
  }
  return written;
}

float MarketSystem::trend(std::size_t good, std::size_t days) const noexcept {
  const Good* state = at(good);
  if (state == nullptr || days < 2) {
    return 0.0f;
  }
  const DayHistory& ring = state->day_history;
  const std::size_t window = std::min<std::size_t>(days, ring.count);
  if (window < 2) {
    return 0.0f;
  }
  const float newest = ring.prices[ring_slot(ring, 0)];
  const float oldest = ring.prices[ring_slot(ring, window - 1)];
  if (!(oldest > 0.0f)) {
    return 0.0f;
  }
  return (newest - oldest) / oldest;
}

float MarketSystem::moving_average(std::size_t good, std::size_t days) const noexcept {
  const Good* state = at(good);
  if (state == nullptr || days == 0) {
    return 0.0f;
  }
  const DayHistory& ring = state->day_history;
  const std::size_t window = std::min<std::size_t>(days, ring.count);
  if (window == 0) {
    return 0.0f;
  }
  double sum = 0.0;
  for (std::size_t i = 0; i < window; ++i) {
    sum += static_cast<double>(ring.prices[ring_slot(ring, i)]);
  }
  return static_cast<float>(sum / static_cast<double>(window));
}

float MarketSystem::volatility(std::size_t good, std::size_t days) const noexcept {
  const Good* state = at(good);
  if (state == nullptr || days < 2) {
    return 0.0f;
  }
  const DayHistory& ring = state->day_history;
  const std::size_t window = std::min<std::size_t>(days, ring.count);
  if (window < 2) {
    return 0.0f;
  }
  // Два прохода: среднее, затем сумма квадратов отклонений. Для постоянного
  // ряда отклонения ровно 0, поэтому волатильность плоского рынка — ровно 0.
  double sum = 0.0;
  for (std::size_t i = 0; i < window; ++i) {
    sum += static_cast<double>(ring.prices[ring_slot(ring, i)]);
  }
  const double mean = sum / static_cast<double>(window);
  if (!(mean > 0.0)) {
    return 0.0f;
  }
  double variance = 0.0;
  for (std::size_t i = 0; i < window; ++i) {
    const double delta = static_cast<double>(ring.prices[ring_slot(ring, i)]) - mean;
    variance += delta * delta;
  }
  variance /= static_cast<double>(window);
  const double coefficient = std::sqrt(variance) / mean;
  if (!(coefficient > 0.0)) {
    return 0.0f;
  }
  return coefficient < static_cast<double>(kMaxVolatility) ? static_cast<float>(coefficient)
                                                           : kMaxVolatility;
}

float MarketSystem::half_spread(std::size_t good) const noexcept {
  // Единственный балансовый предел спреда — kMaxSpreadFactor. При
  // vol >= (kMaxSpreadFactor - 1) / kVolatilitySpreadGain множитель равен
  // ровно kMaxSpreadFactor (сравнение с порогом, а не min(), чтобы не терять
  // точность float на самой границе). kMaxVolatility на спред не влияет: это
  // только clamp возврата volatility().
  const float vol = volatility(good, kVolatilityDays);
  constexpr float kCapVolatility = (kMaxSpreadFactor - 1.0f) / kVolatilitySpreadGain;
  if (vol >= kCapVolatility) {
    return kHalfSpread * kMaxSpreadFactor;
  }
  return kHalfSpread * (1.0f + kVolatilitySpreadGain * vol);
}

double MarketSystem::volume(std::size_t good) const noexcept {
  const Good* state = at(good);
  return state != nullptr ? state->day_history.volume : 0.0;
}

void MarketSystem::reset_history() noexcept {
  for (Good& good : goods_) {
    DayHistory& ring = good.day_history;
    ring.prices.fill(0.0f);
    ring.volume = 0.0;
    ring.head = 0;
    ring.count = 0;
  }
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

float MarketSystem::elasticity(std::size_t good) const noexcept {
  const Good* state = at(good);
  return state != nullptr ? state->elasticity : kElasticity;
}

float MarketSystem::smoothing(std::size_t good) const noexcept {
  const Good* state = at(good);
  return state != nullptr ? state->smoothing : kPriceAdaptation;
}

float MarketSystem::regional(std::size_t good) const noexcept {
  const Good* state = at(good);
  return state != nullptr ? state->regional : 1.0f;
}

float MarketSystem::demand_ratio(std::size_t good) const noexcept {
  const Good* state = at(good);
  if (state == nullptr) {
    return 1.0f;
  }
  return state->demand / (state->supply + kSupplyEpsilon);
}

float MarketSystem::deficit_ratio(std::size_t good) const noexcept {
  const float ratio = demand_ratio(good);
  return ratio > 1.0f ? ratio - 1.0f : 0.0f;
}

float MarketSystem::excess_ratio(std::size_t good) const noexcept {
  const float ratio = demand_ratio(good);
  return ratio < 1.0f ? 1.0f - ratio : 0.0f;
}

Balance MarketSystem::balance(std::size_t good) const noexcept {
  const float ratio = demand_ratio(good);
  if (ratio > 1.0f + kBalanceDeadband) {
    return Balance::Deficit;
  }
  if (ratio < 1.0f - kBalanceDeadband) {
    return Balance::Excess;
  }
  return Balance::Balanced;
}

void MarketSystem::set_price(std::size_t good, float value) noexcept {
  if (Good* state = at(good); state != nullptr) {
    state->price = clampf(value, state->min_price, state->max_price);
  }
}

void MarketSystem::set_supply(std::size_t good, float value) noexcept {
  if (Good* state = at(good); state != nullptr) {
    state->supply = clampf(value, 0.0f, kMaxSupply);
  }
}

void MarketSystem::set_demand(std::size_t good, float value) noexcept {
  if (Good* state = at(good); state != nullptr) {
    state->demand = clampf(value, 0.0f, kMaxSupply);
  }
}

void MarketSystem::set_regional(std::size_t good, float multiplier) noexcept {
  if (Good* state = at(good); state != nullptr) {
    state->regional = clampf(multiplier, 0.0f, kMaxRegional);
    recompute_scale(*state);
  }
}

void MarketSystem::set_regional_all(float multiplier) noexcept {
  const float value = clampf(multiplier, 0.0f, kMaxRegional);
  for (Good& good : goods_) {
    good.regional = value;
    recompute_scale(good);
  }
}

void MarketSystem::set_elasticity(std::size_t good, float value) noexcept {
  if (Good* state = at(good); state != nullptr) {
    state->elasticity = clampf(value, kMinElasticity, kMaxElasticity);
  }
}

void MarketSystem::set_smoothing(std::size_t good, float value) noexcept {
  if (Good* state = at(good); state != nullptr) {
    state->smoothing = clampf(value, kMinSmoothing, kMaxSmoothing);
  }
}

void MarketSystem::set_war(float war) noexcept {
  war_ = clampf(war, 0.0f, 1.0f);
  recompute_scales();
}

void MarketSystem::set_deficit(float deficit) noexcept {
  deficit_ = clampf(deficit, 0.0f, 1.0f);
  recompute_scales();
}

void MarketSystem::set_season(Season season) noexcept {
  season_ = season;
  recompute_scales();
}

void MarketSystem::set_daily_noise(float amplitude) noexcept {
  daily_noise_ = clampf(amplitude, 0.0f, kMaxDailyNoise);
}

void MarketSystem::update_daily() noexcept {
  // Горячий цикл: без вызовов вроде powf; зажимы — обычные сравнения.
  const bool jitter_enabled = daily_noise_ > 0.0f;
  const float noise_amplitude = daily_noise_;
  const std::uint64_t seed = seed_;
  const std::uint32_t day = day_;
  Good* const goods = goods_.data();
  const std::size_t count = goods_.size();

  for (std::size_t i = 0; i < count; ++i) {
    Good& good = goods[i];

    const float ratio = good.demand / (good.supply + kSupplyEpsilon);
    float pressure = 1.0f + good.elasticity * (ratio - 1.0f);
    if (pressure < kPressureMin) {
      pressure = kPressureMin;
    } else if (pressure > kPressureMax) {
      pressure = kPressureMax;
    }

    float target = good.unit_scale * pressure;
    if (jitter_enabled) {
      target *= 1.0f + noise_amplitude * daily_noise_unit(seed, day, i);
    }
    if (target < good.min_price) {
      target = good.min_price;
    } else if (target > good.max_price) {
      target = good.max_price;
    }

    good.price += (target - good.price) * good.smoothing;
    good.supply += (good.base_supply - good.supply) * kSupplyRelax;
    good.demand += (good.base_demand - good.demand) * kDemandRelax;

    // Ровно одна точка истории за день — цена закрытия после сглаживания.
    record_day(i);
  }

  ++day_;
}

float MarketSystem::ask(std::size_t good, float reputation) const noexcept {
  const Good* state = at(good);
  if (state == nullptr) {
    return 0.0f;
  }
  const float rep = clampf(reputation, -1.0f, 1.0f);
  const float value = state->price * (1.0f + half_spread(good)) * (1.0f - rep * kReputationImpact);
  return value > 0.0f ? value : 0.0f;
}

float MarketSystem::bid(std::size_t good, float reputation) const noexcept {
  const Good* state = at(good);
  if (state == nullptr) {
    return 0.0f;
  }
  const float rep = clampf(reputation, -1.0f, 1.0f);
  const float value = state->price * (1.0f - half_spread(good)) * (1.0f + rep * kReputationImpact);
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
  state->day_history.volume += static_cast<double>(traded);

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
  state->day_history.volume += static_cast<double>(units);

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
    Good& good = goods_[i];
    good.price = clampf(in.price[i], good.min_price, good.max_price);
    good.supply = in.supply[i] > 0.0f ? in.supply[i] : 0.0f;
    good.demand = in.demand[i] > 0.0f ? in.demand[i] : 0.0f;
  }
}

} // namespace market
} // namespace nd
