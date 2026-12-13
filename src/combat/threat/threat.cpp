// src/combat/threat/threat.cpp — волны, рейды, цели, состав, кулдауны и
// предупреждения (M7-THREAT-02).
//
// Зона: src/combat/threat/** (AGENTS.md §2). Поведение и константы описаны в
// threat.hpp; здесь только реализация. tick() — горячий путь: фиксированные
// массивы, без аллокаций, без глобального состояния, без рендера.

#include "threat.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace nd {
namespace {

constexpr std::size_t kFactionCount = static_cast<std::size_t>(ThreatFaction::Count);
constexpr std::size_t kStyleCount = static_cast<std::size_t>(RaidStyle::Count);
constexpr std::size_t kTargetKindCount = static_cast<std::size_t>(RaidTargetKind::Count);
constexpr std::size_t kRegionCount = static_cast<std::size_t>(ThreatRegion::Count);

// Веса фракций по регионам: чем опаснее регион, тем чаще ЧВК и мутанты.
constexpr std::array<std::array<std::uint8_t, kFactionCount>, kRegionCount> kFactionWeights = {{
    {{4, 1, 2, 0}}, // Safe
    {{4, 2, 3, 1}}, // Frontier
    {{3, 3, 3, 3}}, // Contested
    {{2, 3, 4, 3}}, // Wasteland
}};

// Сценарий по фракции: банды грабят и засаживают, ЧВК штурмует, дроны налетают.
constexpr std::array<std::array<std::uint8_t, kStyleCount>, kFactionCount> kStyleWeights = {{
    {{5, 3, 1}}, // Bandits
    {{5, 2, 0}}, // Drones
    {{6, 2, 0}}, // Mutants
    {{2, 1, 4}}, // Mercenaries
}};

// Цель по фракции: банды идут за добром и жителями, дроны и ЧВК — по турелям.
constexpr std::array<std::array<std::uint8_t, kTargetKindCount>, kFactionCount> kTargetWeights = {{
    {{4, 4, 2}}, // Bandits
    {{3, 1, 5}}, // Drones
    {{1, 6, 1}}, // Mutants
    {{2, 3, 4}}, // Mercenaries
}};

// Базовый размер волны до масштабирования.
constexpr std::array<std::uint16_t, kFactionCount> kBaseUnits = {{6, 4, 5, 10}};

// Роли по фракции: разведка, бойцы, тяжёлые, поддержка. Чем выше масштаб, тем
// больше доля тяжёлых и меньше доля разведки (см. wave_composition).
using FactionRoleWeights = std::array<std::uint8_t, kThreatUnitRoleCount>;
constexpr std::array<FactionRoleWeights, kFactionCount> kRoleWeights = {{
    {{3, 5, 1, 1}}, // Bandits
    {{4, 4, 1, 1}}, // Drones
    {{2, 6, 1, 1}}, // Mutants
    {{1, 4, 3, 2}}, // Mercenaries
}};

// Подготовка до выхода на цель: осада разворачивается дольше налёта.
constexpr std::array<std::uint32_t, kStyleCount> kPrepSeconds = {{15, 20, 45}};

// Насколько регион добавляет к масштабу.
constexpr std::array<std::uint16_t, kRegionCount> kRegionBonus = {{0, 1, 3, 5}};

std::uint64_t mix_seed(std::uint64_t seed) noexcept {
  std::uint64_t z = seed + 0x9E3779B97F4A7C15ull;
  z = (z ^ (z >> 30u)) * 0xBF58476D1CE4E5B9ull;
  z = (z ^ (z >> 27u)) * 0x94D049BB133111EBull;
  return z ^ (z >> 31u);
}

int clamp_int(int value, int lo, int hi) noexcept {
  if (hi < lo) {
    hi = lo;
  }
  if (value < lo) {
    return lo;
  }
  if (value > hi) {
    return hi;
  }
  return value;
}

std::int16_t to_coord(int value) noexcept {
  return static_cast<std::int16_t>(clamp_int(value, -32768, 32767));
}

Tick seconds_to_ticks(std::uint32_t seconds) noexcept {
  return static_cast<Tick>(seconds) * static_cast<Tick>(kThreatTicksPerSecond);
}

std::size_t region_index(ThreatRegion region) noexcept {
  const auto index = static_cast<std::size_t>(region);
  return index < kRegionCount ? index : 0;
}

std::size_t faction_index(ThreatFaction faction) noexcept {
  const auto index = static_cast<std::size_t>(faction);
  return index < kFactionCount ? index : 0;
}

} // namespace

