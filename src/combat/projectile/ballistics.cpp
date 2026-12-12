// src/combat/projectile/ballistics.cpp — баллистика и попадания
// (M7-BALLISTICS-01).
//
// Зона: src/combat/projectile/** (AGENTS.md §2). Контракты не меняются.
//
// Устройство тика:
//   1) затухание подавления;
//   2) для каждого живого снаряда: разбить путь тика на подшаги <= max_substep_m,
//      на каждом подшаге — DDA по тайлам и slab-test по силуэтам целей, взять
//      ближайшее пересечение (t в [0, 1] вдоль отрезка подшага);
//   3) попадание в цель: броня -> penetration/energy -> часть тела -> слой
//      ткани -> DamageEvent; снаряд снимается;
//   4) попадание в стену: настильно — рикошет и полёт дальше, иначе стоп;
//   5) пролёт мимо цели ближе suppression_radius_m повышает подавление;
//   6) мёртвые снаряды вычищаются erase-remove'ом без аллокаций.
//
// Никаких «телепортов»: позиция всегда обновляется на отрезок подшага, а не на
// весь путь тика, поэтому снаряд, стартовавший перед стеной, упрётся в неё, а
// не окажется за ней.

#include "ballistics.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

namespace nd::combat {
namespace {

constexpr float kRayEpsilon = 1.0e-6f;
constexpr float kInfinity = 1.0e30f;
constexpr float kSuppressionEpsilon = 1.0e-3f;
constexpr float kSurfaceOffsetM = 1.0e-3f;

float clamp01(float value) noexcept {
  if (!(value > 0.0f)) { // отсекает и NaN
    return 0.0f;
  }
  return value > 1.0f ? 1.0f : value;
}

float clampf(float value, float lo, float hi) noexcept {
  if (!(value > lo)) {
    return lo;
  }
  return value > hi ? hi : value;
}

Vec3f add(Vec3f a, Vec3f b) noexcept {
  return Vec3f{a.x + b.x, a.y + b.y, a.z + b.z};
}

Vec3f sub(Vec3f a, Vec3f b) noexcept {
  return Vec3f{a.x - b.x, a.y - b.y, a.z - b.z};
}

Vec3f scale(Vec3f v, float factor) noexcept {
  return Vec3f{v.x * factor, v.y * factor, v.z * factor};
}

float dot(Vec3f a, Vec3f b) noexcept {
  return a.x * b.x + a.y * b.y + a.z * b.z;
}

float length_squared(Vec3f v) noexcept {
  return dot(v, v);
}

float length(Vec3f v) noexcept {
  return std::sqrt(length_squared(v));
}

Vec3f normalized(Vec3f v) noexcept {
  const float len = length(v);
  if (!(len > 0.0f)) {
    return Vec3f{0.0f, 0.0f, 1.0f};
  }
  return scale(v, 1.0f / len);
}

Vec3f reflect(Vec3f direction, Vec3f normal) noexcept {
  return sub(direction, scale(normal, 2.0f * dot(direction, normal)));
}

float component(Vec3f v, int axis) noexcept {
  if (axis == 0) {
    return v.x;
  }
  if (axis == 1) {
    return v.y;
  }
  return v.z;
}

void set_component(Vec3f& v, int axis, float value) noexcept {
  if (axis == 0) {
    v.x = value;
  } else if (axis == 1) {
    v.y = value;
  } else {
    v.z = value;
  }
}

// Тайловый индекс из целых компонент DDA. Диапазон зажимается, потому что
// Vec3i — int16 и выйти за него значит получить UB на приведении.
Vec3i cell(int x, int y, int z) noexcept {
  const int cx = std::clamp(x, -32768, 32767);
  const int cy = std::clamp(y, -32768, 32767);
  const int cz = std::clamp(z, -32768, 32767);
  return Vec3i{static_cast<std::int16_t>(cx), static_cast<std::int16_t>(cy),
               static_cast<std::int16_t>(cz)};
}

// Пересечение отрезка [from, to] с геометрией. `t` — параметр вдоль отрезка
// (0 = from, 1 = to), `normal` — нормаль входной грани (наружу от преграды).
struct SegmentHit {
  bool hit = false;
  float t = 0.0f;
  Vec3f point{};
  Vec3f normal{0.0f, 0.0f, 1.0f};
};

// DDA Amanatides–Woo в тайловом пространстве. Первый сплошной тайл на пути —
// удар. Проверяется и стартовый тайл: снаряд, заспавненный в стене, не летит
// сквозь неё.
SegmentHit raycast_tiles(const World& world, Vec3f from, Vec3f to) {
  SegmentHit result;
  const Vec3f delta = sub(to, from);
  if (!(length_squared(delta) > 0.0f)) {
    return result;
  }

  const float ox = from.x / kTileSizeX;
  const float oy = from.y / kTileSizeY;
  const float oz = from.z / kTileSizeZ;
  const float dx = delta.x / kTileSizeX;
  const float dy = delta.y / kTileSizeY;
  const float dz = delta.z / kTileSizeZ;

  int cx = static_cast<int>(std::floor(ox));
  int cy = static_cast<int>(std::floor(oy));
  int cz = static_cast<int>(std::floor(oz));

  const Vec3i start_cell = cell(cx, cy, cz);
  if (world.in_bounds(start_cell) && tile_solid(world.at(start_cell))) {
    result.hit = true;
    result.t = 0.0f;
    result.point = from;
    result.normal = normalized(scale(delta, -1.0f));
    return result;
  }

  const int step_x = (dx > 0.0f) ? 1 : (dx < 0.0f ? -1 : 0);
  const int step_y = (dy > 0.0f) ? 1 : (dy < 0.0f ? -1 : 0);
  const int step_z = (dz > 0.0f) ? 1 : (dz < 0.0f ? -1 : 0);

  const float t_delta_x = step_x != 0 ? std::fabs(1.0f / dx) : kInfinity;
  const float t_delta_y = step_y != 0 ? std::fabs(1.0f / dy) : kInfinity;
  const float t_delta_z = step_z != 0 ? std::fabs(1.0f / dz) : kInfinity;

  float t_max_x = kInfinity;
  if (step_x > 0) {
    t_max_x = (static_cast<float>(cx + 1) - ox) / dx;
  } else if (step_x < 0) {
    t_max_x = (static_cast<float>(cx) - ox) / dx;
  }
  float t_max_y = kInfinity;
  if (step_y > 0) {
    t_max_y = (static_cast<float>(cy + 1) - oy) / dy;
  } else if (step_y < 0) {
    t_max_y = (static_cast<float>(cy) - oy) / dy;
  }
  float t_max_z = kInfinity;
  if (step_z > 0) {
    t_max_z = (static_cast<float>(cz + 1) - oz) / dz;
  } else if (step_z < 0) {
    t_max_z = (static_cast<float>(cz) - oz) / dz;
  }

  // Потолок шагов: отрезок длиной в N тайлов пересекает не более N+2 граней.
  const float tiles = std::fabs(dx) + std::fabs(dy) + std::fabs(dz);
  int limit = static_cast<int>(std::ceil(tiles)) + 3;
  if (limit < 4) {
    limit = 4;
  }

  for (int i = 0; i < limit; ++i) {
    int axis = 2;
    float t_next = t_max_z;
    if (t_max_x <= t_max_y && t_max_x <= t_max_z) {
      axis = 0;
      t_next = t_max_x;
    } else if (t_max_y <= t_max_z) {
      axis = 1;
      t_next = t_max_y;
    }

    if (!(t_next <= 1.0f)) {
      break; // дальше отрезка граней нет
    }

    if (axis == 0) {
      cx += step_x;
      t_max_x += t_delta_x;
    } else if (axis == 1) {
      cy += step_y;
      t_max_y += t_delta_y;
    } else {
      cz += step_z;
      t_max_z += t_delta_z;
    }

    const Vec3i tile = cell(cx, cy, cz);
    if (!world.in_bounds(tile)) {
      break; // вылет из мира: дальше обрабатывает проверка границ
    }
    if (!tile_solid(world.at(tile))) {
      continue;
    }

    result.hit = true;
    result.t = t_next;
    result.point = add(from, scale(delta, t_next));
    if (axis == 0) {
      result.normal = Vec3f{static_cast<float>(-step_x), 0.0f, 0.0f};
    } else if (axis == 1) {
      result.normal = Vec3f{0.0f, static_cast<float>(-step_y), 0.0f};
    } else {
      result.normal = Vec3f{0.0f, 0.0f, static_cast<float>(-step_z)};
    }
    return result;
  }

  return result;
}

// Пересечение отрезка с AABB (slab-test). Луч, начавшийся внутри бокса,
// считается попаданием в t = 0.
SegmentHit raycast_box(Vec3f from, Vec3f to, Vec3f center, Vec3f half) {
  SegmentHit result;
  const Vec3f delta = sub(to, from);
  float t_enter = 0.0f;
  float t_exit = 1.0f;
  int enter_axis = -1;
  int enter_sign = 1;

  for (int axis = 0; axis < 3; ++axis) {
    const float origin = component(from, axis);
    const float direction = component(delta, axis);
    const float lo = component(center, axis) - component(half, axis);
    const float hi = component(center, axis) + component(half, axis);

    if (std::fabs(direction) < kRayEpsilon) {
      if (origin < lo || origin > hi) {
        return result; // параллелен грани и вне полосы
      }
      continue;
    }

    float t1 = (lo - origin) / direction;
    float t2 = (hi - origin) / direction;
    if (t1 > t2) {
      std::swap(t1, t2);
    }
    if (t1 > t_enter) {
      t_enter = t1;
      enter_axis = axis;
      enter_sign = direction > 0.0f ? -1 : 1;
    }
    if (t2 < t_exit) {
      t_exit = t2;
    }
    if (t_enter > t_exit) {
      return result;
    }
  }

  if (t_enter > 1.0f) {
    return result; // бокс целиком за концом отрезка
  }

  result.hit = true;
  result.t = t_enter < 0.0f ? 0.0f : t_enter;
  result.point = add(from, scale(delta, result.t));
  if (enter_axis >= 0) {
    set_component(result.normal, enter_axis, static_cast<float>(enter_sign));
  } else {
    result.normal = normalized(scale(delta, -1.0f));
  }
  return result;
}

// Силуэт цели с учётом укрытия: `cover` отсекает нижнюю часть AABB, потому что
// за укрытием находятся ноги/корпус ниже линии огня.
void silhouette(const BallisticTarget& target, Vec3f& center, Vec3f& half) noexcept {
  const float cover = clamp01(target.cover);
  half = target.half_extent;
  center = target.center;
  const float half_original_z = target.half_extent.z;
  half.z = half_original_z * (1.0f - cover);
  center.z = target.center.z + half_original_z * cover;
}

// Быстрый отсев: центр цели не дальше её радиуса от AABB отрезка.
bool near_segment(const BallisticTarget& target, Vec3f seg_min, Vec3f seg_max) noexcept {
  const float radius = length(target.half_extent) + kRayEpsilon;
  if (target.center.x < seg_min.x - radius || target.center.x > seg_max.x + radius) {
    return false;
  }
  if (target.center.y < seg_min.y - radius || target.center.y > seg_max.y + radius) {
    return false;
  }
  if (target.center.z < seg_min.z - radius || target.center.z > seg_max.z + radius) {
    return false;
  }
  return true;
}

float distance_point_segment(Vec3f point, Vec3f a, Vec3f b) noexcept {
  const Vec3f ab = sub(b, a);
  const float ab_len_sq = length_squared(ab);
  float t = 0.0f;
  if (ab_len_sq > 0.0f) {
    t = clampf(dot(sub(point, a), ab) / ab_len_sq, 0.0f, 1.0f);
  }
  return length(sub(point, add(a, scale(ab, t))));
}

std::uint32_t raw_entity(EntityId entity) noexcept {
  return static_cast<std::uint32_t>(entity);
}

} // namespace

// ---------------------------------------------------------------------------
// BallisticsSystem
// ---------------------------------------------------------------------------

BallisticsSystem::BallisticsSystem(BallisticsConfig config, std::size_t capacity)
    : config_(config) {
  rng_.state = config_.rng_seed != 0 ? config_.rng_seed : 0x9E3779B97F4A7C15ull;
  projectiles_.reserve(capacity);
  targets_.reserve(capacity / 4 + 8);
  suppression_.reserve(capacity / 4 + 8);
  events_.reserve(capacity);
}

std::size_t BallisticsSystem::spawn(const Projectile& projectile, WoundType wound) {
  ProjectileState state;
  state.projectile = projectile;
  state.projectile.energy_j = kinetic_energy_j(projectile);
  state.origin = tile_of(projectile.pos);
  state.wound = wound;
  projectiles_.push_back(state);
  return projectiles_.size() - 1;
}

void BallisticsSystem::add_target(const BallisticTarget& target) {
  targets_.push_back(target);
}

BallisticTarget* BallisticsSystem::target(EntityId id) noexcept {
  const std::uint32_t raw = raw_entity(id);
  for (BallisticTarget& candidate : targets_) {
    if (raw_entity(candidate.id) == raw) {
      return &candidate;
    }
  }
  return nullptr;
}

const BallisticTarget* BallisticsSystem::target(EntityId id) const noexcept {
  const std::uint32_t raw = raw_entity(id);
  for (const BallisticTarget& candidate : targets_) {
    if (raw_entity(candidate.id) == raw) {
      return &candidate;
    }
  }
  return nullptr;
}

void BallisticsSystem::reset() noexcept {
  projectiles_.clear();
  targets_.clear();
  suppression_.clear();
  events_.clear();
  stats_ = BallisticsStats{};
  rng_.state = config_.rng_seed != 0 ? config_.rng_seed : 0x9E3779B97F4A7C15ull;
}

void BallisticsSystem::tick(const World& world) {
  events_.clear();
  stats_ = BallisticsStats{};

  const float dt =
      config_.tick_seconds > 0.0f ? config_.tick_seconds : (1.0f / static_cast<float>(kBaseTickHz));
  decay_suppression(dt);

  for (ProjectileState& state : projectiles_) {
    if (!state.alive) {
      continue;
    }
    const Vec3f from = state.projectile.pos;
    const bool hit_body = step(state, world, dt);
    const Vec3f to = state.projectile.pos;
    if (!hit_body) {
      add_near_miss_suppression(state, from, to);
    }
  }

  compact();
  stats_.active = static_cast<std::uint32_t>(projectiles_.size());
}

bool BallisticsSystem::step(ProjectileState& state, const World& world, float dt) {
  Projectile& projectile = state.projectile;

  const float speed = length(projectile.vel);
  if (!(speed > config_.min_speed_mps)) {
    state.alive = false;
    ++stats_.expired;
    return false;
  }

  // Контракт: prev — позиция на прошлом тике, а не на прошлом подшаге.
  projectile.prev = projectile.pos;

  const float substep_m = config_.max_substep_m > 0.0f ? config_.max_substep_m : kTileSizeX;
  const std::uint32_t max_substeps = config_.max_substeps > 0u ? config_.max_substeps : 1u;
  float budget = (speed * dt) / substep_m;
  if (!(budget > 0.0f)) { // NaN / отрицательный dt
    budget = 0.0f;
  }
  const float budget_cap = static_cast<float>(max_substeps);
  if (budget > budget_cap) {
    budget = budget_cap;
  }
  std::uint32_t substeps = static_cast<std::uint32_t>(budget) + 1u;
  if (substeps > max_substeps) {
    substeps = max_substeps;
  }
  const float h = dt / static_cast<float>(substeps);

  bool hit_body = false;

  for (std::uint32_t sub_index = 0; sub_index < substeps; ++sub_index) {
    const Vec3f start = projectile.pos;

    const Vec3f drag = scale(projectile.vel, -config_.air_drag_per_s);
    const Vec3f accel = add(config_.gravity, drag);
    const Vec3f vel_end = add(projectile.vel, scale(accel, h));
    const Vec3f end = add(start, scale(add(projectile.vel, vel_end), 0.5f * h));

    const float segment_length = length(sub(end, start));
    const Vec3f seg_min{std::min(start.x, end.x), std::min(start.y, end.y),
                        std::min(start.z, end.z)};
    const Vec3f seg_max{std::max(start.x, end.x), std::max(start.y, end.y),
                        std::max(start.z, end.z)};

    const SegmentHit wall = raycast_tiles(world, start, end);
    float best_t = wall.hit ? wall.t : kInfinity;
    const BallisticTarget* best_target = nullptr;
    SegmentHit best_hit{};

    for (const BallisticTarget& candidate : targets_) {
      if (!candidate.alive || raw_entity(candidate.id) == raw_entity(projectile.shooter)) {
        continue;
      }
      if (!near_segment(candidate, seg_min, seg_max)) {
        continue;
      }
      Vec3f center{};
      Vec3f half{};
      silhouette(candidate, center, half);
      if (!(half.z > 0.0f) || !(half.x > 0.0f) || !(half.y > 0.0f)) {
        continue; // цель полностью за укрытием
      }
      const SegmentHit box = raycast_box(start, end, center, half);
      if (box.hit && box.t < best_t) {
        best_t = box.t;
        best_target = &candidate;
        best_hit = box;
      }
    }

    if (best_target != nullptr) {
      state.travelled_m += segment_length * best_hit.t;
      projectile.pos = best_hit.point;
      projectile.vel = vel_end;
      resolve_target_hit(state, *best_target);
      hit_body = true;
      break;
    }

    if (wall.hit) {
      state.travelled_m += segment_length * wall.t;
      const Vec3f point = add(wall.point, scale(wall.normal, kSurfaceOffsetM));
      if (!resolve_wall_hit(state, point, wall.normal)) {
        break;
      }
      state.age_s += h;
      continue; // рикошет: остаток тика летим с новой скоростью
    }

    projectile.pos = end;
    projectile.vel = vel_end;
    projectile.energy_j = kinetic_energy_j(projectile);
    state.travelled_m += segment_length;
    state.age_s += h;

    const bool out_of_world = !world.in_bounds(tile_of(projectile.pos));
    const bool too_far = state.travelled_m > config_.max_range_m;
    const bool too_old = config_.max_lifetime_s > 0.0f && state.age_s > config_.max_lifetime_s;
    const bool too_slow = length(projectile.vel) < config_.min_speed_mps;
    if (out_of_world || too_far || too_old || too_slow) {
      state.alive = false;
      ++stats_.expired;
      break;
    }
  }

  return hit_body;
}

bool BallisticsSystem::resolve_wall_hit(ProjectileState& state, Vec3f point, Vec3f normal) {
  Projectile& projectile = state.projectile;
  const float speed = length(projectile.vel);
  if (!(speed > 0.0f)) {
    projectile.pos = point;
    projectile.vel = Vec3f{};
    projectile.energy_j = 0.0f;
    ++stats_.impacts;
    state.alive = false;
    return false;
  }

  const Vec3f direction = scale(projectile.vel, 1.0f / speed);
  const float cos_incidence = -dot(direction, normal);
  const bool can_ricochet = state.ricochets < config_.max_ricochets && config_.restitution > 0.0f &&
                            cos_incidence < config_.ricochet_cos_threshold;

  projectile.pos = point;

  if (!can_ricochet) {
    projectile.vel = Vec3f{};
    projectile.energy_j = 0.0f;
    ++stats_.impacts;
    state.alive = false; // остановленный снаряд снимается в этом же тике
    return false;
  }

  projectile.vel = scale(reflect(projectile.vel, normal), config_.restitution);
  projectile.energy_j = kinetic_energy_j(projectile);
  ++state.ricochets;
  ++stats_.ricochets;
  return true;
}

void BallisticsSystem::resolve_target_hit(ProjectileState& state, const BallisticTarget& target) {
  Projectile& projectile = state.projectile;
  float energy = kinetic_energy_j(projectile);
  float penetration = clamp01(projectile.penetration);
  const float armor = clamp01(target.armor_resistance);

  bool stopped = false;
  if (armor > 0.0f) {
    if (!(penetration > armor)) {
      stopped = true; // броня не пробита: урона нет, только удар
    } else {
      penetration -= armor;
      energy *= (1.0f - armor);
    }
  }

  state.alive = false;
  projectile.vel = Vec3f{};
  projectile.energy_j = energy;

  if (stopped) {
    ++stats_.armor_stops;
    return;
  }

  DamageEvent event;
  event.target = target.id;
  event.type = state.wound;
  event.energy_j = energy;
  event.penetration = clamp01(penetration);
  event.from = state.origin;

  const BodyPart* part = pick_part(target);
  if (part != nullptr) {
    event.part = part->id;
    event.tissue_layer = tissue_layer_at(*part, event.penetration * config_.penetration_depth_m);
  } else {
    event.part = target.fallback_part;
    event.tissue_layer = kNoTissueLayer;
  }

  events_.push_back(event);
  ++stats_.damage_events;
}

const BodyPart* BallisticsSystem::pick_part(const BallisticTarget& target) {
  if (target.body == nullptr || target.body->parts.empty()) {
    return nullptr;
  }

  float total = 0.0f;
  for (const BodyPart& part : target.body->parts) {
    if (part.size > 0.0f) {
      total += part.size;
    }
  }
  if (!(total > 0.0f)) {
    return &target.body->parts.front();
  }

  // Размер части — её доля в силуэте: крупные части (торс) ловят попадание
  // чаще мелких (кисть). Распределение детерминировано сидом системы.
  float roll = rng_.next_float() * total;
  for (const BodyPart& part : target.body->parts) {
    if (!(part.size > 0.0f)) {
      continue;
    }
    roll -= part.size;
    if (roll <= 0.0f) {
      return &part;
    }
  }
  return &target.body->parts.back();
}

void BallisticsSystem::add_near_miss_suppression(const ProjectileState& state, Vec3f from,
                                                 Vec3f to) {
  const float radius = config_.suppression_radius_m;
  if (!(radius > 0.0f)) {
    return;
  }

  const float energy = kinetic_energy_j(state.projectile);
  const float energy_factor =
      config_.energy_reference_j > 0.0f ? clamp01(energy / config_.energy_reference_j) : 0.0f;
  const float energy_scale = 0.25f + 0.75f * energy_factor;

  for (const BallisticTarget& target : targets_) {
    if (!target.alive) {
      continue;
    }
    const float distance = distance_point_segment(target.center, from, to);
    if (!(distance < radius)) {
      continue;
    }
    const float amount = config_.suppression_per_miss * (1.0f - distance / radius) * energy_scale;
    add_suppression(target.id, amount);
  }
}

void BallisticsSystem::add_suppression(EntityId entity, float amount) {
  if (entity == kNoEntity || !(amount > 0.0f)) {
    return;
  }
  const std::uint32_t raw = raw_entity(entity);
  for (SuppressionEntry& entry : suppression_) {
    if (entry.entity == raw) {
      entry.value = clamp01(entry.value + amount);
      ++stats_.suppression_events;
      return;
    }
  }
  suppression_.push_back(SuppressionEntry{raw, clamp01(amount)});
  ++stats_.suppression_events;
}

float BallisticsSystem::suppression(EntityId entity) const noexcept {
  const std::uint32_t raw = raw_entity(entity);
  for (const SuppressionEntry& entry : suppression_) {
    if (entry.entity == raw) {
      return entry.value;
    }
  }
  return 0.0f;
}

void BallisticsSystem::decay_suppression(float dt) {
  if (suppression_.empty()) {
    return;
  }
  const float keep = 1.0f - config_.suppression_decay_per_s * dt;
  const float factor = keep > 0.0f ? keep : 0.0f;
  for (SuppressionEntry& entry : suppression_) {
    entry.value *= factor;
  }
  suppression_.erase(std::remove_if(suppression_.begin(), suppression_.end(),
                                    [](const SuppressionEntry& entry) {
                                      return entry.value < kSuppressionEpsilon;
                                    }),
                     suppression_.end());
}

void BallisticsSystem::compact() noexcept {
  std::size_t write = 0;
  for (std::size_t read = 0; read < projectiles_.size(); ++read) {
    if (!projectiles_[read].alive) {
      continue;
    }
    if (write != read) {
      projectiles_[write] = projectiles_[read];
    }
    ++write;
  }
  projectiles_.resize(write);
}

} // namespace nd::combat
