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
//
// Damage localisation is DF-like: a hit is resolved to one body part AND one
// tissue layer inside it, so entities can raise the wound on exactly that
// layer. Kinds/categories stay def-side; combat only carries stable ids and
// indices.
// ---------------------------------------------------------------------------

#include <cstdint>
#include <vector>

#include "contracts/core.hpp"
#include "contracts/data.hpp"
#include "contracts/entities.hpp"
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
//
// Weapons and natural attacks are separate, optional sources:
//   * `weapon` is an ItemDef id (0 = unarmed);
//   * `natural_attack` is the index of an entry in the attacker's
//     CreatureDef::attacks list (0 = none). When it is non-zero the attack is
//     resolved from that entry and `weapon` must be 0; the pair is validated
//     once at attack creation, never per tick.
// The data contract does not expose CreatureDef::attacks yet (data v0.1);
// until it does, producers must pass 0 here.
struct Attack {
  EntityId attacker = kNoEntity;
  EntityId target = kNoEntity;
  DefId weapon = 0;
  Vec3i aim{};
  std::uint8_t mode = 0;

  DefId natural_attack = 0; // index into CreatureDef::attacks, 0 = none
};

// `tissue_layer` is the layer inside `part` that the damage reached, as an
// index into entities::BodyPart::tissues; kNoTissueLayer means "not
// localised" (blunt trauma that never resolved a depth). Combat fills it from
// penetration vs layer thickness; entities uses it to pick the wound layer.
struct DamageEvent {
  EntityId target = kNoEntity;
  BodyPartId part = 0;
  WoundType type = WoundType::Blunt;
  float energy_j = 0.0f;
  float penetration = 0.0f;
  Vec3i from{}; // tile coordinate of the damage source

  std::uint8_t tissue_layer = kNoTissueLayer; // entities::kNoTissueLayer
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
