// src/combat/hostile_ai/facility_ai.cpp — враждебный ИИ старого объекта
// (M9-HOSTILE-AI-01).
//
// Зона: src/combat/hostile_ai/** (AGENTS.md §2). Поведение и контракты
// описаны в facility_ai.hpp; здесь только реализация. tick() — горячий путь:
// фиксированные массивы, без аллокаций, без глобального состояния.

#include "facility_ai.hpp"

#include <array>
#include <cstddef>
#include <cstdint>

namespace nd {
namespace {

// Приоритет цели: вид доминирует, затем угроза, затем расстояние. Масштабы
// подобраны так, чтобы int32 не переполнялся (макс. 400 * 1e6 + 255 * 1e3).
constexpr std::int32_t kThreatKindScale = 1'000'000;
constexpr std::int32_t kThreatScale = 1'000;
constexpr std::int32_t kMaxPriorityDistance = 200'000;

// Веса видов целей по индексу FacilityTargetKind.
constexpr std::array<std::int32_t, kFacilityTargetKindCount> kThreatWeights = {
    {100, 200, 300, 400}};

// Потребление устройств по умолчанию, Вт.
constexpr std::array<float, kFacilityDeviceKindCount> kDefaultDemand = {
    {25.0f, 120.0f, 100.0f, 40.0f}};

// Радиус слияния отчётов движения без entity, тайлы.
constexpr float kMotionMergeTiles = 4.0f;

std::int32_t tile_distance(Vec3i a, Vec3i b) noexcept {
  int dx = static_cast<int>(a.x) - static_cast<int>(b.x);
  int dy = static_cast<int>(a.y) - static_cast<int>(b.y);
  int dz = static_cast<int>(a.z) - static_cast<int>(b.z);
  if (dx < 0) {
    dx = -dx;
  }
  if (dy < 0) {
    dy = -dy;
  }
  if (dz < 0) {
    dz = -dz;
  }
  const int sum = dx + dy + dz;
  return sum > kMaxPriorityDistance ? kMaxPriorityDistance : sum;
}

} // namespace

void FacilityAI::configure(const FacilityConfig& config) noexcept {
  config_ = config;
  // Нулевая память/миссия сделала бы цель/дрон мгновенно исчезающими;
  // ноль кулдауна допустим (действие каждый тик).
  if (config_.target_memory_ticks == 0) {
    config_.target_memory_ticks = 1;
  }
  if (config_.drone_mission_ticks == 0) {
    config_.drone_mission_ticks = 1;
  }
  if (!(config_.turret_range_tiles >= 0.0f)) { // also rejects NaN
    config_.turret_range_tiles = 0.0f;
  }
}

// --- питание и узлы --------------------------------------------------------

void FacilityAI::attach_power(PowerGrid grid) noexcept {
  grid_ = grid;
  has_grid_ = true;
}

void FacilityAI::detach_power() noexcept {
  grid_ = PowerGrid{};
  has_grid_ = false;
}

void FacilityAI::set_power(bool on) noexcept {
  power_switch_ = on;
}

bool FacilityAI::set_node_online(EntityId node, bool online) noexcept {
  if (node == kNoEntity) {
    return true;
  }
  for (NodeState& state : nodes_) {
    if (state.used && state.entity == node) {
      state.online = online;
      return true;
    }
  }
  if (online) {
    // Незарегистрированный узел и так online; запись не нужна.
    return true;
  }
  const std::size_t slot = free_node_slot();
  if (slot >= nodes_.size()) {
    return false;
  }
  nodes_[slot] = NodeState{node, false, true};
  return true;
}

bool FacilityAI::node_online(EntityId node) const noexcept {
  if (node == kNoEntity) {
    return true;
  }
  for (const NodeState& state : nodes_) {
    if (state.used && state.entity == node) {
      return state.online;
    }
  }
  return true;
}

void FacilityAI::set_core(EntityId node, Vec3i pos, float demand_w) noexcept {
  core_node_ = node;
  core_pos_ = pos;
  core_demand_w_ = demand_w >= 0.0f ? demand_w : 0.0f; // NaN => 0
}

// --- внешние сигналы -------------------------------------------------------

void FacilityAI::attach_signals(SignalNetwork network) {
  signals_ = network;
  has_signals_ = true;
  signal_alert_ = signals_.intern("facility.alert");
  signal_lockdown_ = signals_.intern("facility.lockdown");
  signal_power_ = signals_.intern("facility.power");
  signal_power_cut_ = signals_.intern("facility.power_cut");
}

void FacilityAI::detach_signals() noexcept {
  signals_ = SignalNetwork{};
  has_signals_ = false;
  signal_alert_ = kNoFacilitySignal;
  signal_lockdown_ = kNoFacilitySignal;
  signal_power_ = kNoFacilitySignal;
  signal_power_cut_ = kNoFacilitySignal;
}

// --- устройства ------------------------------------------------------------

float FacilityAI::default_demand(FacilityDeviceKind kind) noexcept {
  const auto index = static_cast<std::size_t>(kind);
  return index < kFacilityDeviceKindCount ? kDefaultDemand[index] : 0.0f;
}

bool FacilityAI::add_device(FacilityDeviceKind kind, EntityId entity, Vec3i pos, EntityId node,
                            float demand_w) noexcept {
  if (static_cast<std::size_t>(kind) >= kFacilityDeviceKindCount) {
    return false;
  }
  const std::size_t slot = free_device_slot();
  if (slot >= devices_.size()) {
    return false;
  }

  FacilityDevice device{};
  device.kind = kind;
  device.entity = entity;
  device.pos = pos;
  device.node = node;
  device.demand_w = demand_w >= 0.0f ? demand_w : default_demand(kind); // NaN => default
  device.installed = true;
  devices_[slot] = device;
  return true;
}

void FacilityAI::clear_devices() noexcept {
  for (FacilityDevice& device : devices_) {
    device = FacilityDevice{};
  }
}

std::size_t FacilityAI::device_count() const noexcept {
  std::size_t count = 0;
  for (const FacilityDevice& device : devices_) {
    if (device.installed) {
      ++count;
    }
  }
  return count;
}

const FacilityDevice* FacilityAI::device_at(std::size_t index) const noexcept {
  std::size_t nth = 0;
  for (const FacilityDevice& device : devices_) {
    if (!device.installed) {
      continue;
    }
    if (nth == index) {
      return &device;
    }
    ++nth;
  }
  return nullptr;
}

const FacilityDevice* FacilityAI::find_device(EntityId entity) const noexcept {
  for (const FacilityDevice& device : devices_) {
    if (device.installed && device.entity == entity) {
      return &device;
    }
  }
  return nullptr;
}

// --- сенсоры ---------------------------------------------------------------

bool FacilityAI::report_target(EntityId entity, Vec3i pos, FacilityTargetKind kind,
                               std::uint8_t threat, bool confirmed) noexcept {
  if (static_cast<std::size_t>(kind) >= kFacilityTargetKindCount) {
    kind = FacilityTargetKind::Intruder;
  }

  FacilityTarget* slot = nullptr;
  if (entity != kNoEntity) {
    for (FacilityTarget& target : targets_) {
      if (target.active && target.entity == entity) {
        slot = &target;
        break;
      }
    }
  } else {
    // Безымянные отчёты одного вида в пределах радиуса — один контакт, иначе
    // повторный сенсор забил бы все слоты.
    for (FacilityTarget& target : targets_) {
      if (target.active && target.entity == kNoEntity && target.kind == kind &&
          within_tiles(target.pos, pos, kMotionMergeTiles)) {
        slot = &target;
        break;
      }
    }
  }

  if (slot == nullptr) {
    const std::size_t index = free_target_slot();
    if (index >= targets_.size()) {
      return false;
    }
    slot = &targets_[index];
    *slot = FacilityTarget{};
    slot->active = true;
    slot->entity = entity;
  }

  slot->kind = kind;
  slot->pos = pos;
  slot->threat = threat;
  slot->last_seen = tick_;
  slot->confirmed = slot->confirmed || confirmed;
  last_target_tick_ = tick_;
  return true;
}

bool FacilityAI::report_motion(Vec3i pos, EntityId entity) noexcept {
  return report_target(entity, pos, FacilityTargetKind::Intruder, 1, false);
}

bool FacilityAI::report_hack(EntityId entity, Vec3i pos) noexcept {
  return report_target(entity, pos, FacilityTargetKind::Hacker, 10, true);
}

void FacilityAI::clear_targets() noexcept {
  for (FacilityTarget& target : targets_) {
    target = FacilityTarget{};
  }
  last_target_tick_ = tick_;
}

std::size_t FacilityAI::target_count() const noexcept {
  std::size_t count = 0;
  for (const FacilityTarget& target : targets_) {
    if (target.active) {
      ++count;
    }
  }
  return count;
}

const FacilityTarget* FacilityAI::target_at(std::size_t index) const noexcept {
  std::size_t nth = 0;
  for (const FacilityTarget& target : targets_) {
    if (!target.active) {
      continue;
    }
    if (nth == index) {
      return &target;
    }
    ++nth;
  }
  return nullptr;
}

// --- решение ---------------------------------------------------------------

std::int32_t FacilityAI::target_priority(const FacilityTarget& target, Vec3i from) noexcept {
  if (!target.active) {
    return 0;
  }
  const auto index = static_cast<std::size_t>(target.kind);
  const std::int32_t weight = index < kFacilityTargetKindCount ? kThreatWeights[index] : 0;
  const std::int32_t threat = static_cast<std::int32_t>(target.threat);
  return weight * kThreatKindScale + threat * kThreatScale - tile_distance(from, target.pos);
}

const FacilityTarget* FacilityAI::best_target() const noexcept {
  const FacilityTarget* best = nullptr;
  std::int32_t best_score = 0;
  for (const FacilityTarget& target : targets_) {
    if (!target.active) {
      continue;
    }
    const std::int32_t score = target_priority(target, core_pos_);
    if (best == nullptr || score > best_score) {
      best = &target;
      best_score = score;
    }
  }
  return best;
}

const FacilityTarget* FacilityAI::best_target_in_range(Vec3i from) const noexcept {
  const FacilityTarget* best = nullptr;
  std::int32_t best_score = 0;
  for (const FacilityTarget& target : targets_) {
    if (!target.active || !in_range(from, target.pos)) {
      continue;
    }
    const std::int32_t score = target_priority(target, from);
    if (best == nullptr || score > best_score) {
      best = &target;
      best_score = score;
    }
  }
  return best;
}

bool FacilityAI::in_range(Vec3i from, Vec3i to) const noexcept {
  return within_tiles(from, to, config_.turret_range_tiles);
}

// --- тик -------------------------------------------------------------------

void FacilityAI::tick() noexcept {
  ++tick_;
  expire_targets();

  const bool signal_cut = has_signals_ && signals_.get_signal(signal_power_cut_) != 0;
  const bool power_ok = !signal_cut && core_powered();
  powered_ = power_ok;

  if (!power_ok) {
    disabled_ = true;
    enter_state(FacilityState::Idle);
    shutdown_devices();
    publish_signals(false);
    return;
  }

  if (disabled_) {
    disabled_ = false;
    enter_state(FacilityState::Idle);
  }

  update_state();
  update_devices();
  publish_signals(true);
}

// --- внутренняя логика -----------------------------------------------------

bool FacilityAI::core_powered() const noexcept {
  if (!power_switch_) {
    return false;
  }
  if (!node_online(core_node_)) {
    return false;
  }
  if (has_grid_ && !(grid_.available_at(core_pos_) >= core_demand_w_)) {
    return false;
  }
  return true;
}

bool FacilityAI::device_powered(const FacilityDevice& device) const noexcept {
  if (!power_switch_) {
    return false;
  }
  if (!node_online(device.node)) {
    return false;
  }
  if (has_grid_ && !(grid_.available_at(device.pos) >= device.demand_w)) {
    return false;
  }
  return true;
}

void FacilityAI::enter_state(FacilityState next) noexcept {
  if (state_ == next) {
    return;
  }
  state_ = next;
  state_since_tick_ = tick_;
}

void FacilityAI::expire_targets() noexcept {
  for (FacilityTarget& target : targets_) {
    if (!target.active) {
      continue;
    }
    const Tick age = tick_ >= target.last_seen ? tick_ - target.last_seen : 0;
    if (age > config_.target_memory_ticks) {
      target.active = false;
    }
  }
}

void FacilityAI::update_state() noexcept {
  bool any = false;
  bool confirmed = false;
  bool hacker = false;
  for (const FacilityTarget& target : targets_) {
    if (!target.active) {
      continue;
    }
    any = true;
    confirmed = confirmed || target.confirmed;
    hacker = hacker || (target.confirmed && target.kind == FacilityTargetKind::Hacker);
  }

  FacilityState desired = state_;
  if (hacker) {
    desired = FacilityState::Lockdown;
  } else if (confirmed) {
    desired = FacilityState::Defense;
  } else if (any) {
    if (state_ != FacilityState::Alert) {
      desired = FacilityState::Alert;
    } else if (tick_ - state_since_tick_ >= config_.alert_confirm_ticks) {
      // Тревога подтверждена: сенсоры продолжают видеть контакт.
      for (FacilityTarget& target : targets_) {
        if (target.active) {
          target.confirmed = true;
        }
      }
      desired = FacilityState::Defense;
    } else {
      desired = FacilityState::Alert;
    }
  } else if (state_ != FacilityState::Idle &&
             tick_ - last_target_tick_ >= config_.calm_down_ticks) {
    desired = FacilityState::Idle;
  }

  enter_state(desired);
}

void FacilityAI::update_devices() noexcept {
  const bool alerted = facility_alerted(state_);
  const bool engaged = facility_engaged(state_);

  for (FacilityDevice& device : devices_) {
    if (!device.installed) {
      continue;
    }
    const bool powered = device_powered(device);
    device.powered = powered;

    switch (device.kind) {
    case FacilityDeviceKind::Door:
      // Двери запираются на тревоге; при потере питания — fail-safe unlock.
      device.active = powered && alerted;
      device.locked = powered && alerted;
      device.target = kNoEntity;
      break;

    case FacilityDeviceKind::Turret:
      device.active = powered && alerted;
      if (device.cooldown > 0) {
        --device.cooldown;
      }
      if (device.active) {
        const FacilityTarget* target = best_target_in_range(device.pos);
        device.target = target != nullptr ? target->entity : kNoEntity;
        if (target != nullptr && engaged && device.cooldown == 0) {
          ++device.actions;
          device.last_action_tick = tick_;
          device.cooldown = config_.turret_cooldown_ticks;
        }
      } else {
        device.target = kNoEntity;
      }
      break;

    case FacilityDeviceKind::Drone:
      if (device.mission > 0) {
        --device.mission;
        if (device.mission == 0) {
          device.active = false;
        }
      }
      if (device.cooldown > 0) {
        --device.cooldown;
      }
      if (powered && engaged && !device.active && device.cooldown == 0) {
        device.active = true;
        device.mission = config_.drone_mission_ticks;
        device.cooldown = config_.drone_cooldown_ticks;
        ++device.actions;
        device.last_action_tick = tick_;
        const FacilityTarget* target = best_target();
        device.target = target != nullptr ? target->entity : kNoEntity;
      } else if (!device.active) {
        device.target = kNoEntity;
      }
      break;

    case FacilityDeviceKind::Siren:
      device.active = powered && alerted;
      if (device.cooldown > 0) {
        --device.cooldown;
      }
      if (device.active && device.cooldown == 0) {
        ++device.actions;
        device.last_action_tick = tick_;
        device.cooldown = config_.siren_pulse_ticks;
      }
      if (!device.active) {
        device.cooldown = 0;
      }
      break;

    case FacilityDeviceKind::Count:
      // Не устанавливается; защита от некорректного значения.
      device.active = false;
      device.locked = false;
      device.target = kNoEntity;
      break;
    }
  }
}

void FacilityAI::shutdown_devices() noexcept {
  for (FacilityDevice& device : devices_) {
    if (!device.installed) {
      continue;
    }
    device.powered = false;
    device.active = false;
    device.locked = false;
    device.target = kNoEntity;
    device.cooldown = 0;
    device.mission = 0;
  }
}

void FacilityAI::publish_signals(bool power_ok) noexcept {
  if (!has_signals_) {
    return;
  }
  signals_.set_signal(signal_alert_, facility_alerted(state_) ? 1 : 0);
  signals_.set_signal(signal_lockdown_, state_ == FacilityState::Lockdown ? 1 : 0);
  signals_.set_signal(signal_power_, power_ok ? 1 : 0);
}

// --- слоты и геометрия -----------------------------------------------------

std::size_t FacilityAI::free_device_slot() const noexcept {
  for (std::size_t i = 0; i < devices_.size(); ++i) {
    if (!devices_[i].installed) {
      return i;
    }
  }
  return devices_.size();
}

std::size_t FacilityAI::free_target_slot() const noexcept {
  for (std::size_t i = 0; i < targets_.size(); ++i) {
    if (!targets_[i].active) {
      return i;
    }
  }
  return targets_.size();
}

std::size_t FacilityAI::free_node_slot() const noexcept {
  for (std::size_t i = 0; i < nodes_.size(); ++i) {
    if (!nodes_[i].used) {
      return i;
    }
  }
  return nodes_.size();
}

bool FacilityAI::within_tiles(Vec3i a, Vec3i b, float radius) noexcept {
  const float dx = static_cast<float>(a.x) - static_cast<float>(b.x);
  const float dy = static_cast<float>(a.y) - static_cast<float>(b.y);
  const float dz = static_cast<float>(a.z) - static_cast<float>(b.z);
  return dx * dx + dy * dy + dz * dz <= radius * radius;
}

} // namespace nd
