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
//
// Body model (docs/SPEC.md §5.1, DF-like):
//   * the DEF owns the taxonomy. Category/type/side of a part and the tissue
//     templates live in BodyPartDef (data.hpp); the runtime BodyPart keeps only
//     mutable state and is resolved by BodyPartId through its Body.plan, so the
//     taxonomy is never mirrored here;
//   * tissue layers are a fixed-capacity array plus a live count: a part never
//     allocates inside the tick and BodyPart stays copyable. v0.1 plans supply
//     exactly six layers in the data.hpp order (skin, fat, muscle, fascia,
//     cartilage, bone); `tissue_count` marks the valid prefix and everything at
//     or after it is unused. When data.hpp grows variable per-part layer lists
//     (v0.2), only the count changes — no field is added here.
//
// Wound/Health (docs/SPEC.md §5.2–5.3, DF-like): a wound is localised to one
// body part AND to one tissue layer inside it, and carries the flags that DF
// exposes separately (severed, arterial, nerve damage). Health carries the
// system-level vitals (blood/pain/shock/consciousness plus oxygen, body
// temperature, dizziness, nausea, grime); per-wound data is never duplicated
// there.
// ---------------------------------------------------------------------------

#include <array>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <vector>

#include "contracts/core.hpp"
#include "contracts/data.hpp"

namespace nd {

// Layer capacity and defaults for body parts.
//
// `kDefaultTissueLayerCount` is the number of layers a v0.1 BodyPartDef
// supplies (BodyPartDef::tissue_thickness_m has 6 entries, order fixed by the
// data contract). `kMaxTissueLayers` is only storage capacity: a plan whose
// layer count exceeds it must be rejected by the data loader, never truncated.
inline constexpr std::uint8_t kDefaultTissueLayerCount = 6;
inline constexpr std::size_t kMaxTissueLayers = 8;

// Sentinel for "tissue layer unknown / not localised". Wound::tissue_layer and
// combat::DamageEvent::tissue_layer use it instead of guessing the outermost
// layer; 0 is a valid layer index.
inline constexpr std::uint8_t kNoTissueLayer = 0xFF;

// Core body temperature of a healthy adult, 310.1 K = 36.95 °C, in deci-kelvin
// (the engine-wide temperature unit, core.hpp). This is a STATUS default for
// Health, not a unit definition: deci-kelvin conversion helpers stay in
// core.hpp.
inline constexpr std::uint16_t kBodyTemperatureDk = 3101;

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

// One tissue layer of one body part (skin, fat, muscle, fascia, cartilage,
// bone in the v0.1 data order). `integrity` is 0..1; `thickness_m` is the
// undamaged thickness of this layer in this part.
struct TissueLayer {
  float thickness_m = 0.0f;
  float integrity = 1.0f;
};

// Runtime body part. Layers are always present, even if thin: at least
// `tissue_count` entries of `tissues` are initialised, the rest are unused.
// Category/type/side are def-side (BodyPartDef) and are deliberately absent.
struct BodyPart {
  BodyPartId id = 0;
  BodyPartId parent = 0; // 0 = root
  float size = 1.0f;
  std::array<TissueLayer, kMaxTissueLayers> tissues{}; // valid prefix [0, tissue_count)
  std::uint8_t tissue_count = kDefaultTissueLayerCount;
  std::uint32_t functions = 0; // mask of BodyFunction values
  bool vital = false;
};

struct Body {
  BodyPlanId plan = 0;
  std::vector<BodyPart> parts;
};

// One wound instance on one body part.
//
// Units and ranges:
//   * `depth` — penetration from the part surface, METRES, 0..size;
//   * `size`  — opening/length of the wound, METRES;
//   * `bleeding` — blood volume fraction lost per second (0..1 of total
//     volume), NOT millilitres; `pain` and `infection` are 0..1 severities.
// `tissue_layer` indexes BodyPart::tissues of `part` and names the deepest
// layer the wound reached; kNoTissueLayer means "not localised".
// `severed` = the part is detached/destroyed (DF "severed"); `arterial` = the
// wound opened an artery (bleeding is spurting and materially faster);
// `nerve_damage` is 0..1 loss of the part's motor/sensory function caused by
// this wound.
//
// Fields added after v0.1 are appended at the end so that positional and
// designated aggregate initialization of existing call sites keeps its meaning.
// Wounds live in the SBO hot container (docs/ARCHITECTURE.md §3), so the layout
// stays flat and trivially copyable; sizeof is pinned as a save-format input.
//
// FROZEN (M47-ARCH-01, docs/adr/0017-*.md): sizeof(Wound) == 36 is a save-format
// input and MUST NOT change. No wound-origin/geometry-at-wound-time fields are
// added here: the raw Wound block of sidecar versions v2-v13 is read with this
// exact layout. The snapshot of the wound geometry at the moment of injury
// (`body::WoundOrigin`) and scars (`BodyState::scars`) are module-owned by
// entities/body in src/entities/body/** (health_system.hpp / body_factory.hpp)
// and are never stored in this contract type.
struct Wound {
  WoundType type = WoundType::Blunt;
  BodyPartId part = 0;
  float depth = 0.0f;
  float size = 0.0f;
  float bleeding = 0.0f;
  float pain = 0.0f;
  float infection = 0.0f;
  std::uint32_t created_tick = 0;

