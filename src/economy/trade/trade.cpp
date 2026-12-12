// src/economy/trade/trade.cpp — караваны и контракты (задача M8-TRADE-01).
//
// Зона: src/economy/trade/** (AGENTS.md §2). Контракт: contracts/economy.hpp.
//
// Устройство:
//   * caravans_/contracts_ только растут, id = 1-based индекс, поэтому ссылки
//     стабильны и переживают ежедневные шаги;
//   * advance_day за один проход: прибытия, броски ограбления для тех, кто ещё
//     в пути, затем провалы контрактов по дедлайну. Никаких аллокаций в цикле,
//     если не произошло событие (вектор событий растёт только на событиях);
//   * ограбление: chance = robbery_base * risk_factor * (1 - guard/guard_required),
//     при guard >= guard_required — 0. Ограбление теряет груз и проваливает
//     привязанный контракт доставки;
//   * прибытие оценивает груз через PriceSource (если дан) и продвигает
//     привязанный контракт: доставка — на единицы груза, охрана — на 1;
//   * репутация фракций — [-1, 1]; успех добавляет reward_reputation, провал
//     вычитает penalty_reputation.
//
// Владение: всё состояние в полях TradeSystem; ручного выделения памяти нет.

#include "trade.hpp"

#include <utility>

#include "contracts/core.hpp"