ThreatSystem::ThreatSystem() noexcept {
  set_seed(1);
  configure(ThreatConfig{});
}

void ThreatSystem::set_seed(std::uint64_t seed) noexcept {
  rng_.state = mix_seed(seed);
}

void ThreatSystem::configure(const ThreatConfig& config) noexcept {
  config_ = config;
  if (config_.min_cooldown_s == 0) {
    config_.min_cooldown_s = 1;
  }
  if (config_.base_cooldown_s < config_.min_cooldown_s) {
    config_.base_cooldown_s = config_.min_cooldown_s;
  }
  if (config_.lifetime_s == 0) {
    config_.lifetime_s = 1;
  }
  if (config_.warning_s < kMinRaidWarningS) {
    config_.warning_s = kMinRaidWarningS;
  }
}

void ThreatSystem::set_inputs(const ThreatInputs& inputs) noexcept {
  inputs_ = inputs;
  if (!(inputs_.wealth > 0.0f)) { // also rejects NaN
    inputs_.wealth = 0.0f;
  }
  if (!(inputs_.population > 0.0f)) { // also rejects NaN
    inputs_.population = 0.0f;
  }
  if (!(inputs_.notoriety > 0.0f)) {
    inputs_.notoriety = 0.0f;
  }
  if (inputs_.notoriety > 100.0f) {
    inputs_.notoriety = 100.0f;
  }
  if (static_cast<std::size_t>(inputs_.region) >= kRegionCount) {
    inputs_.region = ThreatRegion::Safe;
  }
}

void ThreatSystem::set_bounds(Vec3i min, Vec3i max) noexcept {
  bounds_min_ = Vec3i{std::min(min.x, max.x), std::min(min.y, max.y), std::min(min.z, max.z)};
  bounds_max_ = Vec3i{std::max(min.x, max.x), std::max(min.y, max.y), std::max(min.z, max.z)};
}

bool ThreatSystem::add_target(RaidTargetKind kind, Vec3i pos) {
  if (targets_.size() >= kMaxRaidTargets) {
    return false;
  }
  targets_.push_back(RaidTarget{kind, pos});
  return true;
}

void ThreatSystem::set_targets(const std::vector<std::pair<RaidTargetKind, Vec3i>>& targets) {
  targets_.clear();
  const std::size_t limit = std::min(targets.size(), kMaxRaidTargets);
  targets_.reserve(limit);
  for (std::size_t i = 0; i < limit; ++i) {
    targets_.push_back(RaidTarget{targets[i].first, targets[i].second});
  }
}

void ThreatSystem::clear_targets() noexcept {
  targets_.clear();
}

std::uint16_t ThreatSystem::threat_tier(const ThreatInputs& inputs) noexcept {
  const float wealth = inputs.wealth > 0.0f ? inputs.wealth : 0.0f;
  const float population = inputs.population > 0.0f ? inputs.population : 0.0f;
  const float notoriety = inputs.notoriety > 0.0f ? std::min(inputs.notoriety, 100.0f) : 0.0f;

  const int wealth_tier = clamp_int(static_cast<int>(wealth / 500.0f), 0, 12);
  const int population_tier = clamp_int(static_cast<int>(population / 25.0f), 0, 10);
  const int notoriety_tier = clamp_int(static_cast<int>(notoriety / 10.0f), 0, 10);
  const int region_tier = static_cast<int>(kRegionBonus[region_index(inputs.region)]);
  return static_cast<std::uint16_t>(wealth_tier + population_tier + notoriety_tier + region_tier);
}

