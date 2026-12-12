#pragma once

// ---------------------------------------------------------------------------
// contracts/combat.hpp
// Stability: PROVISIONAL (docs/CONTRACTS.md §1.1).
//
// Projectiles, attacks, damage and squads. Combat consumes world/entities and
// sim contracts; it never reaches into their internals.
//
// Units: projectile positions/velocities are PHYSICS-space Vec3f in METRES and
// metres/second (tiles are converted with world.hpp kTileSizeX/Y/Z). Aim
// points and damage origins are integer tile coordinates.
// ---------------------------------------------------------------------------

#include <cstdint>
#include <vector>

#include "contracts/core.hpp"
#include "contracts/data.hpp"
#include "contracts/world.hpp"

namespace nd {

// Continuous physics space in metres. `mass` is kg, `energy_j` joules,
// `penetration` 0..1.
struct Projectile {
  Vec3f pos{};  // metres
  Vec3f prev{}; // metres, previous tick
  Vec3f vel{};  // metres per second
  float mass = 0.0f;
  float energy_j = 0.0f;
  float penetration = 0.0f;
  EntityId shooter = kNoEntity;
  DefId ammo = 0;
};

// `mode`: 0 single, 1 burst, 2 melee, 3 throw. `aim` is a tile coordinate.
struct Attack {
  EntityId attacker = kNoEntity;
  EntityId target = kNoEntity;
  DefId weapon = 0;
  Vec3i aim{};
  std::uint8_t mode = 0;
};

struct DamageEvent {
  EntityId target = kNoEntity;
  BodyPartId part = 0;
  WoundType type = WoundType::Blunt;
  float energy_j = 0.0f;
  float penetration = 0.0f;
  Vec3i from{}; // tile coordinate of the damage source
};

enum class SquadOrder : std::uint8_t {
  Hold = 0,
  Move = 1,
  Guard = 2,
  Attack = 3,
  FocusFire = 4,
  Retreat = 5,
  Cover = 6,
};

struct Squad {
  std::vector<EntityId> members;
  SquadOrder order = SquadOrder::Hold;
  Vec3i order_pos{};
  std::uint8_t formation = 0;
};

} // namespace nd