namespace nd {
namespace trade {
namespace {

// Тики пути: distance * travel_factor дней, минимум один день.
std::uint32_t travel_ticks(const TradeRoute& route, CaravanKind kind) noexcept {
  const CaravanProfile profile = caravan_profile(kind);
  const std::uint32_t distance = route.distance == 0 ? 1u : route.distance;
  float days = static_cast<float>(distance) * profile.travel_factor;
  if (days < 1.0f) {
    days = 1.0f;
  }
  const float ticks = days * static_cast<float>(kTradeTicksPerDay);
  constexpr float kMaxU32 = 4294967040.0f; // ниже UINT32_MAX, без переполнения
  if (ticks >= kMaxU32) {
    return 4294967040u;
  }
  return static_cast<std::uint32_t>(ticks);
}

float clamp_reputation(float value) noexcept {
  if (value > 1.0f) {
    return 1.0f;
  }
  if (value < -1.0f) {
    return -1.0f;
  }
  return value;
}

} // namespace

CaravanProfile caravan_profile(CaravanKind kind) noexcept {
  switch (kind) {
  case CaravanKind::Pack:
    return CaravanProfile{40, 0, 2, 1.0f, 1.2f};
  case CaravanKind::Freight:
    return CaravanProfile{200, 1, 3, 2.0f, 1.0f};
  case CaravanKind::Armored:
    return CaravanProfile{80, 3, 3, 1.5f, 0.5f};
  case CaravanKind::Count:
    break;
  }
  return CaravanProfile{40, 0, 2, 1.0f, 1.0f};
}

float PriceSource::value_of(const ItemStack& stack) const noexcept {
  if (unit_value == nullptr) {
    return 0.0f;
  }
  const float unit = unit_value(ctx, stack.def);
  if (!(unit > 0.0f)) {
    return 0.0f;
  }
  return unit * static_cast<float>(stack.count);
}

std::uint32_t TradeCaravan::cargo_units() const noexcept {
  std::uint32_t total = 0;
  for (const ItemStack& stack : cargo) {
    total += stack.count;
  }
  return total;
}

void TradeSystem::set_seed(std::uint64_t seed) noexcept {
  // Рассеиваем 0/соседние сиды, чтобы поток не вырождался.
  rng_.state = seed ^ 0x9E3779B97F4A7C15ull;
}

TradeCaravan* TradeSystem::caravan_mut(std::uint32_t id) noexcept {
  if (id == 0 || static_cast<std::size_t>(id) > caravans_.size()) {
    return nullptr;
  }
  return &caravans_[static_cast<std::size_t>(id - 1)];
}

const TradeCaravan* TradeSystem::caravan(std::uint32_t id) const noexcept {
  if (id == 0 || static_cast<std::size_t>(id) > caravans_.size()) {
    return nullptr;
  }
  return &caravans_[static_cast<std::size_t>(id - 1)];
}

std::uint32_t TradeSystem::spawn_caravan(CaravanKind kind, FactionId faction,
                                         const TradeRoute& route, Tick now) {
  const CaravanProfile profile = caravan_profile(kind);

  TradeCaravan caravan;
  caravan.id = static_cast<std::uint32_t>(caravans_.size()) + 1;
  caravan.faction = faction;
  caravan.kind = kind;
  caravan.route = route;
  caravan.depart_tick = now;
  caravan.eta_tick = now + static_cast<Tick>(travel_ticks(route, kind));
  caravan.guard = profile.base_guard;
  caravans_.push_back(std::move(caravan));

  events_.push_back(TradeEvent{TradeEventKind::Departed, caravans_.back().id, 0, faction, now});
  return caravans_.back().id;
}

bool TradeSystem::add_cargo(std::uint32_t id, const ItemStack& stack) {
  TradeCaravan* caravan = caravan_mut(id);
  if (caravan == nullptr || caravan->status != CaravanStatus::EnRoute || stack.count == 0) {
    return false;
  }
  const CaravanProfile profile = caravan_profile(caravan->kind);
  const std::uint32_t used = caravan->cargo_units();
  const std::uint32_t incoming = stack.count;
  if (used + incoming > profile.capacity) {
    return false;
  }
  caravan->cargo.push_back(stack);
  return true;
}

bool TradeSystem::set_guard(std::uint32_t id, std::uint32_t guard) noexcept {
  TradeCaravan* caravan = caravan_mut(id);
  if (caravan == nullptr || caravan->status != CaravanStatus::EnRoute) {
    return false;
  }
  caravan->guard = guard;
  return true;
}

bool TradeSystem::link_contract(std::uint32_t caravan_id, std::uint32_t contract_id) noexcept {
  TradeCaravan* caravan = caravan_mut(caravan_id);
  TradeContract* contract = contract_mut(contract_id);
  if (caravan == nullptr || contract == nullptr || caravan->status != CaravanStatus::EnRoute) {
    return false;
  }
  caravan->linked_contract = contract_id;
  contract->linked_caravan = caravan_id;
  return true;
}

Tick TradeSystem::eta_ticks_remaining(std::uint32_t id, Tick now) const noexcept {
  const TradeCaravan* caravan = this->caravan(id);
  if (caravan == nullptr || caravan->status != CaravanStatus::EnRoute || caravan->eta_tick <= now) {
    return 0;
  }
  return caravan->eta_tick - now;
}

float TradeSystem::robbery_chance(const TradeCaravan& caravan) const noexcept {
  if (caravan.status != CaravanStatus::EnRoute) {
    return 0.0f;
  }
  const CaravanProfile profile = caravan_profile(caravan.kind);
  if (profile.guard_required == 0 || caravan.guard >= profile.guard_required) {
    return 0.0f;
  }
  const float openness = 1.0f - static_cast<float>(caravan.guard) /
                                   static_cast<float>(profile.guard_required);
  float chance = config_.robbery_base * profile.risk_factor * openness;
  if (chance < 0.0f) {
    chance = 0.0f;
  }
  if (chance > config_.max_robbery) {
    chance = config_.max_robbery;
  }
  return chance;
}

std::size_t TradeSystem::arrived_count() const noexcept {
  std::size_t count = 0;
  for (const TradeCaravan& caravan : caravans_) {
    if (caravan.status == CaravanStatus::Arrived) {
      ++count;
    }
  }
  return count;
}

std::size_t TradeSystem::robbed_count() const noexcept {
  std::size_t count = 0;
  for (const TradeCaravan& caravan : caravans_) {
    if (caravan.status == CaravanStatus::Robbed) {
      ++count;
    }
  }
  return count;
}

TradeContract* TradeSystem::contract_mut(std::uint32_t id) noexcept {
  if (id == 0 || static_cast<std::size_t>(id) > contracts_.size()) {
    return nullptr;
  }
  return &contracts_[static_cast<std::size_t>(id - 1)];
}

const TradeContract* TradeSystem::contract(std::uint32_t id) const noexcept {
  if (id == 0 || static_cast<std::size_t>(id) > contracts_.size()) {
    return nullptr;
  }
  return &contracts_[static_cast<std::size_t>(id - 1)];
}

std::uint32_t TradeSystem::add_contract(const TradeContract& contract) {
  TradeContract stored = contract;
  stored.id = static_cast<std::uint32_t>(contracts_.size()) + 1;
  contracts_.push_back(stored);
  return contracts_.back().id;
}

bool TradeSystem::advance_progress(std::uint32_t id, std::uint32_t units) {
  TradeContract* contract = contract_mut(id);
  if (contract == nullptr || contract->failed || contract->claimed || contract->completed ||
      contract->required == 0) {
    return false;
  }
  const std::uint64_t next = static_cast<std::uint64_t>(contract->progress) + units;
  const std::uint64_t target = contract->required;
  if (next >= target) {
    contract->progress = contract->required;
    contract->completed = true;
    events_.push_back(TradeEvent{TradeEventKind::ContractCompleted, contract->linked_caravan,
                                 contract->id, contract->faction, 0});
    return true;
  }
  contract->progress = static_cast<std::uint32_t>(next);
  return false;
}

bool TradeSystem::claim(std::uint32_t id, ItemStack* out_reward) {
  TradeContract* contract = contract_mut(id);
  if (contract == nullptr || !contract->completed || contract->failed || contract->claimed) {
    return false;
  }
  contract->claimed = true;
  apply_reputation(contract->faction, contract->reward_reputation);
  if (out_reward != nullptr) {
    *out_reward = contract->reward;
  }
  return true;
}

float& TradeSystem::reputation_slot(FactionId faction) {
  const std::size_t need = static_cast<std::size_t>(faction) + 1;
  if (reputation_.size() < need) {
    reputation_.resize(need, 0.0f);
  }
  return reputation_[faction];
}

float TradeSystem::reputation(FactionId faction) const noexcept {
  const std::size_t index = static_cast<std::size_t>(faction);
  if (index >= reputation_.size()) {
    return 0.0f;
  }
  return reputation_[index];
}

void TradeSystem::set_reputation(FactionId faction, float value) {
  reputation_slot(faction) = clamp_reputation(value);
}

void TradeSystem::apply_reputation(FactionId faction, float delta) {
  if (delta == 0.0f) {
    return;
  }
  float& slot = reputation_slot(faction);
  slot = clamp_reputation(slot + delta);
}

void TradeSystem::fail_contract(TradeContract& contract, Tick now) {
  if (contract.failed || contract.claimed || contract.completed) {
    return;
  }
  contract.failed = true;
  apply_reputation(contract.faction, -contract.penalty_reputation);
  events_.push_back(TradeEvent{TradeEventKind::ContractFailed, contract.linked_caravan, contract.id,
                               contract.faction, now});
}

void TradeSystem::arrive(TradeCaravan& caravan, const PriceSource* prices, Tick now) {
  caravan.status = CaravanStatus::Arrived;
  caravan.cargo_delivered = true;

  float value = 0.0f;
  std::uint32_t units = 0;
  for (const ItemStack& stack : caravan.cargo) {
    if (prices != nullptr) {
      value += prices->value_of(stack);
    }
    units += stack.count;
  }
  caravan.delivered_value = value;

  events_.push_back(TradeEvent{TradeEventKind::Arrived, caravan.id, caravan.linked_contract,
                               caravan.faction, now});

  if (caravan.linked_contract != 0) {
    const TradeContract* contract = this->contract(caravan.linked_contract);
    if (contract != nullptr) {
      if (contract->kind == ContractKind::Escort) {
        advance_progress(caravan.linked_contract, 1);
      } else {
        advance_progress(caravan.linked_contract, units);
      }
    }
  }
}

void TradeSystem::rob(TradeCaravan& caravan, Tick now) {
  caravan.status = CaravanStatus::Robbed;
  caravan.cargo_delivered = false;
  caravan.delivered_value = 0.0f;
  caravan.cargo.clear();

  events_.push_back(TradeEvent{TradeEventKind::Robbed, caravan.id, caravan.linked_contract,
                               caravan.faction, now});

  if (caravan.linked_contract != 0) {
    TradeContract* contract = contract_mut(caravan.linked_contract);
    if (contract != nullptr && contract->kind == ContractKind::Delivery) {
      fail_contract(*contract, now);
    }
  }
}

void TradeSystem::advance_day(Tick now, const PriceSource* prices) {
  for (TradeCaravan& caravan : caravans_) {
    if (caravan.status != CaravanStatus::EnRoute) {
      continue;
    }
    if (caravan.eta_tick <= now) {
      arrive(caravan, prices, now);
      continue;
    }
    if (rng_.next_float() < robbery_chance(caravan)) {
      rob(caravan, now);
    }
  }

  for (TradeContract& contract : contracts_) {
    if (contract.failed || contract.completed || contract.claimed) {
      continue;
    }
    if (contract.deadline != 0 && now >= contract.deadline) {
      fail_contract(contract, now);
    }
  }
}

} // namespace trade
} // namespace nd
