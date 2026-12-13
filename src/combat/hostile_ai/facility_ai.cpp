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

// Границы множителя попадания из docs/SPEC.md §12.2.
constexpr float kMinHitFactor = 0.02f;
constexpr float kMaxHitFactor = 0.98f;

// Детерминированный отпечаток (FNV-1a, 64 бита). Без RNG и хеш-таблиц.
constexpr std::uint64_t kDigestOffset = 1469598103934665603ull;
constexpr std::uint64_t kDigestPrime = 1099511628211ull;

void digest_mix(std::uint64_t& hash, std::uint64_t value) noexcept {
  hash ^= value;
  hash *= kDigestPrime;
}

std::uint64_t digest_pos(Vec3i pos) noexcept {
  const std::uint64_t x = static_cast<std::uint64_t>(static_cast<std::uint16_t>(pos.x));
  const std::uint64_t y = static_cast<std::uint64_t>(static_cast<std::uint16_t>(pos.y));
  const std::uint64_t z = static_cast<std::uint64_t>(static_cast<std::uint16_t>(pos.z));
  return (x << 32U) ^ (y << 16U) ^ z;
}

std::uint64_t digest_entity(EntityId entity) noexcept {
  return static_cast<std::uint64_t>(static_cast<std::uint32_t>(entity));
}

// Укрытие квантуется в тысячные: float-сравнения в digest не нужны.
std::uint64_t digest_cover(float protection) noexcept {
  if (!(protection > 0.0f)) {
    return 0;
  }
  if (protection > 1.0f) {
    protection = 1.0f;
  }
  return static_cast<std::uint64_t>(protection * 1000.0f + 0.5f);
}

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
  if (!(config_.cover_radius_tiles >= 0.0f)) { // NaN => 0 (укрытие только в своей клетке)
    config_.cover_radius_tiles = 0.0f;
  }
  // retreat_loss_limit == 0 допустим: первая же потеря уводит объект в
  // отступление. retreat_hold_ticks == 0 допустим: объект возвращается сразу
  // после тика, на котором отступление началось.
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
  signal_retreat_ = signals_.intern("facility.retreat");
}

