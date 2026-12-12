#pragma once

// ---------------------------------------------------------------------------
// contracts/data.hpp
// Stability: FROZEN (docs/CONTRACTS.md §1.1).
//
// Definition records loaded from data/*.json (validated by data/schema/*) and
// stored in immutable registries. `key` strings exist only at the loading/UI
// boundary; hot code uses the stable DefId. DefId 0 is "none".
//
// v0.1 additions (architect task, see docs/CONTRACTS.md):
//   * DefKind + a single generic Registry::def()/find(DefKind, ...) surface;
//   * registry tables for Condition, Thought, Skill, Fluid, Gas, Tool, Event;
//   * RecipeStack so recipes can express items, fluids, gases and materials;
//   * ItemRecord as the explicit side-table type behind ItemStack::record.
// Memory ownership: Registry is a borrowed view over state owned by the data
// module (impl_ never owned by Registry). All def pointers are borrowed const
// pointers valid until the def set is reloaded (never during a tick).
// ---------------------------------------------------------------------------

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <variant>
#include <vector>

#include "contracts/core.hpp"

namespace nd {

// ---------------------------------------------------------------------------
// Shared enumerations and auxiliary ids (declared here per docs/CONTRACTS.md
// §2, "вспомогательные типы").
// ---------------------------------------------------------------------------

using TraitId = std::uint16_t; // stable trait id, registry-assigned

// Registry namespaces. Values are part of the def format and of the registry
// ABI: append before Count, never renumber. One DefKind owns one DefId space.
enum class DefKind : std::uint8_t {
  Material = 0,
  Item = 1,
  Creature = 2,
  Recipe = 3,
  Machine = 4,
  Faction = 5,
  BodyPlan = 6,
  Condition = 7,
  Thought = 8,
  Skill = 9,
  Fluid = 10,
  Gas = 11,
  Tool = 12,
  Event = 13,
  Count = 14,
};

constexpr bool is_valid_def_kind(DefKind kind) noexcept {
  return static_cast<std::uint8_t>(kind) < static_cast<std::uint8_t>(DefKind::Count);
}

// Prefix used by full def keys ("material:steel" -> "material"). Returns an
// empty string for DefKind::Count. Boundary use only (loading, UI, save).
constexpr const char* def_kind_prefix(DefKind kind) noexcept {
  switch (kind) {
  case DefKind::Material:
    return "material";
  case DefKind::Item:
    return "item";
  case DefKind::Creature:
    return "creature";
  case DefKind::Recipe:
    return "recipe";
  case DefKind::Machine:
    return "machine";
  case DefKind::Faction:
    return "faction";
  case DefKind::BodyPlan:
    return "body";
  case DefKind::Condition:
    return "condition";
  case DefKind::Thought:
    return "thought";
  case DefKind::Skill:
    return "skill";
  case DefKind::Fluid:
    return "fluid";
  case DefKind::Gas:
    return "gas";
  case DefKind::Tool:
    return "tool";
  case DefKind::Event:
    return "event";
  case DefKind::Count:
    break;
  }
  return "";
}

// Item taxonomy. Values are part of the def format; append new values before
// Count, never renumber.
enum class ItemCategory : std::uint8_t {
  Misc = 0,
  Weapon = 1,
  Ammo = 2,
  Tool = 3,
  Food = 4,
  Drink = 5,
  Medicine = 6,
  Material = 7,
  Component = 8,
  Container = 9,
  Clothing = 10,
  Armor = 11,
  Fuel = 12,
  Electronics = 13,
  Blueprint = 14,
  Count = 15,
};

// Wound taxonomy (docs/SPEC.md §5.2). Stored in Wound::type.
enum class WoundType : std::uint8_t {
  Blunt = 0,
  Cut = 1,
  Stab = 2,
  Gunshot = 3,
  Burn = 4,
  Frostbite = 5,
  Crush = 6,
  Explosive = 7,
  Bite = 8,
  Acid = 9,
  Count = 10,
};

// Need slots. The order MUST match sim::Needs' byte fields (docs/SPEC.md §6.1).
// Count is also used as "not tied to a need" in ThoughtDef::need.
enum class NeedKind : std::uint8_t {
  Hunger = 0,
  Thirst = 1,
  Sleep = 2,
  Comfort = 3,
  Hygiene = 4,
  Social = 5,
  Fun = 6,
  Safety = 7,
  Count = 8,
};

// Rate at which a need falls, in points of the 0..100 scale per GAME hour.
struct NeedRate {
  NeedKind need = NeedKind::Hunger;
  float per_game_hour = 0.0f;
};

enum class Diet : std::uint8_t {
  Herbivore = 0,
  Carnivore = 1,
  Omnivore = 2,
};

// Body part function bits; BodyPartDef::functions / BodyPart::functions are
// masks of these values.
enum class BodyFunction : std::uint32_t {
  Sight = 1u << 0,
  Hearing = 1u << 1,
  Breathing = 1u << 2,
  Circulation = 1u << 3,
  Digestion = 1u << 4,
  Movement = 1u << 5,
  Grip = 1u << 6,
  Standing = 1u << 7,
  Speech = 1u << 8,
};

enum class ContractKind : std::uint8_t {
  Delivery = 0,
  Escort = 1,
  Purchase = 2,
  Hunt = 3,
  Recon = 4,
  Count = 5,
};

enum class PowerNodeKind : std::uint8_t {
  Generator = 0,
  Battery = 1,
  Substation = 2,
};

// Condition taxonomy (docs/SPEC.md §5.2). Stored in ConditionDef::kind; the
// runtime record is entities::Condition { DefId id; float severity; ... }.
enum class ConditionKind : std::uint8_t {
  Bleeding = 0,
  Pain = 1,
  Shock = 2,
  Infection = 3,
  Necrosis = 4,
  Sepsis = 5,
  Fracture = 6,
  Dislocation = 7,
  Concussion = 8,
  Edema = 9,
  Dehydration = 10,
  Starvation = 11,
  Hypothermia = 12,
  Hyperthermia = 13,
  Poisoning = 14,
  Radiation = 15,
  Addiction = 16,
  MentalBreak = 17,
  Count = 18,
};

// Event scope for EventDef. Values are part of the def format.
enum class EventCategory : std::uint8_t {
  Local = 0,      // one tile / one small group
  Settlement = 1, // player or AI settlement
  Regional = 2,   // world map / faction scale
  Count = 3,
};

// ---------------------------------------------------------------------------
// Defs
// ---------------------------------------------------------------------------

struct MaterialDef {
  DefId id = 0;
  std::string key;      // "material:steel" — boundary only
  std::string name_key; // localization key
  std::string desc_key; // localization key; empty = no description

