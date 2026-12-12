// src/economy/market/contract_system.cpp — базовые контракты (M8-MARKET-01).
//
// Зона: src/economy/market/** (AGENTS.md §2). Контракт: contracts/economy.hpp.
//
// Устройство:
//   * entries_ — только растёт, поэтому id = 1-based индекс остаётся валидным
//     на всё время жизни системы (это важно для ссылок из UI/сейва);
//   * progress зажимается в required (uint64 промежуточно — нет переполнения);
//   * completed/expired/claimed — чистые запросы; claim() единственная мутация
//     статуса, награда начисляется вызывающей стороной;
//   * фракционной симуляции и генерации предложений здесь нет — это отдельная
//     задача; ContractSystem лишь ведёт уже выданные контракты.

#include "contract_system.hpp"

namespace nd {
namespace market {

ContractSystem::Id ContractSystem::add(const Contract& contract, std::uint32_t required) {
  Entry entry;
  entry.contract = contract;
  entry.required = required;
  entry.claimed = false;
  entries_.push_back(entry);
  return static_cast<Id>(entries_.size());
}

const ContractSystem::Entry* ContractSystem::entry(Id id) const noexcept {
  if (id == kInvalidId || static_cast<std::size_t>(id) > entries_.size()) {
    return nullptr;
  }
  return &entries_[static_cast<std::size_t>(id - 1)];
}

ContractSystem::Entry* ContractSystem::entry(Id id) noexcept {
  if (id == kInvalidId || static_cast<std::size_t>(id) > entries_.size()) {
    return nullptr;
  }
  return &entries_[static_cast<std::size_t>(id - 1)];
}

const Contract* ContractSystem::get(Id id) const noexcept {
  const Entry* record = entry(id);
  return record != nullptr ? &record->contract : nullptr;
}

std::uint32_t ContractSystem::required(Id id) const noexcept {
  const Entry* record = entry(id);
  return record != nullptr ? record->required : 0;
}

bool ContractSystem::advance(Id id, std::uint32_t units) noexcept {
  Entry* record = entry(id);
  if (record == nullptr || record->claimed) {
    return false;
  }
  const std::uint64_t next = static_cast<std::uint64_t>(record->contract.progress) + units;
  const std::uint64_t target = record->required;
  record->contract.progress = static_cast<std::uint32_t>(next < target ? next : target);
  return complete(id);
}

bool ContractSystem::complete(Id id) const noexcept {
  const Entry* record = entry(id);
  return record != nullptr && record->required > 0 && record->contract.progress >= record->required;
}

bool ContractSystem::expired(Id id, Tick now) const noexcept {
  const Entry* record = entry(id);
  if (record == nullptr || record->contract.deadline == 0) {
    return false;
  }
  return now >= static_cast<Tick>(record->contract.deadline);
}

bool ContractSystem::claimed(Id id) const noexcept {
  const Entry* record = entry(id);
  return record != nullptr && record->claimed;
}

bool ContractSystem::claimable(Id id, Tick now) const noexcept {
  return complete(id) && !claimed(id) && !expired(id, now);
}

bool ContractSystem::claim(Id id, Tick now) noexcept {
  if (!claimable(id, now)) {
    return false;
  }
  Entry* record = entry(id);
  record->claimed = true;
  return true;
}

std::size_t ContractSystem::active_count(Tick now) const noexcept {
  std::size_t count = 0;
  for (const Entry& record : entries_) {
    if (record.claimed) {
      continue;
    }
    if (record.contract.deadline != 0 && now >= static_cast<Tick>(record.contract.deadline)) {
      continue;
    }
    ++count;
  }
  return count;
}

} // namespace market
} // namespace nd
