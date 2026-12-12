#pragma once

// ---------------------------------------------------------------------------
// contracts/entities.hpp
// Stability: PROVISIONAL (docs/CONTRACTS.md §1.1).
//
// ECS components for citizens, animals, items, buildings, projectiles and
// other entities. Components are plain data; systems own the behavior.
//
// Units: Position.tile is an integer tile index and Position.sub is a sub-tile
// offset in TILES. Velocity is a Vec3f in METRES/second (physics space). Motion
// converts tiles to metres with world.hpp kTileSizeX/Y/Z; it never treats a
// tile as a metre.
// ---------------------------------------------------------------------------

#include <array>
#include <cstdint>
#include <vector>

#include "contracts/core.hpp"
#include "contracts/data.hpp"

namespace nd {

// Storage-space position: integer tile plus a sub-tile offset in tile units
// (1.0 == one tile, docs/SPEC.md §2.2). Not metres.
struct Position {
  Vec3i tile{};
  Vec2f sub{};
};

// Physics-space velocity in METRES per second.
struct Velocity {
  Vec3f v{};
};

// One of the six body tissue layers: skin, fat, muscle, fascia, cartilage,
// bone. `integrity` is 0..1; `thickness_m` is the undamaged thickness.
struct TissueLayer {
  float thickness_m = 0.0f;
  float integrity = 1.0f;
};

// Runtime body part. The six layers are always present, even if thin.
struct BodyPart {
  BodyPartId id = 0;
  BodyPartId parent = 0; // 0 = root
  float size = 1.0f;
  std::array<TissueLayer, 6> tissues{};
  std::uint32_t functions = 0; // mask of BodyFunction values
  bool vital = false;
};

struct Body {
  BodyPlanId plan = 0;
  std::vector<BodyPart> parts;
};

// `depth`/`size` are metres, `bleeding` is blood loss per second (0..1 of the
// total blood volume), `pain` and `infection` are 0..1 severities.
struct Wound {
  WoundType type = WoundType::Blunt;
  BodyPartId part = 0;
  float depth = 0.0f;
  float size = 0.0f;
  float bleeding = 0.0f;
  float pain = 0.0f;
  float infection = 0.0f;
  std::uint32_t created_tick = 0;
};

struct Condition {
  DefId id = 0;
  float severity = 0.0f;          // 0..1
  std::uint32_t expires_tick = 0; // 0 = permanent until treated
};

struct Health {
  float blood = 1.0f;         // 0..1
  float pain = 0.0f;          // 0..1
  float shock = 0.0f;         // 0..1
  float consciousness = 1.0f; // 0..1
  std::vector<Wound> wounds;
  std::vector<Condition> conditions;
};

// Item entity on the ground / in a container. Belt stacks use ItemStack
// (data.hpp) instead. temperature_dk is deci-kelvin, the single engine unit;
// it starts at room temperature and uses kInvalidTemperatureDk when the item is
// outside the thermal simulation.
struct Item {
  DefId def = 0;
  DefId material = 0;
  std::uint8_t quality = 0; // 0..4
  std::uint16_t durability = 0;
  std::uint16_t stack = 1;
  std::uint16_t temperature_dk = kRoomTemperatureDk; // deci-kelvin
  EntityId container = kNoEntity;
};

struct Inventory {
  std::vector<EntityId> items;
};

struct Equipment {
  EntityId weapon = kNoEntity;
  EntityId armor = kNoEntity;
  EntityId helmet = kNoEntity;
  EntityId backpack = kNoEntity;
};

// Sparse relationship edge (max ~32 active per citizen).
// `opinion` is -100..100; `flags` is a bit mask owned by sim.
struct Relationship {
  EntityId other = kNoEntity;
  std::int16_t opinion = 0;
  std::uint8_t flags = 0;
};

} // namespace nd
