#include "factions.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>

namespace nd {
namespace factions {
namespace {

constexpr int clampi(int value, int lo, int hi) {
  return value < lo ? lo : (value > hi ? hi : value);
}

constexpr float clampf(float value, float lo, float hi) {
  return value < lo ? lo : (value > hi ? hi : value);
}

// Детерминированное размытие сида (splitmix64-финал): соседние seed дают
// некоррелированные начальные отношения.
std::uint64_t scramble64(std::uint64_t value) noexcept {
  value += 0x9E3779B97F4A7C15ull;
  value = (value ^ (value >> 30u)) * 0xBF58476D1CE4E5B9ull;
  value = (value ^ (value >> 27u)) * 0x94D049BB133111EBull;
  return value ^ (value >> 31u);
}

std::uint64_t mix(std::uint64_t hash, std::uint64_t value) noexcept {
  hash ^= value;
  hash *= 0x100000001B3ull;
  return hash;
}

std::uint64_t bits(float value) noexcept {
  return static_cast<std::uint64_t>(std::bit_cast<std::uint32_t>(value));
}

// Нейтральный множитель торговли: 0 при отношении -100, 0.5 при 0, 1 при +100.
float neutral_trade_factor(int attitude) noexcept {
  const float normalized =
      static_cast<float>(attitude) / static_cast<float>(kAttitudeMax - kAttitudeMin);
  return clampf(kTradeNeutralBase + normalized, 0.0f, 1.0f);
}

// Детерминированный бросок рейда от seed/дня/пары. Не трогает Rng системы,
// поэтому добавление рейдов не сдвигает поток отношений/миграций.
float raid_roll(std::uint64_t seed, std::uint64_t day, FactionId a, FactionId b) noexcept {
  std::uint64_t hash = mix(seed, day);
  hash = mix(hash, (static_cast<std::uint64_t>(a) << 16u) | static_cast<std::uint64_t>(b));
  hash = scramble64(hash);
  return static_cast<float>(hash >> 40u) * (1.0f / 16777216.0f); // 24 бита -> [0,1)
}

FactionResponsibilityMask responsibility_mask(FactionResponsibility responsibility) noexcept {
  return static_cast<FactionResponsibilityMask>(responsibility);
}

std::uint32_t to_u32(float value) noexcept {
  return value <= 0.0f ? 0u : static_cast<std::uint32_t>(value);
}

// Выводит эффективные черты и стартовые ресурсы из FactionDef.
//
// ethics/values/positions используются здесь: число норм даёт культурную
// сплочённость, а должности с Military/Diplomacy — военный и дипломатический
// вес. Дальше система работает с числами и не держит указатель на def.
FactionState derive_state(const FactionDef& def) {
  FactionState state;
  state.id = static_cast<FactionId>(def.id);
  state.def_id = def.id;
  state.tech_level = def.tech_level;
  state.ethics = static_cast<std::uint32_t>(def.ethics.size());
  state.values = static_cast<std::uint32_t>(def.values.size());

  float military = 0.0f;
  float diplomacy = 0.0f;
  for (const FactionPosition& position : def.positions) {
    state.positions += position.number;
    if ((position.responsibilities & responsibility_mask(FactionResponsibility::Military)) != 0) {
      military += 1.0f;
    }
    if ((position.responsibilities & responsibility_mask(FactionResponsibility::Diplomacy)) != 0) {
      diplomacy += 1.0f;
    }
  }

  const float mil = clampf(military * 0.5f, 0.0f, 1.0f);
  const float dip = clampf(diplomacy * 0.5f + def.trade * 0.5f, 0.0f, 1.0f);
  state.aggression = clampf(def.aggression + 0.1f * mil - 0.1f * dip, 0.0f, 1.0f);
  state.trade = clampf(def.trade + 0.1f * dip - 0.05f * mil, 0.0f, 1.0f);
  state.diplomacy = dip;

  state.max_pop = def.max_pop > 0 ? def.max_pop : 1u;
  state.population = state.max_pop;
  state.territory = std::max<std::uint32_t>(1u, static_cast<std::uint32_t>(def.sites.size()));
  state.food = static_cast<float>(state.population) * 0.5f;
  state.materials = static_cast<float>(state.population) * 0.2f;
  state.wealth = static_cast<float>(state.population) * (0.3f + 0.5f * state.trade);
  state.army = to_u32(static_cast<float>(state.population) * (0.02f + 0.06f * state.aggression));
  if (state.army == 0) {
    state.army = 1;
  }
  return state;
}

int initial_attitude(const FactionState& a, const FactionState& b, Rng& rng) noexcept {
  const int base =
      static_cast<int>(25.0f * (a.trade + b.trade) - 40.0f * (a.aggression + b.aggression));
  return clampi(base + rng.range(-5, 5), kAttitudeMin, kAttitudeMax);
}

} // namespace

FactionSystem::FactionSystem(std::uint64_t seed) : seed_(seed) {
  rng_.state = scramble64(seed);
  events_.reserve(256);
}

// ---------------------------------------------------------------------------
// Регистрация
// ---------------------------------------------------------------------------

bool FactionSystem::add(const FactionDef& def) {
  if (def.id == 0) {
    return false;
  }
  if (index_of(static_cast<FactionId>(def.id)) != kInvalidIndex) {
    return false;
  }

  factions_.push_back(derive_state(def));
  players_.push_back(PlayerStanding{});

  const std::size_t n = factions_.size();
  std::vector<Relation> grown(n * n);
  if (n > 1) {
    const std::size_t old = n - 1;
    for (std::size_t i = 0; i < old; ++i) {
      for (std::size_t j = 0; j < old; ++j) {
        grown[i * n + j] = relations_[i * old + j];
      }
    }
    for (std::size_t i = 0; i < old; ++i) {
      Relation relation;
      relation.attitude = initial_attitude(factions_[i], factions_[old], rng_);
      grown[i * n + old] = relation;
      grown[old * n + i] = relation;
    }
  }
  relations_.swap(grown);
  return true;
}

std::size_t FactionSystem::index_of(FactionId id) const noexcept {
  for (std::size_t i = 0; i < factions_.size(); ++i) {
    if (factions_[i].id == id) {
      return i;
    }
  }
  return kInvalidIndex;
}

FactionId FactionSystem::id_at(std::size_t index) const noexcept {
  return index < factions_.size() ? factions_[index].id : 0;
}

const FactionState* FactionSystem::state(FactionId id) const noexcept {
  const std::size_t index = index_of(id);
  return index == kInvalidIndex ? nullptr : &factions_[index];
}

FactionState* FactionSystem::state(FactionId id) noexcept {
  const std::size_t index = index_of(id);
  return index == kInvalidIndex ? nullptr : &factions_[index];
}

// ---------------------------------------------------------------------------
// Отношения
// ---------------------------------------------------------------------------

void FactionSystem::write_relation(std::size_t i, std::size_t j,
                                   const Relation& relation) noexcept {
  const std::size_t n = factions_.size();
  relations_[i * n + j] = relation;
  relations_[j * n + i] = relation;
}

Relation FactionSystem::relation(FactionId a, FactionId b) const noexcept {
  const std::size_t i = index_of(a);
  const std::size_t j = index_of(b);
  if (i == kInvalidIndex || j == kInvalidIndex) {
    return Relation{};
  }
  return relations_[i * factions_.size() + j];
}

std::int32_t FactionSystem::attitude(FactionId a, FactionId b) const noexcept {
  return relation(a, b).attitude;
}

DiplomaticStatus FactionSystem::status(FactionId a, FactionId b) const noexcept {
  return relation(a, b).status;
}

bool FactionSystem::at_war(FactionId a, FactionId b) const noexcept {
  return status(a, b) == DiplomaticStatus::War;
}

bool FactionSystem::allied(FactionId a, FactionId b) const noexcept {
  return status(a, b) == DiplomaticStatus::Alliance;
}

void FactionSystem::set_attitude(FactionId a, FactionId b, int value) noexcept {
  const std::size_t i = index_of(a);
  const std::size_t j = index_of(b);
  if (i == kInvalidIndex || j == kInvalidIndex || i == j) {
    return;
  }
  Relation current = relations_[i * factions_.size() + j];
  current.attitude = clampi(value, kAttitudeMin, kAttitudeMax);
  write_relation(i, j, current);
}

void FactionSystem::adjust_attitude(FactionId a, FactionId b, int delta) noexcept {
  const std::size_t i = index_of(a);
  const std::size_t j = index_of(b);
  if (i == kInvalidIndex || j == kInvalidIndex || i == j) {
    return;
  }
  Relation current = relations_[i * factions_.size() + j];
  current.attitude = clampi(current.attitude + delta, kAttitudeMin, kAttitudeMax);
  write_relation(i, j, current);
}

void FactionSystem::declare_war_at(std::size_t i, std::size_t j) noexcept {
  const std::size_t n = factions_.size();
  Relation current = relations_[i * n + j];
  if (current.status == DiplomaticStatus::War) {
    return;
  }
  current.status = DiplomaticStatus::War;
  current.war_days = 0;
  current.truce_days = 0;
  current.attitude = clampi(current.attitude - 20, kAttitudeMin, kAttitudeMax);
  write_relation(i, j, current);
  push_event(FactionEventKind::WarDeclared, factions_[i].id, factions_[j].id, -current.attitude);

  // Союзник игрока вступает в войну: репутация игрока у противника падает.
  if (players_[i].status == DiplomaticStatus::Alliance) {
    players_[j].reputation =
        clampi(players_[j].reputation - kAllyWarReputationPenalty, kAttitudeMin, kAttitudeMax);
  }
  if (players_[j].status == DiplomaticStatus::Alliance) {
    players_[i].reputation =
        clampi(players_[i].reputation - kAllyWarReputationPenalty, kAttitudeMin, kAttitudeMax);
  }
}

void FactionSystem::make_peace_at(std::size_t i, std::size_t j) noexcept {
  const std::size_t n = factions_.size();
  Relation current = relations_[i * n + j];
  if (current.status != DiplomaticStatus::War) {
    return;
  }
  current.status = DiplomaticStatus::Neutral;
  current.war_days = 0;
  current.truce_days = kStartTruceDays;
  current.attitude =
      clampi(std::max(current.attitude, kPostWarAttitude), kAttitudeMin, kAttitudeMax);
  write_relation(i, j, current);
  push_event(FactionEventKind::PeaceMade, factions_[i].id, factions_[j].id, 0);

  // Мир союзника игрока немного восстанавливает репутацию у обеих сторон.
  if (players_[i].status == DiplomaticStatus::Alliance) {
    players_[j].reputation =
        clampi(players_[j].reputation + kAllyPeaceReputationBonus, kAttitudeMin, kAttitudeMax);
  }
  if (players_[j].status == DiplomaticStatus::Alliance) {
    players_[i].reputation =
        clampi(players_[i].reputation + kAllyPeaceReputationBonus, kAttitudeMin, kAttitudeMax);
  }
}

void FactionSystem::form_alliance_at(std::size_t i, std::size_t j) noexcept {
  const std::size_t n = factions_.size();
  Relation current = relations_[i * n + j];
  if (current.status != DiplomaticStatus::Neutral) {
    return;
  }
  current.status = DiplomaticStatus::Alliance;
  current.war_days = 0;
  current.attitude =
      clampi(std::max(current.attitude, kAllianceAttitude), kAttitudeMin, kAttitudeMax);
  write_relation(i, j, current);
  push_event(FactionEventKind::AllianceFormed, factions_[i].id, factions_[j].id, 0);
}

void FactionSystem::break_alliance_at(std::size_t i, std::size_t j) noexcept {
  const std::size_t n = factions_.size();
  Relation current = relations_[i * n + j];
  if (current.status != DiplomaticStatus::Alliance) {
    return;
  }
  current.status = DiplomaticStatus::Neutral;
  current.attitude = clampi(current.attitude - 10, kAttitudeMin, kAttitudeMax);
  write_relation(i, j, current);
  push_event(FactionEventKind::AllianceBroken, factions_[i].id, factions_[j].id, 0);
}

bool FactionSystem::declare_war(FactionId a, FactionId b) noexcept {
  const std::size_t i = index_of(a);
  const std::size_t j = index_of(b);
  if (i == kInvalidIndex || j == kInvalidIndex || i == j) {
    return false;
  }
  declare_war_at(i, j);
  return true;
}

bool FactionSystem::make_peace(FactionId a, FactionId b) noexcept {
  const std::size_t i = index_of(a);
  const std::size_t j = index_of(b);
  if (i == kInvalidIndex || j == kInvalidIndex || i == j) {
    return false;
  }
  if (relations_[i * factions_.size() + j].status != DiplomaticStatus::War) {
    return false;
  }
  make_peace_at(i, j);
  return true;
}

bool FactionSystem::form_alliance(FactionId a, FactionId b) noexcept {
  const std::size_t i = index_of(a);
  const std::size_t j = index_of(b);
  if (i == kInvalidIndex || j == kInvalidIndex || i == j) {
    return false;
  }
  if (relations_[i * factions_.size() + j].status != DiplomaticStatus::Neutral) {
    return false;
  }
  form_alliance_at(i, j);
  return true;
}

bool FactionSystem::break_alliance(FactionId a, FactionId b) noexcept {
  const std::size_t i = index_of(a);
  const std::size_t j = index_of(b);
  if (i == kInvalidIndex || j == kInvalidIndex || i == j) {
    return false;
  }
  if (relations_[i * factions_.size() + j].status != DiplomaticStatus::Alliance) {
    return false;
  }
  break_alliance_at(i, j);
  return true;
}

std::size_t FactionSystem::war_count() const noexcept {
  const std::size_t n = factions_.size();
  std::size_t count = 0;
  for (std::size_t i = 0; i < n; ++i) {
    for (std::size_t j = i + 1; j < n; ++j) {
      if (relations_[i * n + j].status == DiplomaticStatus::War) {
        ++count;
      }
    }
  }
  return count;
}

std::size_t FactionSystem::alliance_count() const noexcept {
  const std::size_t n = factions_.size();
  std::size_t count = 0;
  for (std::size_t i = 0; i < n; ++i) {
    for (std::size_t j = i + 1; j < n; ++j) {
      if (relations_[i * n + j].status == DiplomaticStatus::Alliance) {
        ++count;
      }
    }
  }
  return count;
}

// ---------------------------------------------------------------------------
// Влияние на торговлю и рейды
// ---------------------------------------------------------------------------

float FactionSystem::trade_factor_at(std::size_t i, std::size_t j) const noexcept {
  const Relation& relation_ref = relations_[i * factions_.size() + j];
  switch (relation_ref.status) {
  case DiplomaticStatus::War:
    return 0.0f;
  case DiplomaticStatus::Alliance: {
    const float common = std::min(factions_[i].trade, factions_[j].trade);
    return 1.0f + kTradeAllianceBonus * (0.5f + common);
  }
  case DiplomaticStatus::Neutral:
  case DiplomaticStatus::Count:
    break;
  }
  return neutral_trade_factor(relation_ref.attitude);
}

float FactionSystem::raid_chance_at(std::size_t i, std::size_t j) const noexcept {
  const Relation& relation_ref = relations_[i * factions_.size() + j];
  if (relation_ref.status == DiplomaticStatus::Alliance || i == j) {
    return 0.0f;
  }
  const float aggression = clampf(factions_[i].aggression, 0.0f, 1.0f);
  if (relation_ref.status == DiplomaticStatus::War) {
    return clampf(kRaidWarChance + kRaidWarAggression * aggression, 0.0f, kRaidMaxChance);
  }
  if (relation_ref.attitude > kRaidAttitude) {
    return 0.0f;
  }
  const float hostility = static_cast<float>(kRaidAttitude - relation_ref.attitude) /
                          static_cast<float>(kRaidAttitude - kAttitudeMin);
  return clampf(kRaidNeutralChance * hostility * (0.5f + aggression), 0.0f, kRaidMaxChance);
}

float FactionSystem::trade_factor(FactionId a, FactionId b) const noexcept {
  const std::size_t i = index_of(a);
  const std::size_t j = index_of(b);
  if (i == kInvalidIndex || j == kInvalidIndex || i == j) {
    return 0.0f;
  }
  return trade_factor_at(i, j);
}

float FactionSystem::raid_chance(FactionId a, FactionId b) const noexcept {
  const std::size_t i = index_of(a);
  const std::size_t j = index_of(b);
  if (i == kInvalidIndex || j == kInvalidIndex || i == j) {
    return 0.0f;
  }
  return raid_chance_at(i, j);
}

// ---------------------------------------------------------------------------
// Игрок
// ---------------------------------------------------------------------------

std::int32_t FactionSystem::reputation(FactionId id) const noexcept {
  const std::size_t index = index_of(id);
  return index == kInvalidIndex ? 0 : players_[index].reputation;
}

void FactionSystem::adjust_reputation(FactionId id, int delta) noexcept {
  const std::size_t index = index_of(id);
  if (index == kInvalidIndex) {
    return;
  }
  PlayerStanding& standing = players_[index];
  standing.reputation = clampi(standing.reputation + delta, kAttitudeMin, kAttitudeMax);
}

DiplomaticStatus FactionSystem::player_status(FactionId id) const noexcept {
  const std::size_t index = index_of(id);
  return index == kInvalidIndex ? DiplomaticStatus::Neutral : players_[index].status;
}

bool FactionSystem::player_at_war(FactionId id) const noexcept {
  return player_status(id) == DiplomaticStatus::War;
}

bool FactionSystem::player_allied(FactionId id) const noexcept {
  return player_status(id) == DiplomaticStatus::Alliance;
}

float FactionSystem::player_trade_factor(FactionId id) const noexcept {
  const std::size_t index = index_of(id);
  if (index == kInvalidIndex) {
    return 0.0f;
  }
  const PlayerStanding& standing = players_[index];
  if (standing.status == DiplomaticStatus::War) {
    return 0.0f;
  }
  if (standing.status == DiplomaticStatus::Alliance) {
    return 1.0f + kTradeAllianceBonus * (0.5f + factions_[index].trade);
  }
  return neutral_trade_factor(standing.reputation);
}

float FactionSystem::player_raid_chance(FactionId id) const noexcept {
  const std::size_t index = index_of(id);
  if (index == kInvalidIndex) {
    return 0.0f;
  }
  const PlayerStanding& standing = players_[index];
  if (standing.status == DiplomaticStatus::Alliance) {
    return 0.0f;
  }
  const float aggression = clampf(factions_[index].aggression, 0.0f, 1.0f);
  if (standing.status == DiplomaticStatus::War) {
    return clampf(kRaidPlayerWarChance + kRaidPlayerWarAggression * aggression, 0.0f,
                  kRaidMaxChance);
  }
  if (standing.reputation > kRaidAttitude) {
    return 0.0f;
  }
  const float hostility = static_cast<float>(kRaidAttitude - standing.reputation) /
                          static_cast<float>(kRaidAttitude - kAttitudeMin);
  return clampf(kRaidNeutralChance * hostility * (0.5f + aggression), 0.0f, kRaidMaxChance);
}

ActionResult FactionSystem::diplo_action(FactionId id, FactionAction action) noexcept {
  ActionResult result;
  result.action = action;

  const std::size_t index = index_of(id);
  if (index == kInvalidIndex) {
    return result;
  }

  PlayerStanding& standing = players_[index];
  FactionState& faction = factions_[index];

  switch (action) {
  case FactionAction::Contact:
    if (standing.status == DiplomaticStatus::War) {
      result.ok = false;
    } else {
      standing.reputation = clampi(standing.reputation + 4, kAttitudeMin, kAttitudeMax);
      result.ok = true;
    }
    break;

  case FactionAction::Trade:
    if (standing.status == DiplomaticStatus::War || standing.reputation < kTradeReputationMin) {
      standing.reputation = clampi(standing.reputation - 1, kAttitudeMin, kAttitudeMax);
      result.ok = false;
    } else {
      standing.reputation = clampi(standing.reputation + 3, kAttitudeMin, kAttitudeMax);
      const float cap = static_cast<float>(faction.population) * 8.0f + 8.0f;
      faction.wealth = clampf(faction.wealth + 5.0f, 0.0f, cap);
      result.ok = true;
    }
    break;

  case FactionAction::ProposeAlliance:
    if (standing.status == DiplomaticStatus::Alliance) {
      result.ok = true;
    } else if (standing.status == DiplomaticStatus::War) {
      result.ok = false;
    } else if (standing.reputation >= kAllianceReputationMin && faction.trade >= kAllianceTrade) {
      standing.status = DiplomaticStatus::Alliance;
      standing.war_days = 0;
      standing.reputation = clampi(standing.reputation + 10, kAttitudeMin, kAttitudeMax);
      push_event(FactionEventKind::AllianceFormed, faction.id, 0, 0);
      result.ok = true;
    } else {
      standing.reputation = clampi(standing.reputation - 5, kAttitudeMin, kAttitudeMax);
      result.ok = false;
    }
    break;

  case FactionAction::DeclareWar:
    standing.status = DiplomaticStatus::War;
    standing.war_days = 0;
    standing.reputation = clampi(std::min(standing.reputation, -60), kAttitudeMin, kAttitudeMax);
    push_event(FactionEventKind::WarDeclared, faction.id, 0, 0);
    result.ok = true;
    break;

  case FactionAction::MakePeace:
    if (standing.status != DiplomaticStatus::War) {
      result.ok = false;
    } else if (standing.reputation >= kPeaceReputationMin ||
               standing.war_days >= kForcedPlayerPeaceDays) {
      standing.status = DiplomaticStatus::Neutral;
      standing.war_days = 0;
      standing.reputation = clampi(standing.reputation + 5, kAttitudeMin, kAttitudeMax);
      push_event(FactionEventKind::PlayerPeace, faction.id, 0, 0);
      result.ok = true;
    } else {
      standing.reputation = clampi(standing.reputation - 2, kAttitudeMin, kAttitudeMax);
      result.ok = false;
    }
    break;

  case FactionAction::Count:
    break;
  }

  result.status = standing.status;
  result.reputation = standing.reputation;
  return result;
}

// ---------------------------------------------------------------------------
// Тик
// ---------------------------------------------------------------------------

void FactionSystem::push_event(FactionEventKind kind, FactionId a, FactionId b,
                               std::int32_t value) noexcept {
  events_.push_back(FactionEvent{kind, a, b, value});
}

void FactionSystem::economy_pass() noexcept {
  const std::size_t n = factions_.size();
  for (std::size_t i = 0; i < n; ++i) {
    FactionState& state_ref = factions_[i];

    bool in_war = players_[i].status == DiplomaticStatus::War;
    for (std::size_t j = 0; j < n && !in_war; ++j) {
      if (i != j && relations_[i * n + j].status == DiplomaticStatus::War) {
        in_war = true;
      }
    }

    const float territory = static_cast<float>(state_ref.territory);
    const float population = static_cast<float>(state_ref.population);

    const float food_produced = territory * 20.0f * (1.0f + 0.5f * state_ref.trade) *
                                (1.0f + 0.1f * static_cast<float>(state_ref.tech_level));
    const float food_used = population * 0.05f;
    state_ref.food =
        clampf(state_ref.food + food_produced - food_used, 0.0f, population * 4.0f + 1.0f);

    const float wealth_cap = population * 8.0f + 8.0f;
    float wealth_delta =
        state_ref.trade * territory * 2.0f - static_cast<float>(state_ref.army) * 0.05f;
    // M46-ECON-01: вклад игрока — только превышение player_trade_factor над
    // нейтральной базой kTradeNeutralBase (0.5). Так нейтральная репутация 0
    // даёт 0 (как до M46), союз/высокая репутация — положительную надбавку, а
    // вражда/война — 0 (не отрицательный доход). Это награда за репутацию, а
    // не безусловная дотация всем фракциям.
    const float player_trade = player_trade_factor(state_ref.id);
    const float player_excess =
        player_trade > kTradeNeutralBase ? player_trade - kTradeNeutralBase : 0.0f;
    wealth_delta += kPlayerTradeWealth * player_excess;
    // Торговый доход от партнёров: союз > нейтралитет, война обнуляет вклад.
    float trade_partners = 0.0f;
    for (std::size_t j = 0; j < n; ++j) {
      if (j != i) {
        trade_partners += trade_factor_at(i, j);
      }
    }
    wealth_delta += kTradePartnerWealth * trade_partners;
    state_ref.wealth = clampf(state_ref.wealth + wealth_delta, 0.0f, wealth_cap);

    const float materials_cap = population * 6.0f + 8.0f;
    const float materials_delta =
        territory * 1.5f - static_cast<float>(state_ref.army) * 0.02f - (in_war ? 2.0f : 0.0f);
    state_ref.materials = clampf(state_ref.materials + materials_delta, 0.0f, materials_cap);

    const float army_target = population * (in_war ? (0.03f + 0.07f * state_ref.aggression)
                                                   : (0.01f + 0.02f * state_ref.aggression));
    const std::uint32_t target_army = std::max<std::uint32_t>(1u, to_u32(army_target));
    const std::uint32_t army_step = std::max<std::uint32_t>(1u, state_ref.population / 100u);
    if (state_ref.army < target_army) {
      state_ref.army = std::min(target_army, state_ref.army + army_step);
    } else if (state_ref.army > target_army) {
      state_ref.army -= std::min(army_step, state_ref.army - target_army);
    }

    if (!in_war && state_ref.food > population * 0.5f && state_ref.population < state_ref.max_pop) {
      const std::uint32_t growth = std::max<std::uint32_t>(1u, state_ref.population / 1000u);
      state_ref.population = std::min(state_ref.max_pop, state_ref.population + growth);
    }

    if (state_ref.food <= 0.0f && state_ref.population > 1) {
      const std::uint32_t loss = std::max<std::uint32_t>(1u, state_ref.population / 50u);
      state_ref.population = state_ref.population > loss ? state_ref.population - loss : 1u;
      push_event(FactionEventKind::Famine, state_ref.id, 0, static_cast<std::int32_t>(loss));
    }
  }
}

void FactionSystem::relations_pass() noexcept {
  const std::size_t n = factions_.size();
  for (std::size_t i = 0; i < n; ++i) {
    for (std::size_t j = i + 1; j < n; ++j) {
      const FactionState& a = factions_[i];
      const FactionState& b = factions_[j];
      const int target = clampi(static_cast<int>(40.0f * (a.trade + b.trade) -
                                                 50.0f * (a.aggression + b.aggression) +
                                                 20.0f * (a.diplomacy + b.diplomacy)),
                                kAttitudeMin, kAttitudeMax);

      Relation current = relations_[i * n + j];
      switch (current.status) {
      case DiplomaticStatus::Neutral: {
        if (current.truce_days > 0) {
          --current.truce_days;
        }
        const int step = clampi(target - current.attitude, -kMaxAttitudeStep, kMaxAttitudeStep);
        current.attitude =
            clampi(current.attitude + step + rng_.range(-1, 1), kAttitudeMin, kAttitudeMax);

        if (current.attitude <= kWarAttitude &&
            std::max(a.aggression, b.aggression) >= kWarAggression && current.truce_days == 0) {
          declare_war_at(i, j);
        } else if (current.attitude >= kAllianceAttitude &&
                   std::min(a.trade, b.trade) >= kAllianceTrade) {
          form_alliance_at(i, j);
          maybe_migrate(i, j);
        } else {
          write_relation(i, j, current);
          maybe_migrate(i, j);
        }
        break;
      }

      case DiplomaticStatus::War: {
        const std::uint32_t loss_i = std::max<std::uint32_t>(1u, factions_[j].army / 100u);
        const std::uint32_t loss_j = std::max<std::uint32_t>(1u, factions_[i].army / 100u);
        factions_[i].army = factions_[i].army > loss_i ? factions_[i].army - loss_i : 0u;
        factions_[j].army = factions_[j].army > loss_j ? factions_[j].army - loss_j : 0u;

        const float cap_i = static_cast<float>(factions_[i].population) * 8.0f + 8.0f;
        const float cap_j = static_cast<float>(factions_[j].population) * 8.0f + 8.0f;
        factions_[i].wealth = clampf(factions_[i].wealth - 1.0f, 0.0f, cap_i);
        factions_[j].wealth = clampf(factions_[j].wealth - 1.0f, 0.0f, cap_j);
        factions_[i].materials = clampf(factions_[i].materials - 1.0f, 0.0f, cap_i);
        factions_[j].materials = clampf(factions_[j].materials - 1.0f, 0.0f, cap_j);

        current.attitude = clampi(current.attitude - 1, kAttitudeMin, kAttitudeMax);
        if (current.war_days < kWarMaxDays) {
          ++current.war_days;
        }
        write_relation(i, j, current);

        if (current.war_days % kRefugeeIntervalDays == 0) {
          const std::size_t loser = factions_[i].army <= factions_[j].army ? i : j;
          const std::size_t other = loser == i ? j : i;
          const std::uint32_t amount = refugee_amount(loser);
          if (amount > 0 && factions_[loser].population > amount) {
            const std::size_t receiver = refugee_receiver(loser, other);
            transfer_population(loser, receiver, amount);
            const FactionId receiver_id = receiver == kInvalidIndex ? 0 : factions_[receiver].id;
            push_event(FactionEventKind::Refugees, factions_[loser].id, receiver_id,
                       static_cast<std::int32_t>(amount));
          }
        }

        if (current.war_days >= kWarMaxDays) {
          make_peace_at(i, j);
        }
        break;
      }

      case DiplomaticStatus::Alliance: {
        const int step = clampi(target - current.attitude, -kMaxAttitudeStep, kMaxAttitudeStep);
        current.attitude =
            clampi(current.attitude + step + rng_.range(-1, 1), kAttitudeMin, kAttitudeMax);
        write_relation(i, j, current);
        if (current.attitude < kAllianceBreakAttitude) {
          break_alliance_at(i, j);
        } else {
          maybe_migrate(i, j);
        }
        break;
      }

      case DiplomaticStatus::Count:
        break;
      }
    }
  }
}

void FactionSystem::apply_raid(std::size_t raider, std::size_t target) noexcept {
  FactionState& attacker = factions_[raider];
  FactionState& victim = factions_[target];

  // Добыча ограничена богатством жертвы: рейд не создаёт ресурсы из воздуха.
  const float loot = std::min(victim.wealth, 1.0f + victim.trade * 2.0f);
  victim.wealth =
      clampf(victim.wealth - loot, 0.0f, static_cast<float>(victim.population) * 8.0f + 8.0f);
  const float attacker_cap = static_cast<float>(attacker.population) * 8.0f + 8.0f;
  attacker.wealth = clampf(attacker.wealth + loot * 0.5f, 0.0f, attacker_cap);

  victim.materials =
      clampf(victim.materials - 1.0f, 0.0f, static_cast<float>(victim.population) * 6.0f + 8.0f);
  const std::uint32_t loss = std::max<std::uint32_t>(1u, victim.population / 200u);
  if (victim.population > loss) {
    victim.population -= loss;
  }

  push_event(FactionEventKind::Raid, attacker.id, victim.id,
             static_cast<std::int32_t>(std::max(1.0f, loot)));
}

void FactionSystem::raids_pass() noexcept {
  const std::size_t n = factions_.size();
  for (std::size_t i = 0; i < n; ++i) {
    for (std::size_t j = i + 1; j < n; ++j) {
      if (relations_[i * n + j].status == DiplomaticStatus::Alliance) {
        continue;
      }
      // Нападает более агрессивная сторона; при равенстве — меньший id.
      const std::size_t raider = factions_[i].aggression >= factions_[j].aggression ? i : j;
      const std::size_t target = raider == i ? j : i;
      const float chance = raid_chance_at(raider, target);
      if (chance <= 0.0f) {
        continue;
      }
      if (raid_roll(seed_, day_, factions_[raider].id, factions_[target].id) < chance) {
        apply_raid(raider, target);
      }
    }
  }

  // Налёты на караваны игрока: вражда/война без объявления войны.
  for (std::size_t i = 0; i < n; ++i) {
    const float chance = player_raid_chance(factions_[i].id);
    if (chance <= 0.0f) {
      continue;
    }
    if (raid_roll(seed_, day_, factions_[i].id, 0) < chance) {
      const std::int32_t value =
          static_cast<std::int32_t>(std::max<std::uint32_t>(1u, factions_[i].army / 50u));
      push_event(FactionEventKind::Raid, factions_[i].id, 0, value);
    }
  }
}

void FactionSystem::player_pass() noexcept {
  const std::size_t n = factions_.size();
  for (std::size_t i = 0; i < n; ++i) {
    PlayerStanding& standing = players_[i];
    FactionState& state_ref = factions_[i];
    const float health_cap = static_cast<float>(state_ref.population) * 8.0f + 8.0f;

    if (standing.status == DiplomaticStatus::War) {
      const std::uint32_t loss = std::max<std::uint32_t>(1u, state_ref.army / 50u);
      state_ref.army = state_ref.army > loss ? state_ref.army - loss : 0u;
      state_ref.wealth = clampf(state_ref.wealth - 1.0f, 0.0f, health_cap);
      state_ref.materials = clampf(state_ref.materials - 1.0f, 0.0f, health_cap);

      if (standing.war_days < 65535u) {
        ++standing.war_days;
      }
      if ((standing.reputation >= kPlayerPeaceReputation &&
           standing.war_days >= kPlayerPeaceDays) ||
          standing.war_days >= kForcedPlayerPeaceDays) {
        standing.status = DiplomaticStatus::Neutral;
        standing.war_days = 0;
        standing.reputation = clampi(standing.reputation + 5, kAttitudeMin, kAttitudeMax);
        push_event(FactionEventKind::PlayerPeace, state_ref.id, 0, 0);
      }
    } else if (standing.status == DiplomaticStatus::Alliance) {
      state_ref.wealth = clampf(state_ref.wealth + 0.5f, 0.0f, health_cap);
    }
  }
}

void FactionSystem::maybe_migrate(std::size_t i, std::size_t j) noexcept {
  if (day_ % kMigrationIntervalDays != 0) {
    return;
  }
  const Relation& relation_ref = relations_[i * factions_.size() + j];
  if (relation_ref.status == DiplomaticStatus::War ||
      relation_ref.attitude < kMigrationMinAttitude ||
      std::min(factions_[i].trade, factions_[j].trade) < kMigrationMinTrade) {
    return;
  }

  if (factions_[i].wealth <= factions_[j].wealth) {
    transfer_population(i, j, 1);
  } else {
    transfer_population(j, i, 1);
  }
  push_event(FactionEventKind::Migration, factions_[i].id, factions_[j].id, 1);
}

void FactionSystem::transfer_population(std::size_t from, std::size_t to,
                                        std::uint32_t amount) noexcept {
  if (amount == 0 || from == to || from >= factions_.size()) {
    return;
  }

  FactionState& source = factions_[from];
  if (source.population <= 1) {
    return;
  }
  amount = std::min(amount, source.population - 1u);
  if (amount == 0) {
    return;
  }
  source.population -= amount;

  if (to >= factions_.size()) {
    return; // некуда переселять: люди уходят из симуляции
  }
  FactionState& target = factions_[to];
  const std::uint32_t room =
      target.max_pop > target.population ? target.max_pop - target.population : 0u;
  target.population += std::min(amount, room);
}

std::uint32_t FactionSystem::refugee_amount(std::size_t index) const noexcept {
  const std::uint32_t population = factions_[index].population;
  return std::max<std::uint32_t>(1u, population / 50u);
}

std::size_t FactionSystem::refugee_receiver(std::size_t from, std::size_t avoid) const noexcept {
  const std::size_t n = factions_.size();
  std::size_t best = kInvalidIndex;
  int best_attitude = -101;
  for (std::size_t k = 0; k < n; ++k) {
    if (k == from || k == avoid) {
      continue;
    }
    const Relation& relation_ref = relations_[from * n + k];
    if (relation_ref.status == DiplomaticStatus::War) {
      continue;
    }
    if (relation_ref.attitude > best_attitude) {
      best_attitude = relation_ref.attitude;
      best = k;
    }
  }
  return best;
}

void FactionSystem::update_daily() noexcept {
  ++day_;
  events_.clear();
  economy_pass();
  relations_pass();
  raids_pass();
  player_pass();
}

// ---------------------------------------------------------------------------
// Дайджест
// ---------------------------------------------------------------------------

std::uint64_t FactionSystem::digest() const noexcept {
  std::uint64_t hash = 0xCBF29CE484222325ull;
  hash = mix(hash, day_);
  hash = mix(hash, rng_.state);
  hash = mix(hash, static_cast<std::uint64_t>(factions_.size()));

  for (const FactionState& state_ref : factions_) {
    hash = mix(hash, state_ref.id);
    hash = mix(hash, state_ref.def_id);
    hash = mix(hash, bits(state_ref.aggression));
    hash = mix(hash, bits(state_ref.trade));
    hash = mix(hash, bits(state_ref.diplomacy));
    hash = mix(hash, state_ref.tech_level);
    hash = mix(hash, state_ref.ethics);
    hash = mix(hash, state_ref.values);
    hash = mix(hash, state_ref.positions);
    hash = mix(hash, state_ref.population);
    hash = mix(hash, state_ref.max_pop);
    hash = mix(hash, state_ref.army);
    hash = mix(hash, state_ref.territory);
    hash = mix(hash, bits(state_ref.food));
    hash = mix(hash, bits(state_ref.materials));
    hash = mix(hash, bits(state_ref.wealth));
  }

  const std::size_t n = factions_.size();
  for (std::size_t i = 0; i < n; ++i) {
    for (std::size_t j = i + 1; j < n; ++j) {
      const Relation& relation_ref = relations_[i * n + j];
      hash = mix(hash, static_cast<std::uint64_t>(relation_ref.attitude + 100));
      hash = mix(hash, static_cast<std::uint64_t>(relation_ref.status));
      hash = mix(hash, relation_ref.war_days);
      hash = mix(hash, relation_ref.truce_days);
    }
  }

  for (const PlayerStanding& standing : players_) {
    hash = mix(hash, static_cast<std::uint64_t>(standing.reputation + 100));
    hash = mix(hash, static_cast<std::uint64_t>(standing.status));
    hash = mix(hash, standing.war_days);
    hash = mix(hash, standing.truce_days);
  }
  return hash;
}

} // namespace factions
} // namespace nd