ThreatComposition ThreatSystem::wave_composition(ThreatFaction faction, std::uint16_t units,
                                                 std::uint16_t tier) noexcept {
  ThreatComposition composition{};
  if (units == 0) {
    return composition;
  }

  const std::size_t index = faction_index(faction);
  std::array<int, kThreatUnitRoleCount> weights{};
  for (std::size_t role = 0; role < kThreatUnitRoleCount; ++role) {
    weights[role] = static_cast<int>(kRoleWeights[index][role]);
  }

  // Масштаб сдвигает состав к тяжёлым: сильный рейд выставляет больше
  // бронированных бойцов и меньше разведки. Сдвиг ограничен, чтобы базовые
  // пропорции фракции оставались узнаваемыми.
  const int shift = clamp_int(static_cast<int>(tier) / 5, 0, 4);
  weights[static_cast<std::size_t>(ThreatUnitRole::Heavy)] += shift;
  const std::size_t scout = static_cast<std::size_t>(ThreatUnitRole::Scout);
  weights[scout] = std::max(1, weights[scout] - shift);

  int total_weight = 0;
  for (int weight : weights) {
    total_weight += weight;
  }
  if (total_weight <= 0) {
    composition[static_cast<std::size_t>(ThreatUnitRole::Grunt)] = units;
    return composition;
  }

  int assigned = 0;
  for (std::size_t role = 0; role < kThreatUnitRoleCount; ++role) {
    const int role_units = static_cast<int>(units) * weights[role] / total_weight;
    composition[role] = static_cast<std::uint16_t>(role_units);
    assigned += role_units;
  }

  // Остаток от целочисленного деления раздаём детерминированно, начиная с
  // бойцов и далее по кругу ролей. Сумма всегда равна units.
  int remainder = static_cast<int>(units) - assigned;
  std::size_t role = static_cast<std::size_t>(ThreatUnitRole::Grunt);
  while (remainder > 0) {
    ++composition[role];
    --remainder;
    role = (role + 1) % kThreatUnitRoleCount;
  }
  return composition;
}

std::size_t ThreatSystem::pick_weighted(const std::uint8_t* weights, std::size_t count) {
  int total = 0;
  for (std::size_t i = 0; i < count; ++i) {
    total += static_cast<int>(weights[i]);
  }
  if (total <= 0) {
    return 0;
  }
  int roll = rng_.range(0, total - 1);
  for (std::size_t i = 0; i < count; ++i) {
    roll -= static_cast<int>(weights[i]);
    if (roll < 0) {
      return i;
    }
  }
  return count - 1;
}

Vec3i ThreatSystem::pick_objective(RaidTargetKind kind) {
  std::size_t matches = 0;
  for (const RaidTarget& target : targets_) {
    if (target.kind == kind) {
      ++matches;
    }
  }

  if (matches == 0) {
    // Цели нужного типа нет: волна всё равно придёт, но на любую цель.
    const int index = rng_.range(0, static_cast<int>(targets_.size()) - 1);
    return targets_[static_cast<std::size_t>(index)].pos;
  }

  int pick = rng_.range(0, static_cast<int>(matches) - 1);
  for (const RaidTarget& target : targets_) {
    if (target.kind != kind) {
      continue;
    }
    if (pick == 0) {
      return target.pos;
    }
    --pick;
  }
  return targets_.front().pos;
}

