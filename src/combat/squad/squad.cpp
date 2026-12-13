// src/combat/squad/squad.cpp — отряды, приказы, мораль и слаженность
// (M7-SQUAD-01, M7-SQUAD-02).
//
// Зона: src/combat/squad/** (AGENTS.md §2). Поведение и константы описаны в
// squad.hpp; здесь только реализация. tick() — горячий путь: фиксированные
// массивы, без аллокаций, без глобального состояния.
//
// M7-SQUAD-02 добавляет:
//   * поворот строя (SquadFacing) — слоты строя вращаются вокруг якоря;
//   * attack/focus fire ведут живых членов к позиции цели, а не к точке
//     приказа; target_pos пересчитывается каждый тик, пока цель жива;
//   * выбор врага при равной дистанции детерминирован (меньший EntityId),
//     поэтому порядок set_enemies не влияет на результат;
//   * мораль от потерь растёт по крутизне: каждая следующая потеря сильнее
//     предыдущей (kSquadLossMoraleBias).

#include "squad.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace nd {
namespace {

std::int16_t add_coord(std::int16_t base, int delta) noexcept {
  const int value = static_cast<int>(base) + delta;
  if (value < -32768) {
    return static_cast<std::int16_t>(-32768);
  }
  if (value > 32767) {
    return static_cast<std::int16_t>(32767);
  }
  return static_cast<std::int16_t>(value);
}

std::int64_t distance_sq(Vec3i a, Vec3i b) noexcept {
  const std::int64_t dx = static_cast<std::int64_t>(a.x) - static_cast<std::int64_t>(b.x);
  const std::int64_t dy = static_cast<std::int64_t>(a.y) - static_cast<std::int64_t>(b.y);
  const std::int64_t dz = static_cast<std::int64_t>(a.z) - static_cast<std::int64_t>(b.z);
  return dx * dx + dy * dy + dz * dz;
}

int abs_int(int value) noexcept {
  return value < 0 ? -value : value;
}

int chebyshev(Vec3i a, Vec3i b) noexcept {
  const int dx = abs_int(static_cast<int>(a.x) - static_cast<int>(b.x));
  const int dy = abs_int(static_cast<int>(a.y) - static_cast<int>(b.y));
  const int dz = abs_int(static_cast<int>(a.z) - static_cast<int>(b.z));
  return std::max(dx, std::max(dy, dz));
}

std::uint32_t mix32(std::uint32_t value) noexcept {
  value ^= value >> 16U;
  value *= 0x7feb352dU;
  value ^= value >> 15U;
  value *= 0x846ca68bU;
  value ^= value >> 16U;
  return value;
}

std::uint8_t sub_u8(std::uint8_t value, int amount) noexcept {
  const int result = static_cast<int>(value) - amount;
  return result <= 0 ? static_cast<std::uint8_t>(0) : static_cast<std::uint8_t>(result);
}

std::uint8_t add_u8(std::uint8_t value, int amount, std::uint8_t cap) noexcept {
  const int result = static_cast<int>(value) + amount;
  if (result <= 0) {
    return static_cast<std::uint8_t>(0);
  }
  if (result >= static_cast<int>(cap)) {
    return cap;
  }
  return static_cast<std::uint8_t>(result);
}

std::uint8_t clamp_u8(int value, int lo, int hi) noexcept {
  if (value < lo) {
    return static_cast<std::uint8_t>(lo);
  }
  if (value > hi) {
    return static_cast<std::uint8_t>(hi);
  }
  return static_cast<std::uint8_t>(value);
}

} // namespace

SquadId SquadSystem::create_squad(SquadFormation formation) noexcept {
  for (std::size_t i = 0; i < squads_.size(); ++i) {
    if (squads_[i].active) {
      continue;
    }
    SquadState state{};
    state.active = true;
    state.formation = formation;
    state.morale = kSquadMoraleMax;
    state.cohesion = kSquadInitialCohesion;
    squads_[i] = state;
    return static_cast<SquadId>(i + 1);
  }
  return kInvalidSquad;
}