  float density_kg_m3 = 0.0f;
  float hardness = 0.0f; // dimensionless, 0..~1000
  float tensile_yield_pa = 0.0f;
  float compressive_yield_pa = 0.0f;
  float shear_yield_pa = 0.0f;
  float elastic_modulus_pa = 0.0f;
  float melting_k = 0.0f;
  float boiling_k = 0.0f;
  float ignition_k = 0.0f; // 0 = not flammable
  float conductivity_w_mk = 0.0f;
  float electrical_conductivity = 0.0f; // S/m
  float specific_heat_j_kgk = 0.0f;
  float radioactivity_bq_kg = 0.0f;
  float toxicity = 0.0f;   // dimensionless index
  float value = 0.0f;      // abstract trade value per unit
  std::uint32_t color = 0; // 0xRRGGBB (JSON: "#RRGGBB")
  std::vector<TagId> tags;
};

// One belt/slot stack. 12 bytes is a hard budget: 32 tiles * 4 slots per
// segment = 128 stacks = 1536 bytes per belt segment.
struct ItemStack {
  DefId def = 0;
  DefId material = 0;
  std::uint8_t quality = 0;     // 0..4
  std::uint8_t count = 0;       // 1..255; def's stack_max caps the real value
  std::uint16_t durability = 0; // 0 = no durability tracking
  std::uint32_t record = 0;     // 0 = no history, else 1-based ItemRecord index
};
static_assert(sizeof(ItemStack) == 12, "ItemStack must stay 12 bytes");
static_assert(alignof(ItemStack) == 4, "ItemStack alignment is part of layout");
static_assert(std::is_trivially_copyable_v<ItemStack>,
              "ItemStack is copied by belts and must stay trivially copyable");

// Explicit history record referenced by ItemStack::record.
//
// Ownership/lifetime: records live in a side arena owned by the items module
// (entities), indexed in insertion order. `record` is 1-based; 0 means "no
// record". Records are immutable after insertion and are shared by every copy
// of the stack (belts copy ItemStack by value, not the record payload).
// EntityId is numeric here; validate it against the entity registry before use.
struct ItemRecord {
  DefId recipe = 0;           // producing recipe, 0 = natural/unknown
  EntityId maker = kNoEntity; // crafter/builder, validated before use
  Tick created_tick = 0;
  std::uint16_t origin_site = 0; // worldgen site id, 0 = unknown
};

// One recipe input/output line. Unlike ItemStack this is a definition-time
// structure: it may name items, fluids or gases, and an item may carry a
// material override. `count` is a unit count (not a stack); the loader maps
// JSON `def`/`material` keys to stable ids.
struct RecipeStack {
  DefKind kind = DefKind::Item; // Item, Fluid or Gas (loader-validated)
  DefId def = 0;                // id in the namespace selected by kind
  DefId material = 0;           // item material override; 0 = def default
  std::uint16_t count = 1;      // units, >= 1
};
static_assert(sizeof(RecipeStack) == 8, "RecipeStack stays 8 bytes");
static_assert(alignof(RecipeStack) == 2, "RecipeStack alignment is part of layout");

// Optional stat block referenced from ItemDef. All values are SI unless
// stated otherwise; the JSON field names carry the same units.
struct WeaponDef {
  float damage = 0.0f;
  float penetration = 0.0f; // 0..1
  float accuracy = 0.0f;    // 0..1
  float range_m = 0.0f;
  float fire_rate_per_s = 0.0f; // shots per second (JSON: fire_rate_per_s;
                                // legacy fire_rate accepted in v0 data)
  std::uint16_t magazine = 0;   // rounds
  std::string ammo;             // def key, boundary only ("ammo:762x39")
};

struct FoodDef {
  float calories_kcal = 0.0f;
  float water_ml = 0.0f;
  float spoilage_s = 0.0f; // time to spoil at room temperature
};

// Per-item tool statistics. Named ToolStats to keep ToolDef free for the
// registry-level tool kind (work requirements, recipe tool filters).
struct ToolStats {
  SkillId skill = 0;
  float efficiency = 1.0f; // work-speed multiplier
};

struct ContainerDef {
  float capacity_l = 0.0f;
  std::uint16_t slots = 0;
};

struct ItemDef {
  DefId id = 0;
  std::string key; // "item:rifle_ak"
  std::string name_key;
  std::string desc_key; // empty = no description
  ItemCategory category = ItemCategory::Misc;
  float mass_kg = 0.0f;
  float volume_l = 0.0f;
  std::uint16_t stack_max = 1;
  std::uint16_t max_durability = 0; // 0 = indestructible / not tracked
  std::uint32_t color = 0;          // 0xRRGGBB; 0 = no explicit color
  std::vector<TagId> tags;