Vec3i ThreatSystem::edge_origin(Vec3i objective) {
  const int edge = rng_.range(0, 3);
  int x = rng_.range(bounds_min_.x, bounds_max_.x);
  int y = rng_.range(bounds_min_.y, bounds_max_.y);
  const int z = clamp_int(objective.z, bounds_min_.z, bounds_max_.z);

  switch (edge) {
  case 0:
    x = bounds_min_.x;
    break;
  case 1:
    x = bounds_max_.x;
    break;
  case 2:
    y = bounds_min_.y;
    break;
  default:
    y = bounds_max_.y;
    break;
  }

  return Vec3i{to_coord(clamp_int(x, bounds_min_.x, bounds_max_.x)),
               to_coord(clamp_int(y, bounds_min_.y, bounds_max_.y)), to_coord(z)};
}

bool ThreatSystem::plan_raid(RaidPlan& out) {
  if (targets_.empty()) {
    return false;
  }

  const auto& faction_weights = kFactionWeights[region_index(inputs_.region)];
  const std::size_t faction = pick_weighted(faction_weights.data(), kFactionCount);
  const std::size_t style = pick_weighted(kStyleWeights[faction].data(), kStyleCount);
  const std::size_t kind = pick_weighted(kTargetWeights[faction].data(), kTargetKindCount);

  const auto target_kind = static_cast<RaidTargetKind>(kind);
  const Vec3i objective = pick_objective(target_kind);

  const std::uint16_t tier = threat_tier(inputs_);
  const int jitter = rng_.range(-1, 1);
  const int tier_units = static_cast<int>(tier) / 2;
  const int raw_units = static_cast<int>(kBaseUnits[faction]) + tier_units + jitter;
  const int units = clamp_int(raw_units, 1, static_cast<int>(kMaxUnitsPerWave));

  const std::uint32_t base_cooldown = config_.base_cooldown_s;
  const std::uint32_t pressure_discount = static_cast<std::uint32_t>(tier) / 4U;
  const std::uint32_t discounted =
      base_cooldown > pressure_discount ? base_cooldown - pressure_discount : 0;
  const std::uint32_t cooldown = std::max(config_.min_cooldown_s, discounted);

  out.faction = static_cast<ThreatFaction>(faction);
  out.style = static_cast<RaidStyle>(style);
  out.target_kind = target_kind;
  out.origin = edge_origin(objective);
  out.objective = objective;
  out.units = static_cast<std::uint16_t>(units);
  out.composition = wave_composition(static_cast<ThreatFaction>(faction), out.units, tier);
  out.tier = tier;
  out.cooldown_s = cooldown;
  out.warning_s = config_.warning_s;
  // Предупреждение не короче настроенного минимума: даже налёт даёт игроку
  // время увидеть угрозу до выхода на цель.
  out.prep_s = std::max(kPrepSeconds[style], config_.warning_s);
  out.lifetime_s = config_.lifetime_s;
  return true;
}

std::size_t ThreatSystem::free_slot() const noexcept {
  for (std::size_t i = 0; i < waves_.size(); ++i) {
    if (!waves_[i].active) {
      return i;
    }
  }
  return waves_.size();
}