bool SquadSystem::destroy_squad(SquadId id) noexcept {
  SquadState* state = mutable_squad(id);
  if (state == nullptr) {
    return false;
  }
  *state = SquadState{};
  return true;
}

bool SquadSystem::add_member(SquadId id, EntityId entity, SquadRole role) noexcept {
  SquadState* state = mutable_squad(id);
  if (state == nullptr || entity == kNoEntity) {
    return false;
  }
  if (state->member_count >= kMaxSquadMembers) {
    return false;
  }
  for (std::size_t i = 0; i < state->member_count; ++i) {
    if (state->members[i].entity == entity) {
      return false;
    }
  }
  SquadMember member{};
  member.entity = entity;
  member.role = role;
  member.pos = state->order_pos;
  member.target_pos = member.pos;
  state->members[state->member_count] = member;
  ++state->member_count;
  state->goals_dirty = true;
  return true;
}

bool SquadSystem::remove_member(SquadId id, EntityId entity) noexcept {
  SquadState* state = mutable_squad(id);
  if (state == nullptr) {
    return false;
  }
  for (std::size_t i = 0; i < state->member_count; ++i) {
    if (state->members[i].entity != entity) {
      continue;
    }
    for (std::size_t j = i; j + 1 < state->member_count; ++j) {
      state->members[j] = state->members[j + 1];
    }
    --state->member_count;
    state->members[state->member_count] = SquadMember{};
    state->goals_dirty = true;
    return true;
  }
  return false;
}

bool SquadSystem::report_casualty(SquadId id, EntityId entity) noexcept {
  SquadState* state = mutable_squad(id);
  if (state == nullptr) {
    return false;
  }
  SquadMember* member = nullptr;
  for (std::size_t i = 0; i < state->member_count; ++i) {
    if (state->members[i].entity == entity) {
      member = &state->members[i];
      break;
    }
  }
  if (member == nullptr || !member->alive) {
    return false;
  }

  member->alive = false;
  member->routed = true;
  member->moving = false;
  member->target = kNoEntity;
  member->target_pos = member->pos;

  const int prior_losses = static_cast<int>(state->losses);
  ++state->losses;
  state->morale = sub_u8(state->morale, static_cast<int>(kSquadCasualtyMoraleLoss) +
                                            prior_losses * static_cast<int>(kSquadLossMoraleBias));
  state->cohesion = sub_u8(state->cohesion, kSquadCasualtyCohesionLoss);

  if (maybe_rout(*state)) {
    update_goals(*state);
  }
  return true;
}

bool SquadSystem::report_wounded(SquadId id, EntityId entity, std::uint8_t severity) noexcept {
  SquadState* state = mutable_squad(id);
  if (state == nullptr) {
    return false;
  }
  bool found = false;
  for (std::size_t i = 0; i < state->member_count; ++i) {
    if (state->members[i].entity == entity && state->members[i].alive) {
      found = true;
      break;
    }
  }
  if (!found) {
    return false;
  }

  const int level = severity == 0 ? 1 : static_cast<int>(severity);
  state->morale = sub_u8(state->morale, kSquadWoundMoraleLoss * level);
  state->cohesion = sub_u8(state->cohesion, kSquadWoundCohesionLoss * level);

  if (maybe_rout(*state)) {
    update_goals(*state);
  }
  return true;
}

bool SquadSystem::set_order(SquadId id, SquadOrder order, Vec3i pos) noexcept {
  SquadState* state = mutable_squad(id);
  if (state == nullptr) {
    return false;
  }
  state->order = order;
  state->command = command_from_order(order);
  state->order_pos = pos;
  state->routed = order == SquadOrder::Retreat;
  state->last_target_tick = 0;
  state->goals_dirty = true;
  if (order != SquadOrder::Retreat) {
    for (std::size_t i = 0; i < state->member_count; ++i) {
      state->members[i].routed = false;
    }
  }
  update_goals(*state);
  return true;
}