  std::optional<WeaponDef> weapon;
  std::optional<FoodDef> food;
  std::optional<ToolStats> tool;
  std::optional<ContainerDef> container;
};

struct CreatureDef {
  DefId id = 0;
  std::string key; // "creature:human"
  std::string name_key;
  std::string desc_key;
  BodyPlanId body = 0;
  float size = 1.0f; // relative body-size multiplier
  std::vector<NeedRate> need_rates;
  std::vector<TraitId> traits;
  Diet diet = Diet::Omnivore;
  float move_speed_m_s = 0.0f;
  std::vector<TagId> tags;
};

struct RecipeDef {
  DefId id = 0;
  std::string key; // "recipe:smelt_steel"
  std::string name_key;
  std::string desc_key;
  std::vector<RecipeStack> inputs;
  std::vector<RecipeStack> outputs;
  float work_seconds = 0.0f;
  float power_w = 0.0f;
  float heat_w = 0.0f;
  SkillId skill = 0;
  std::uint8_t skill_level = 0;
  std::vector<TagId> machine_tags;
};

struct MachineDef {
  DefId id = 0;
  std::string key; // "machine:smelter"
  std::string name_key;
  std::string desc_key;
  Vec3i size{}; // tiles, each axis >= 1
  float power_demand_w = 0.0f;
  float heat_w = 0.0f;
  std::vector<TagId> recipe_tags;
  std::vector<TagId> tags;
};

struct FactionDef {
  DefId id = 0;
  std::string key; // "faction:raiders"
  std::string name_key;
  std::string desc_key;
  std::string archetype;   // "raider_gang"
  float aggression = 0.0f; // 0..1
  float trade = 0.0f;      // 0..1
  std::uint8_t tech_level = 0;
  std::vector<TagId> tags;
};

// Body plan definition ("body:humanoid"). Runtime Body is built from it in
// entities; `id` 0 is reserved and `parent` 0 means the root part.
struct BodyPartDef {
  BodyPartId id = 0;
  BodyPartId parent = 0;
  std::string name_key;
  float size = 1.0f;
  // skin, fat, muscle, fascia, cartilage, bone — order is fixed.
  std::array<float, 6> tissue_thickness_m{};
  std::uint32_t functions = 0; // mask of BodyFunction values
  bool vital = false;
};

struct BodyPlanDef {
  BodyPlanId id = 0;
  std::string key; // "body:humanoid"
  std::string name_key;
  std::string desc_key;
  std::vector<BodyPartDef> parts;
};

// Persistent physical/mental condition. `max_severity` normalizes the runtime
// entities::Condition::severity; `decay_per_hour` is severity units per GAME
// hour (0 = only treatment removes it). `lethal` is a hint for AI/UI; the
// actual death check stays in sim.
struct ConditionDef {
  DefId id = 0;
  std::string key; // "condition:bleeding"
  std::string name_key;
  std::string desc_key;
  ConditionKind kind = ConditionKind::Pain;
  float max_severity = 1.0f;   // > 0; runtime severity is clamped to this
  float decay_per_hour = 0.0f; // severity per game hour, >= 0
  bool lethal = false;
  std::vector<TagId> tags;
};

// Short/long-term thought template. `weight` is the mood delta applied to
// sim::Thought::weight; `decay_per_day` is weight points lost per game day.
// `duration_ticks` seeds sim::Thought::expires_tick (0 = event-scoped).
struct ThoughtDef {
  DefId id = 0;
  std::string key; // "thought:ate_hot_meal"
  std::string name_key;
  std::string desc_key;
  std::int16_t weight = 0;          // -100..100
  float decay_per_day = 0.0f;       // >= 0
  std::uint32_t duration_ticks = 0; // 0 = set by the emitting event
  NeedKind need = NeedKind::Count;  // Count = not tied to a need
  std::vector<TagId> tags;
};

// Skill definition (38 skills, docs/SPEC.md §7.1). `id` is a SkillId; the
// registry indexes skills in their own DefId space (same underlying type).
struct SkillDef {
  SkillId id = 0;
  std::string key; // "skill:mining"
  std::string name_key;
  std::string desc_key;
  std::uint8_t max_level = 20; // level cap; recipes clamp skill_level
  std::vector<TagId> tags;
};

// Liquid definition (10 fluids). Runtime world tiles store a dense per-save
// liquid index (world::Tile::liquid); the data module owns the index <-> DefId
// mapping. All thermal values are SI; viscosity is millipascal-second.
struct FluidDef {
  DefId id = 0;
  std::string key; // "fluid:water"
  std::string name_key;
  std::string desc_key;
  float density_kg_m3 = 1000.0f;
  float viscosity_mpa_s = 1.0f;
  float specific_heat_j_kgk = 4180.0f;
  float thermal_conductivity_w_mk = 0.6f;
  float freezing_k = 273.15f;
  float boiling_k = 373.15f;
  float toxicity = 0.0f;     // 0..1
  float flammability = 0.0f; // 0..1
  std::uint32_t color = 0;   // 0xRRGGBB
  std::vector<TagId> tags;
};

// Gas definition (5 gases). Runtime world tiles store a dense per-save gas
// index (world::Tile::gas); the data module owns the mapping. Density is at
// reference conditions (1 atm, 293.15 K). `ignition_k` 0 = not flammable.
struct GasDef {
  DefId id = 0;
  std::string key; // "gas:methane"
  std::string name_key;
  std::string desc_key;
  float molar_mass_g_mol = 29.0f;
  float density_kg_m3 = 1.2f;
  float ignition_k = 0.0f;
  float toxicity = 0.0f; // 0..1
  bool asphyxiant = false;
  std::uint32_t color = 0; // 0xRRGGBB
  std::vector<TagId> tags;
};

// Registry-level tool kind. Items may carry per-item ToolStats; ToolDef is the
// shared kind used by work requirements and recipe tool filters.
struct ToolDef {
  DefId id = 0;
  std::string key; // "tool:pickaxe"
  std::string name_key;
  std::string desc_key;
  SkillId skill = 0;       // 0 = general purpose
  float efficiency = 1.0f; // work-speed multiplier, > 0
  std::vector<TagId> tags;
};

// History/chronicle event template (200 events). `weight` is the selection
// weight relative to other events of the same category; `cooldown_days` is a
// game-day hint used by the event picker.
struct EventDef {
  DefId id = 0;
  std::string key; // "event:raid"
  std::string name_key;
  std::string desc_key;
  EventCategory category = EventCategory::Local;
  float weight = 1.0f;             // >= 0
  std::uint32_t cooldown_days = 0; // 0 = no cooldown
  std::vector<TagId> tags;
};

// Generic tagged reference returned by Registry::def(). The active alternative
// determines the record type; the pointer is borrowed and never null when the
// optional is engaged.
using DefRef =
    std::variant<const MaterialDef*, const ItemDef*, const CreatureDef*, const RecipeDef*,
                 const MachineDef*, const FactionDef*, const BodyPlanDef*, const ConditionDef*,
                 const ThoughtDef*, const SkillDef*, const FluidDef*, const GasDef*, const ToolDef*,
                 const EventDef*>;

// Immutable registry of the currently loaded def set.
//
// Ownership: the data module owns the opaque Impl; Registry is a borrowed view
// (`impl_` is never owned or freed here). Consumers get borrowed const
// pointers that stay valid until the def set is reloaded (never during a tick).
// Copying a Registry copies the view pointer, not the def set.
class Registry {
public:
  struct Impl; // opaque, defined and owned by the data module