ThreatWaveId ThreatSystem::spawn(const RaidPlan& plan) noexcept {
  if (live_units_ >= kMaxLiveUnits) {
    return kInvalidThreatWave;
  }
  const std::size_t slot = free_slot();
  if (slot >= waves_.size()) {
    return kInvalidThreatWave;
  }

  const std::uint32_t remaining = kMaxLiveUnits - live_units_;
  std::uint16_t units = plan.units;
  if (units > remaining) {
    units = static_cast<std::uint16_t>(remaining);
  }
  if (units == 0) {
    return kInvalidThreatWave;
  }

  const Tick now = current_base_tick();
  ThreatWave wave{};
  wave.active = true;
  wave.id = next_id_;
  ++next_id_;
  if (next_id_ == kInvalidThreatWave) {
    next_id_ = 1;
  }
  wave.faction = plan.faction;
  wave.style = plan.style;
  wave.target_kind = plan.target_kind;
  wave.origin = plan.origin;
  wave.objective = plan.objective;
  wave.units = units;
  // Если ёмкость урезала волну, состав пересчитывается под фактическое число
  // юнитов; иначе берём состав плана (сумма ролей == units).
  if (plan.units == units && composition_units(plan.composition) == units) {
    wave.composition = plan.composition;
  } else {
    wave.composition = wave_composition(plan.faction, units, plan.tier);
  }
  wave.spawn_tick = now;
  wave.arrive_tick = now + seconds_to_ticks(plan.prep_s);
  wave.expire_tick = wave.arrive_tick + seconds_to_ticks(plan.lifetime_s);

  waves_[slot] = wave;
  live_units_ += units;
  ++spawned_total_;
  // Появление волны сразу доступно как предупреждение: атака начнётся только
  // на arrive_tick.
  ++warned_total_;
  next_wave_tick_ = now + seconds_to_ticks(plan.cooldown_s);
  return wave.id;
}

bool ThreatSystem::resolve_wave(ThreatWaveId id) noexcept {
  if (id == kInvalidThreatWave) {
    return false;
  }
  for (ThreatWave& wave : waves_) {
    if (!wave.active || wave.id != id) {
      continue;
    }
    live_units_ = wave.units > live_units_ ? 0 : live_units_ - wave.units;
    wave.active = false;
    ++resolved_total_;
    return true;
  }
  return false;
}

void ThreatSystem::expire_waves(Tick now) noexcept {
  for (ThreatWave& wave : waves_) {
    if (!wave.active || now < wave.expire_tick) {
      continue;
    }
    live_units_ = wave.units > live_units_ ? 0 : live_units_ - wave.units;
    wave.active = false;
    ++expired_total_;
  }
}

void ThreatSystem::tick() noexcept {
  ++tick_;
  const Tick now = current_base_tick();
  expire_waves(now);

  if (now < next_wave_tick_ || live_units_ >= kMaxLiveUnits) {
    return;
  }

  RaidPlan plan{};
  if (!plan_raid(plan)) {
    return;
  }
  spawn(plan);
}

bool ThreatSystem::next_warning(RaidWarning& out) const noexcept {
  const Tick now = current_base_tick();
  const ThreatWave* best = nullptr;
  for (const ThreatWave& wave : waves_) {
    if (!wave.active || now < wave.spawn_tick || now >= wave.arrive_tick) {
      continue;
    }
    if (best == nullptr || wave.arrive_tick < best->arrive_tick ||
        (wave.arrive_tick == best->arrive_tick && wave.id < best->id)) {
      best = &wave;
    }
  }

  if (best == nullptr) {
    out = RaidWarning{};
    return false;
  }

  out.active = true;
  out.wave_id = best->id;
  out.faction = best->faction;
  out.style = best->style;
  out.target_kind = best->target_kind;
  out.origin = best->origin;
  out.objective = best->objective;
  out.units = best->units;
  out.spotted_tick = best->spawn_tick;
  out.attack_tick = best->arrive_tick;
  return true;
}

bool ThreatSystem::warning_active() const noexcept {
  RaidWarning warning{};
  return next_warning(warning);
}

std::size_t ThreatSystem::wave_count() const noexcept {
  std::size_t count = 0;
  for (const ThreatWave& wave : waves_) {
    if (wave.active) {
      ++count;
    }
  }
  return count;
}

const ThreatWave* ThreatSystem::find_wave(ThreatWaveId id) const noexcept {
  if (id == kInvalidThreatWave) {
    return nullptr;
  }
  for (const ThreatWave& wave : waves_) {
    if (wave.active && wave.id == id) {
      return &wave;
    }
  }
  return nullptr;
}

Tick ThreatSystem::current_base_tick() const noexcept {
  return tick_ * static_cast<Tick>(kThreatTicksPerSecond);
}

} // namespace nd