bool SquadSystem::set_command(SquadId id, SquadCommand command, Vec3i pos) noexcept {
  SquadState* state = mutable_squad(id);
  if (state == nullptr) {
    return false;
  }
  state->command = command;
  state->order = order_from_command(command);
  state->order_pos = pos;
  state->routed = command == SquadCommand::Retreat;
  state->last_target_tick = 0;
  state->goals_dirty = true;
  if (command != SquadCommand::Retreat) {
    for (std::size_t i = 0; i < state->member_count; ++i) {
      state->members[i].routed = false;
    }
  }
  update_goals(*state);
  return true;
}

bool SquadSystem::set_formation(SquadId id, SquadFormation formation) noexcept {
  SquadState* state = mutable_squad(id);
  if (state == nullptr) {
    return false;
  }
  state->formation = formation;
  state->goals_dirty = true;
  update_goals(*state);
  return true;
}

bool SquadSystem::set_facing(SquadId id, SquadFacing facing) noexcept {
  SquadState* state = mutable_squad(id);
  if (state == nullptr || !valid_facing(facing)) {
    return false;
  }
  state->facing = facing;
  state->goals_dirty = true;
  update_goals(*state);
  return true;
}

bool SquadSystem::set_focus_target(SquadId id, EntityId target) noexcept {
  SquadState* state = mutable_squad(id);
  if (state == nullptr) {
    return false;
  }
  state->focus_target = target;
  if (target != kNoEntity) {
    state->command = SquadCommand::FocusFire;
    state->order = SquadOrder::FocusFire;
    state->routed = false;
    state->last_target_tick = 0;
    state->goals_dirty = true;
    update_goals(*state);
  }
  return true;
}

bool SquadSystem::set_escort_target(SquadId id, EntityId target) noexcept {
  SquadState* state = mutable_squad(id);
  if (state == nullptr) {
    return false;
  }
  state->escort_target = target;
  if (target == kNoEntity) {
    return true;
  }
  state->command = SquadCommand::Escort;
  state->order = SquadOrder::Guard;
  state->routed = false;
  state->last_target_tick = 0;
  state->goals_dirty = true;
  update_goals(*state);
  return true;
}

bool SquadSystem::set_patrol(SquadId id, Vec3i a, Vec3i b) noexcept {
  SquadState* state = mutable_squad(id);
  if (state == nullptr) {
    return false;
  }
  state->patrol_a = a;
  state->patrol_b = b;
  state->command = SquadCommand::Patrol;
  state->order = SquadOrder::Guard;
  state->routed = false;
  state->last_target_tick = 0;
  state->goals_dirty = true;
  update_goals(*state);
  return true;
}

bool SquadSystem::set_alarm(SquadId id, bool alarm) noexcept {
  SquadState* state = mutable_squad(id);
  if (state == nullptr) {
    return false;
  }
  state->alarm = alarm;
  return true;
}

bool SquadSystem::set_member_position(SquadId id, EntityId entity, Vec3i pos) noexcept {
  SquadState* state = mutable_squad(id);
  if (state == nullptr) {
    return false;
  }
  for (std::size_t i = 0; i < state->member_count; ++i) {
    if (state->members[i].entity == entity) {
      state->members[i].pos = pos;
      if (state->command == SquadCommand::Hold || state->command == SquadCommand::Guard) {
        state->members[i].target_pos = pos;
        state->members[i].moving = false;
      } else {
        state->members[i].moving = !tile_equal(state->members[i].target_pos, pos);
      }
      return true;
    }
  }
  return false;
}

void SquadSystem::set_enemies(const std::vector<EnemyContact>& enemies) {
  enemies_ = enemies;
}

void SquadSystem::clear_enemies() noexcept {
  enemies_.clear();
}

void SquadSystem::set_entity_position(EntityId id, Vec3i pos) {
  if (id == kNoEntity) {
    return;
  }
  for (TrackedEntity& tracked : tracked_) {
    if (tracked.id == id) {
      tracked.pos = pos;
      return;
    }
  }
  tracked_.push_back(TrackedEntity{id, pos});
}