  // --- appended: DF-parity fields ---
  std::uint8_t tissue_layer = kNoTissueLayer; // index into BodyPart::tissues
  bool severed = false;
  bool arterial = false;
  float nerve_damage = 0.0f; // 0..1
};
static_assert(std::is_trivially_copyable_v<Wound>,
              "Wound is stored in the SBO wound container and must stay trivially copyable");
static_assert(sizeof(Wound) == 36, "Wound layout is part of the save format");

struct Condition {
  DefId id = 0;
  float severity = 0.0f;          // 0..1
  std::uint32_t expires_tick = 0; // 0 = permanent until treated
};

// System-level vitals of one creature.
//
// All 0..1 fields are normalized severities/multipliers: `blood` is the
// remaining blood volume fraction, `oxygen` the blood oxygenation (falls under
// suffocation/asphyxia), `consciousness`/`shock`/`pain` as in v0.1,
// `dizziness` and `nausea` are symptom severities, `grime` is 0..1 surface dirt
// on the body (it drives infection risk and hygiene thoughts; it does NOT
// replace the Hygiene need of sim, which is behavior-facing).
// `temperature_dk` is the core body temperature in deci-kelvin; it decays
// towards ambient under heat/cold and is never kInvalidTemperatureDk while the
// creature is alive (0 dK is not a living value either).
//
// Ownership of `temperature_dk` (M47-ARCH-01, D-004/D-015, docs/adr/0017):
//   * medical (src/entities/medical/**) may write ONLY inside the fever band
//     [kBodyTemperatureDk=3101, 3120] dK (3120 = default
//     medical::MedicalParams::fever_target_dk). In that band it raises the
//     temperature towards 3120 while infection is above
//     fever_infection_threshold and lets it fall back to 3101 as infection
//     resolves, at explicit 1 dK/tick on the 20 Hz base tick (D-022);
//   * values ABOVE 3120 dK (external overheat from fire/environment) and
//     BELOW 3101 dK (hypothermia) are NOT owned by medical: medical reads them
//     but must leave them unchanged. Ambient drift and external heating belong
//     to the future thermal/environment system (a separate owner).
// Per-wound data lives only in `wounds`; `conditions` holds def-driven
// persistent states (ConditionDef).
struct Health {
  float blood = 1.0f;         // 0..1
  float pain = 0.0f;          // 0..1
  float shock = 0.0f;         // 0..1
  float consciousness = 1.0f; // 0..1
  std::vector<Wound> wounds;
  std::vector<Condition> conditions;

  // --- appended: DF-parity vitals ---
  float oxygen = 1.0f;                               // 0..1
  std::uint16_t temperature_dk = kBodyTemperatureDk; // deci-kelvin
  float dizziness = 0.0f;                            // 0..1
  float nausea = 0.0f;                               // 0..1
  float grime = 0.0f;                                // 0..1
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