  Registry() noexcept = default;
  explicit constexpr Registry(const Impl* impl) noexcept : impl_(impl) {}

  const MaterialDef* material(DefId id) const;
  const ItemDef* item(DefId id) const;
  const CreatureDef* creature(DefId id) const;
  const RecipeDef* recipe(DefId id) const;
  const MachineDef* machine(DefId id) const;
  const FactionDef* faction(DefId id) const;
  const BodyPlanDef* body_plan(BodyPlanId id) const;
  const ConditionDef* condition(DefId id) const;
  const ThoughtDef* thought(DefId id) const;
  const SkillDef* skill(SkillId id) const;
  const FluidDef* fluid(DefId id) const;
  const GasDef* gas(DefId id) const;
  const ToolDef* tool(DefId id) const;
  const EventDef* event(DefId id) const;

  const TagId* tag(std::string_view key) const;

  // Generic access for tooling (save/editor/mod validation). Returns empty if
  // the id is absent or was registered under a different DefKind. Prefer the
  // typed accessors in hot paths.
  std::optional<DefRef> def(DefKind kind, DefId id) const;

  // Boundary lookup. `key` is a full def key ("material:steel"); returns
  // kInvalidDef if absent. Kept for loaders/tests that already carry a key.
  DefId find(std::string_view key) const;

  // Boundary lookup inside one namespace. `name` is either a bare name
  // ("steel") or a full key of the same kind ("material:steel"); a full key of
  // another kind, an unknown name or an invalid kind returns kInvalidDef.
  DefId find(DefKind kind, std::string_view name) const;

private:
  const Impl* impl_ = nullptr; // borrowed; owned by the data module
};

} // namespace nd