void SquadSystem::tick() noexcept {
  ++tick_;

  for (SquadState& state : squads_) {
    if (!state.active) {
      continue;
    }

    if (!state.routed) {
      const Tick interval = state.alarm ? std::max<Tick>(1, kSquadMoraleRecoveryTicks / 2)
                                        : kSquadMoraleRecoveryTicks;
      if (interval != 0 && tick_ % interval == 0) {
        state.morale = add_u8(state.morale, 1, kSquadMoraleMax);
      }
    }
    maybe_rout(state);

    if (command_wants_targets(state.command)) {
      if (state.last_target_tick == 0 ||
          tick_ - state.last_target_tick >= kSquadTargetRefreshTicks) {
        refresh_targets(state);
        state.last_target_tick = tick_;
      }
    } else {
      for (std::size_t i = 0; i < state.member_count; ++i) {
        state.members[i].target = kNoEntity;
      }
      state.last_target_tick = 0;
    }

    update_goals(state);
    if (tick_ % kSquadCohesionUpdateTicks == 0) {
      update_cohesion(state);
    }
  }
}

const SquadState* SquadSystem::squad(SquadId id) const noexcept {
  if (id == kInvalidSquad || id > kMaxSquads) {
    return nullptr;
  }
  const SquadState& state = squads_[static_cast<std::size_t>(id - 1)];
  return state.active ? &state : nullptr;
}

const SquadMember* SquadSystem::member(SquadId id, std::size_t index) const noexcept {
  const SquadState* state = squad(id);
  if (state == nullptr || index >= state->member_count) {
    return nullptr;
  }
  return &state->members[index];
}

SquadId SquadSystem::find_member(EntityId entity) const noexcept {
  for (std::size_t i = 0; i < squads_.size(); ++i) {
    const SquadState& state = squads_[i];
    if (!state.active) {
      continue;
    }
    for (std::size_t j = 0; j < state.member_count; ++j) {
      if (state.members[j].entity == entity) {
        return static_cast<SquadId>(i + 1);
      }
    }
  }
  return kInvalidSquad;
}

std::uint8_t SquadSystem::morale(SquadId id) const noexcept {
  const SquadState* state = squad(id);
  return state == nullptr ? static_cast<std::uint8_t>(0) : state->morale;
}

std::uint8_t SquadSystem::cohesion(SquadId id) const noexcept {
  const SquadState* state = squad(id);
  return state == nullptr ? static_cast<std::uint8_t>(0) : state->cohesion;
}

std::uint8_t SquadSystem::alive_count(SquadId id) const noexcept {
  const SquadState* state = squad(id);
  if (state == nullptr) {
    return 0;
  }
  std::uint8_t alive = 0;
  for (std::size_t i = 0; i < state->member_count; ++i) {
    if (state->members[i].alive) {
      ++alive;
    }
  }
  return alive;
}

std::uint8_t SquadSystem::strength_ratio(SquadId id) const noexcept {
  const SquadState* state = squad(id);
  if (state == nullptr || state->member_count == 0) {
    return 0;
  }
  const int alive = static_cast<int>(alive_count(id));
  return static_cast<std::uint8_t>(alive * 100 / static_cast<int>(state->member_count));
}

bool SquadSystem::wiped(SquadId id) const noexcept {
  const SquadState* state = squad(id);
  return state != nullptr && state->member_count > 0 && alive_count(id) == 0;
}

bool SquadSystem::routed(SquadId id) const noexcept {
  const SquadState* state = squad(id);
  return state != nullptr && state->routed;
}

SquadState* SquadSystem::mutable_squad(SquadId id) noexcept {
  if (id == kInvalidSquad || id > kMaxSquads) {
    return nullptr;
  }
  SquadState& state = squads_[static_cast<std::size_t>(id - 1)];
  return state.active ? &state : nullptr;
}