void FacilityAI::detach_signals() noexcept {
  signals_ = SignalNetwork{};
  has_signals_ = false;
  signal_alert_ = kNoFacilitySignal;
  signal_lockdown_ = kNoFacilitySignal;
  signal_power_ = kNoFacilitySignal;
  signal_power_cut_ = kNoFacilitySignal;
  signal_retreat_ = kNoFacilitySignal;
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

bool FacilityAI::report_device_lost(EntityId entity) noexcept {
  for (FacilityDevice& device : devices_) {
    if (!device.installed || device.entity != entity) {
      continue;
    }
    device = FacilityDevice{}; // installed = false: слот свободен
    if (losses_ < 255) {
      ++losses_;
    }
    if (state_ != FacilityState::Retreat && losses_ >= config_.retreat_loss_limit) {
      // Порог потерь: гарнизон отходит, фокус сбрасывается — бой закончен.
      enter_state(FacilityState::Retreat);
      manual_focus_ = false;
      focus_target_ = kNoEntity;
      last_focus_tick_ = 0;
    }
    return true;
  }
  return false;
}

// --- укрытия ---------------------------------------------------------------

bool FacilityAI::add_cover_point(Vec3i pos, float protection) noexcept {
  const std::size_t slot = free_cover_slot();
  if (slot >= cover_points_.size()) {
    return false;
  }
  FacilityCoverPoint point{};
  point.pos = pos;
  point.protection = protection >= 0.0f ? protection : 0.0f; // NaN => 0
  if (point.protection > 1.0f) {
    point.protection = 1.0f;
  }
  point.registered = true;
  cover_points_[slot] = point;
  return true;
}

void FacilityAI::clear_cover_points() noexcept {
  for (FacilityCoverPoint& point : cover_points_) {
    point = FacilityCoverPoint{};
  }
}

std::size_t FacilityAI::cover_point_count() const noexcept {
  std::size_t count = 0;
  for (const FacilityCoverPoint& point : cover_points_) {
    if (point.registered) {
      ++count;
    }
  }
  return count;
}

const FacilityCoverPoint* FacilityAI::cover_point_at(std::size_t index) const noexcept {
  std::size_t nth = 0;
  for (const FacilityCoverPoint& point : cover_points_) {
    if (!point.registered) {
      continue;
    }
    if (nth == index) {
      return &point;
    }
    ++nth;
  }
  return nullptr;
}

float FacilityAI::cover_protection_at(Vec3i pos) const noexcept {
  float best = 0.0f;
  for (const FacilityCoverPoint& point : cover_points_) {
    if (!point.registered) {
      continue;
    }
    if (!within_tiles(point.pos, pos, config_.cover_radius_tiles)) {
      continue;
    }
    // Строгое сравнение: при равной защите побеждает первый слот. Это и есть
    // детерминированное разрешение ничьей.
    if (point.protection > best) {
      best = point.protection;
    }
  }
  return best;
}

float FacilityAI::incoming_hit_factor(EntityId device) const noexcept {
  const FacilityDevice* found = find_device(device);
  if (found == nullptr) {
    return 1.0f;
  }
  float factor = 1.0f - found->cover_protection;
  if (!(factor >= kMinHitFactor)) { // NaN и «слишком хорошо» зажимаются снизу
    return kMinHitFactor;
  }
  if (factor > kMaxHitFactor) {
    return kMaxHitFactor;
  }
  return factor;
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

const FacilityTarget* FacilityAI::find_active_target(EntityId entity) const noexcept {
  if (entity == kNoEntity) {
    return nullptr;
  }
  for (const FacilityTarget& target : targets_) {
    if (target.active && target.entity == entity) {
      return &target;
    }
  }
  return nullptr;
}

const FacilityTarget* FacilityAI::choose_fire_target(Vec3i from) const noexcept {
  if (focus_target_ != kNoEntity) {
    const FacilityTarget* focused = find_active_target(focus_target_);
    if (focused != nullptr && in_range(from, focused->pos)) {
      return focused;
    }
  }
  // Фокус вне дальности конкретного стрелка не должен заставлять его молчать:
  // турель берёт ближайшую доступную цель, пока фокус до неё не достанет.
  return best_target_in_range(from);
}

bool FacilityAI::fire_allowed(const FacilityDevice& device) const noexcept {
  if (order_ == SquadOrder::Cover && !(device.cover_protection > 0.0f)) {
    return false; // приказ «в укрытие»: без укрытия огня нет
  }
  return true;
}

// --- фокус и координация ---------------------------------------------------

bool FacilityAI::set_focus_target(EntityId target) noexcept {
  focus_target_ = target;
  manual_focus_ = target != kNoEntity;
  last_focus_tick_ = 0;
  return true;
}

bool FacilityAI::set_order(SquadOrder order) noexcept {
  order_ = order;
  if (order == SquadOrder::Retreat) {
    if (state_ != FacilityState::Retreat) {
      enter_state(FacilityState::Retreat);
    }
  }
  last_focus_tick_ = 0;
  return true;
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
    if (!manual_focus_) {
      focus_target_ = kNoEntity;
    }
    last_focus_tick_ = 0;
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
  update_focus();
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
  if (state_ == FacilityState::Retreat) {
    if (tick_ - state_since_tick_ < config_.retreat_hold_ticks) {
      return; // держим отступление, пока гарнизон не оторвался
    }
    // Отступление завершено: потери списаны, приказ снят, обычная логика
    // выбирает alert/defense/idle по текущим целям.
    losses_ = 0;
    if (order_ == SquadOrder::Retreat) {
      order_ = SquadOrder::Guard;
    }
  }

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

void FacilityAI::update_focus() noexcept {
  const bool enabled = config_.focus_fire || order_ == SquadOrder::FocusFire;
  if (!facility_engaged(state_) || !enabled) {
    // Вне боя автофокус не держится; ручной переживает тревогу/отступление и
    // проверяется, как только объект снова войдёт в бой.
    if (!manual_focus_) {
      focus_target_ = kNoEntity;
    }
    last_focus_tick_ = 0;
    return;
  }

  if (manual_focus_) {
    if (find_active_target(focus_target_) != nullptr) {
      return;
    }
    manual_focus_ = false; // цель потеряна — дальше автовыбор
  }

  // Пересмотр раз в focus_refresh_ticks: турели не дёргаются между равными
  // целями каждый тик, решение остаётся детерминированным.
  const Tick interval = config_.focus_refresh_ticks == 0 ? 1 : config_.focus_refresh_ticks;
  if (last_focus_tick_ != 0 && tick_ - last_focus_tick_ < interval) {
    return;
  }

  const FacilityTarget* best = best_target();
  focus_target_ = best != nullptr ? best->entity : kNoEntity;
  last_focus_tick_ = tick_;
}

void FacilityAI::update_devices() noexcept {
  const bool alerted = facility_alerted(state_);
  const bool engaged = facility_engaged(state_);
  const bool retreating = facility_retreating(state_);

  for (FacilityDevice& device : devices_) {
    if (!device.installed) {
      continue;
    }
    const bool powered = device_powered(device);
    device.powered = powered;

    // Укрытие привязывается к позиции без перемещения устройства: турель за
    // баррикадой пользуется защитой. Ничья по protection решается слотом.
    float best_cover = 0.0f;
    std::uint8_t best_cover_slot = kNoFacilityCover;
    for (std::size_t i = 0; i < cover_points_.size(); ++i) {
      const FacilityCoverPoint& point = cover_points_[i];
      if (!point.registered) {
        continue;
      }
      if (!within_tiles(point.pos, device.pos, config_.cover_radius_tiles)) {
        continue;
      }
      if (point.protection > best_cover) {
        best_cover = point.protection;
        best_cover_slot = static_cast<std::uint8_t>(i);
      }
    }
    device.cover = best_cover_slot;
    device.cover_protection = best_cover;

    switch (device.kind) {
    case FacilityDeviceKind::Door:
      // Двери запираются на тревоге; при потере питания — fail-safe unlock.
      // В отступлении двери разблокированы: свои уходят.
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
        const FacilityTarget* target = choose_fire_target(device.pos);
        device.target = target != nullptr ? target->entity : kNoEntity;
        if (target != nullptr && engaged && device.cooldown == 0 && fire_allowed(device)) {
          ++device.actions;
          device.last_action_tick = tick_;
          device.cooldown = config_.turret_cooldown_ticks;
        }
      } else {
        device.target = kNoEntity;
      }
      break;

    case FacilityDeviceKind::Drone:
      if (retreating) {
        // Отход: дрон возвращается, миссия прервана.
        device.active = false;
        device.mission = 0;
        device.target = kNoEntity;
        break;
      }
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
        const FacilityTarget* target =
            focus_target_ != kNoEntity ? find_active_target(focus_target_) : nullptr;
        if (target == nullptr) {
          target = best_target();
        }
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
    // Укрытие — свойство позиции, а не питания: не сбрасываем.
  }
}

void FacilityAI::publish_signals(bool power_ok) noexcept {
  if (!has_signals_) {
    return;
  }
  signals_.set_signal(signal_alert_, facility_alerted(state_) ? 1 : 0);
  signals_.set_signal(signal_lockdown_, state_ == FacilityState::Lockdown ? 1 : 0);
  signals_.set_signal(signal_retreat_, facility_retreating(state_) ? 1 : 0);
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

std::size_t FacilityAI::free_cover_slot() const noexcept {
  for (std::size_t i = 0; i < cover_points_.size(); ++i) {
    if (!cover_points_[i].registered) {
      return i;
    }
  }
  return cover_points_.size();
}

bool FacilityAI::within_tiles(Vec3i a, Vec3i b, float radius) noexcept {
  const float dx = static_cast<float>(a.x) - static_cast<float>(b.x);
  const float dy = static_cast<float>(a.y) - static_cast<float>(b.y);
  const float dz = static_cast<float>(a.z) - static_cast<float>(b.z);
  return dx * dx + dy * dy + dz * dz <= radius * radius;
}

// --- отпечаток состояния ---------------------------------------------------

std::uint64_t FacilityAI::digest() const noexcept {
  std::uint64_t hash = kDigestOffset;

  digest_mix(hash, static_cast<std::uint64_t>(static_cast<std::uint8_t>(state_)));
  digest_mix(hash, tick_);
  digest_mix(hash, state_since_tick_);
  digest_mix(hash, last_target_tick_);
  digest_mix(hash, last_focus_tick_);
  digest_mix(hash, static_cast<std::uint64_t>(static_cast<std::uint8_t>(order_)));
  digest_mix(hash, digest_entity(focus_target_));
  digest_mix(hash, manual_focus_ ? 1u : 0u);
  digest_mix(hash, static_cast<std::uint64_t>(losses_));
  digest_mix(hash, disabled_ ? 1u : 0u);
  digest_mix(hash, powered_ ? 1u : 0u);

  for (const FacilityDevice& device : devices_) {
    digest_mix(hash, static_cast<std::uint64_t>(static_cast<std::uint8_t>(device.kind)));
    digest_mix(hash, device.installed ? 1u : 0u);
    digest_mix(hash, digest_entity(device.entity));
    digest_mix(hash, digest_pos(device.pos));
    digest_mix(hash, digest_entity(device.node));
    digest_mix(hash, device.powered ? 1u : 0u);
    digest_mix(hash, device.active ? 1u : 0u);
    digest_mix(hash, device.locked ? 1u : 0u);
    digest_mix(hash, digest_entity(device.target));
    digest_mix(hash, device.cooldown);
    digest_mix(hash, device.mission);
    digest_mix(hash, device.actions);
    digest_mix(hash, static_cast<std::uint64_t>(device.cover));
    digest_mix(hash, digest_cover(device.cover_protection));
  }

  for (const FacilityTarget& target : targets_) {
    digest_mix(hash, target.active ? 1u : 0u);
    digest_mix(hash, digest_entity(target.entity));
    digest_mix(hash, digest_pos(target.pos));
    digest_mix(hash, static_cast<std::uint64_t>(static_cast<std::uint8_t>(target.kind)));
    digest_mix(hash, static_cast<std::uint64_t>(target.threat));
    digest_mix(hash, target.last_seen);
    digest_mix(hash, target.confirmed ? 1u : 0u);
  }

  for (const FacilityCoverPoint& point : cover_points_) {
    digest_mix(hash, point.registered ? 1u : 0u);
    digest_mix(hash, digest_pos(point.pos));
    digest_mix(hash, digest_cover(point.protection));
  }

  return hash;
}

} // namespace nd