Vec3i SquadSystem::squad_anchor(const SquadState& state) const noexcept {
  switch (state.command) {
  case SquadCommand::Escort: {
    Vec3i position{};
    return tracked_position(state.escort_target, position) ? position : state.order_pos;
  }
  case SquadCommand::Patrol: {
    const Tick half = kSquadPatrolDwellTicks == 0 ? 1 : kSquadPatrolDwellTicks;
    const bool second = ((tick_ / half) % 2U) != 0;
    return second ? state.patrol_b : state.patrol_a;
  }
  default:
    return state.order_pos;
  }
}

Vec3i SquadSystem::formation_slot(const SquadState& state, std::size_t index,
                                  Vec3i anchor) const noexcept {
  const int count = static_cast<int>(state.member_count);
  if (count <= 0) {
    return anchor;
  }
  const int position = static_cast<int>(index);
  const int center = (count - 1) / 2;
  int dx = 0;
  int dy = 0;

  switch (state.formation) {
  case SquadFormation::Line:
    dx = position - center;
    break;
  case SquadFormation::Column:
  case SquadFormation::File:
    dy = position;
    break;
  case SquadFormation::Wedge:
    dx = position - center;
    dy = abs_int(position - center);
    break;
  case SquadFormation::Scatter: {
    const std::uint32_t seed = static_cast<std::uint32_t>(state.members[index].entity) ^
                               (static_cast<std::uint32_t>(position) * 0x9e3779b9U);
    const std::uint32_t hash = mix32(seed);
    dx = static_cast<int>(hash % 7U) - 3;
    dy = static_cast<int>((hash / 7U) % 7U) - 3;
    break;
  }
  case SquadFormation::Count:
  default:
    break;
  }

  return rotate_slot(state.facing, dx, dy, anchor);
}

Vec3i SquadSystem::rotate_slot(SquadFacing facing, int dx, int dy, Vec3i anchor) const noexcept {
  // Локальная система: +x — «перед» отряда, +y — правый фланг. Поворот
  // clockwise на 90° на каждую ступень SquadFacing.
  int wx = dx;
  int wy = dy;
  switch (facing) {
  case SquadFacing::East:
    break;
  case SquadFacing::South:
    wx = -dy;
    wy = dx;
    break;
  case SquadFacing::West:
    wx = -dx;
    wy = -dy;
    break;
  case SquadFacing::North:
    wx = dy;
    wy = -dx;
    break;
  case SquadFacing::Count:
  default:
    break;
  }
  return Vec3i{add_coord(anchor.x, wx), add_coord(anchor.y, wy), anchor.z};
}

Vec3i SquadSystem::attack_goal(const SquadState& state, const SquadMember& member,
                               std::size_t index, Vec3i fallback) const noexcept {
  EntityId goal = member.target;
  if (state.command == SquadCommand::FocusFire && state.focus_target != kNoEntity) {
    goal = state.focus_target;
  }
  Vec3i enemy{};
  if (goal != kNoEntity && enemy_position(goal, enemy)) {
    return formation_slot(state, index, enemy);
  }
  return fallback;
}

EntityId SquadSystem::nearest_enemy(Vec3i from) const noexcept {
  if (enemies_.empty()) {
    return kNoEntity;
  }
  const std::int64_t limit = static_cast<std::int64_t>(kSquadEngagementRange) *
                             static_cast<std::int64_t>(kSquadEngagementRange);
  std::int64_t best = limit + 1;
  EntityId found = kNoEntity;
  for (const EnemyContact& enemy : enemies_) {
    if (enemy.id == kNoEntity) {
      continue;
    }
    const std::int64_t distance = distance_sq(from, enemy.pos);
    if (distance > limit) {
      continue;
    }
    // При равной дистанции побеждает меньший EntityId — результат не зависит
    // от порядка set_enemies, что важно для детерминизма.
    if (found == kNoEntity || distance < best || (distance == best && enemy.id < found)) {
      best = distance;
      found = enemy.id;
    }
  }
  return found;
}

bool SquadSystem::enemy_position(EntityId id, Vec3i& out) const noexcept {
  if (id == kNoEntity) {
    return false;
  }
  for (const EnemyContact& enemy : enemies_) {
    if (enemy.id == id) {
      out = enemy.pos;
      return true;
    }
  }
  return tracked_position(id, out);
}

bool SquadSystem::tracked_position(EntityId id, Vec3i& out) const noexcept {
  if (id == kNoEntity) {
    return false;
  }
  for (const TrackedEntity& tracked : tracked_) {
    if (tracked.id == id) {
      out = tracked.pos;
      return true;
    }
  }
  return false;
}

void SquadSystem::refresh_targets(SquadState& state) noexcept {
  if (state.command == SquadCommand::FocusFire) {
    if (state.focus_target == kNoEntity) {
      state.focus_target = nearest_enemy(squad_anchor(state));
    }
    for (std::size_t i = 0; i < state.member_count; ++i) {
      SquadMember& member = state.members[i];
      if (member.alive) {
        member.target = state.focus_target;
      }
    }
    return;
  }

  for (std::size_t i = 0; i < state.member_count; ++i) {
    SquadMember& member = state.members[i];
    if (member.alive) {
      member.target = nearest_enemy(member.pos);
    }
  }
}

void SquadSystem::update_goals(SquadState& state) noexcept {
  const bool retreating = state.command == SquadCommand::Retreat;
  const bool anchor_moves =
      state.command == SquadCommand::Patrol || state.command == SquadCommand::Escort;
  // У attack/focus fire цель перемещения — движущийся враг, поэтому слоты
  // пересчитываются каждый тик, пока отряд жив.
  const bool dynamic_goals = anchor_moves || command_advances_to_target(state.command);

  if (!state.goals_dirty && !dynamic_goals) {
    for (std::size_t i = 0; i < state.member_count; ++i) {
      SquadMember& member = state.members[i];
      member.routed = retreating;
      if (!member.alive) {
        member.moving = false;
        continue;
      }
      member.moving = !tile_equal(member.target_pos, member.pos);
    }
    return;
  }

  const Vec3i anchor = squad_anchor(state);
  for (std::size_t i = 0; i < state.member_count; ++i) {
    SquadMember& member = state.members[i];
    member.routed = retreating;
    if (!member.alive) {
      member.moving = false;
      member.target = kNoEntity;
      continue;
    }

    switch (state.command) {
    case SquadCommand::Hold:
    case SquadCommand::Guard:
      member.target_pos = member.pos;
      break;
    default:
      if (command_advances_to_target(state.command)) {
        member.target_pos = attack_goal(state, member, i, formation_slot(state, i, anchor));
      } else {
        member.target_pos = formation_slot(state, i, anchor);
      }
      break;
    }
    member.moving = !tile_equal(member.target_pos, member.pos);
  }
  state.goals_dirty = false;
}

void SquadSystem::update_cohesion(SquadState& state) noexcept {
  if (state.routed) {
    state.cohesion = sub_u8(state.cohesion, 2);
    return;
  }

  int spread = 0;
  for (std::size_t i = 0; i < state.member_count; ++i) {
    const SquadMember& member = state.members[i];
    if (member.alive) {
      spread = std::max(spread, chebyshev(member.pos, member.target_pos));
    }
  }

  int target = 100 - spread * 8;
  if (state.alarm) {
    target += 10;
  }
  target = std::max(0, std::min(100, target));

  if (static_cast<int>(state.cohesion) < target) {
    state.cohesion = add_u8(state.cohesion, 2, kSquadMoraleMax);
  } else if (static_cast<int>(state.cohesion) > target) {
    state.cohesion = clamp_u8(static_cast<int>(state.cohesion) - 1, 0, 100);
  }
}

bool SquadSystem::maybe_rout(SquadState& state) noexcept {
  if (state.routed || state.morale >= kSquadRoutMorale) {
    return false;
  }
  state.routed = true;
  state.command = SquadCommand::Retreat;
  state.order = SquadOrder::Retreat;
  state.goals_dirty = true;
  for (std::size_t i = 0; i < state.member_count; ++i) {
    state.members[i].routed = true;
    state.members[i].target = kNoEntity;
  }
  return true;
}

} // namespace nd
