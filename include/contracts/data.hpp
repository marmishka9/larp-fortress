#pragma once

// ---------------------------------------------------------------------------
// contracts/data.hpp
// Stability: PROVISIONAL until the M2 gate (docs/CONTRACTS.md §1.1).
// Before M2 breaking changes are allowed with an architect task + zone rebuild;
// after the M2 gate `data` becomes frozen.
//
// Definition records loaded from data/*.json (validated by data/schema/*) and
// stored in immutable registries. `key` strings exist only at the loading/UI
// boundary; hot code uses the stable DefId. DefId 0 is "none".
//
// v0.2 additions (DF-grounded):
//   * DefKind::Syndrome / Interaction / Plant;
//   * composed body plans (includes[], body-part selectors, tissue templates)
//     with a fast path retained for the standard humanoid plan;
//   * creature attacks/gaits/body-size curve/castes/thermoregulation/abilities;
//   * material phase states, full stress set, reaction classes/products and
//     fluid/gas phase links;
//   * recipes expressed as reagent selectors and probabilistic products;
//   * machine build cost, work location, ports, power/fuel/tool slots;
//   * faction ethics/values/positions/currencies/equipment/sites/religions;
//   * minimal Syndrome/Interaction/Plant defs.
// Memory ownership: Registry is a borrowed view over state owned by the data
// module (impl_ never owned by Registry). All def pointers are borrowed const
// pointers valid until the def set is reloaded (never during a tick).
// ---------------------------------------------------------------------------

#include <array>
#include <cstddef>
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
// Shared enumerations and auxiliary ids.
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
  Syndrome = 14,
  Interaction = 15,
  Plant = 16,
  Count = 17,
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
  case DefKind::Syndrome:
    return "syndrome";
  case DefKind::Interaction:
    return "interaction";
  case DefKind::Plant:
    return "plant";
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

// Physical phase of a material. MaterialDef::phases is indexed by this enum.
enum class MaterialState : std::uint8_t {
  Solid = 0,
  Liquid = 1,
  Gas = 2,
  Powder = 3,
  Count = 4,
};

// One display/density record per phase. `name_key` is a localization key;
// `color` is 0xRRGGBB (JSON "#RRGGBB"); density is kg/m3.
struct MaterialPhase {
  std::string name_key;
  std::uint32_t color = 0;
  float density_kg_m3 = 0.0f;
};

// One stress family (tensile/compressive/shear/torsion/bending/impact).
// Values are Pa for yield/fracture and a relative strain for strain_at_yield.
struct StressProps {
  float yield_pa = 0.0f;
  float fracture_pa = 0.0f;
  float strain_at_yield = 0.0f;
};

// A reaction class is a registry-assigned uint16 (the data module owns the
// mapping from JSON strings like "reaction_class:flux").
struct ReactionProduct {
  std::uint16_t reaction_class = 0;
  DefId material = 0;
};

// Links from a material to the fluid/gas defs used when it melts/boils.
struct PhaseLinks {
  DefId liquid_fluid = 0;
  DefId gas_fluid = 0;
};

enum class EdibleFlag : std::uint8_t {
  Raw = 1u << 0,
  Cooked = 1u << 1,
  Vermin = 1u << 2,
};
using EdibleMask = std::uint8_t;

// ---------------------------------------------------------------------------
// Defs
// ---------------------------------------------------------------------------

struct MaterialDef {
  DefId id = 0;
  std::string key;      // "material:steel" — boundary only
  std::string name_key; // localization key
  std::string desc_key; // localization key; empty = no description

  float density_kg_m3 = 0.0f; // ambient/solid density; see also phases[]
  float hardness = 0.0f;      // dimensionless, 0..~1000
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

  // Stress family. The three yield fields are kept as the required v0.1
  // subset; fracture/strain and the other families are optional and default
  // to zero until content fills them.
  float tensile_yield_pa = 0.0f;
  float compressive_yield_pa = 0.0f;
  float shear_yield_pa = 0.0f;
  float tensile_fracture_pa = 0.0f;
  float compressive_fracture_pa = 0.0f;
  float shear_fracture_pa = 0.0f;
  float tensile_strain_at_yield = 0.0f;
  float compressive_strain_at_yield = 0.0f;
  float shear_strain_at_yield = 0.0f;
  StressProps torsion;
  StressProps bending;
  StressProps impact;

  float max_edge = 0.0f;      // unitless edge sharpness
  float absorption = 0.0f;    // 0..1 liquid absorption
  float heat_damage_k = 0.0f; // 0 = no heat damage threshold
  float cold_damage_k = 0.0f; // 0 = no cold damage threshold
  float fixed_temp_k = 0.0f;  // 0 = natural; otherwise constant temperature

  std::array<MaterialPhase, static_cast<std::size_t>(MaterialState::Count)> phases{};
  std::vector<std::uint16_t> reaction_classes;
  std::vector<ReactionProduct> reaction_products;
  bool rots = false;
  bool miasma = false;
  EdibleMask edible = 0; // mask of EdibleFlag
  PhaseLinks phase_links;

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

// One simple input/output line. Kept for build costs and economy; recipes
// themselves use ReagentSelector/ProductDef below.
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

// ---------------------------------------------------------------------------
// Body plans (DF-like composition + tissue templates)
// ---------------------------------------------------------------------------

using BodyPartCategoryId = std::uint16_t; // registry-assigned; 0 = none
using BodyPartTypeId = std::uint16_t;     // registry-assigned; 0 = none

enum class BodyPartSide : std::uint8_t {
  None = 0,
  Left = 1,
  Right = 2,
  Center = 3,
};

enum class BodyPartPosition : std::uint8_t {
  None = 0,
  Above = 1,
  Below = 2,
  Front = 3,
  Back = 4,
  Embedded = 5,
  Internal = 6,
  Socket = 7,
  Aperture = 8,
};

enum class BodyPartRelation : std::uint16_t {
  None = 0,
  ConnectsToParent = 1u << 0,
  ConnectsToCategory = 1u << 1,
  Contains = 1u << 2,
  AttachedTo = 1u << 3,
  Grasp = 1u << 4,
  Stance = 1u << 5,
  Thought = 1u << 6,
  Sight = 1u << 7,
  Smell = 1u << 8,
  Breathe = 1u << 9,
  Circulation = 1u << 10,
  Nervous = 1u << 11,
  Skeleton = 1u << 12,
  Digit = 1u << 13,
  Small = 1u << 14,
};
using BodyPartRelationMask = std::uint16_t;

enum class TissueShape : std::uint8_t {
  Layer = 0,
  Strands = 1,
  Scales = 2,
  Feathers = 3,
  Count = 4,
};

enum class TissueFlag : std::uint16_t {
  Vascular = 1u << 0,
  Pain = 1u << 1,
  Insulation = 1u << 2,
  Structural = 1u << 3,
  Functional = 1u << 4,
  Connects = 1u << 5,
  Cosmetic = 1u << 6,
  Settable = 1u << 7,
  Splintable = 1u << 8,
};
using TissueFlagMask = std::uint16_t;

// One tissue layer of a body part. `tissue_template` is a registry-assigned
// tissue-template id (0 = anonymous layer); `material` overrides the template
// material; `thickness_relative` is relative to the part's relative_size.
struct TissueTemplateRef {
  DefId tissue_template = 0;
  DefId material = 0;
  float thickness_relative = 1.0f;
  std::uint8_t order = 0;
  TissueShape shape = TissueShape::Layer;
  TissueFlagMask flags = 0;
};

struct BodyPartDef {
  BodyPartId id = 0;
  BodyPartId parent = 0; // 0 = root
  std::string name_key;
  BodyPartCategoryId category = 0;
  BodyPartTypeId type = 0;
  BodyPartSide side = BodyPartSide::None;
  BodyPartPosition position = BodyPartPosition::None;
  BodyPartRelationMask relations = 0;
  float relative_size = 1.0f;
  std::vector<TissueTemplateRef> tissues;

  // Fast path for the standard humanoid plan: when has_fast_tissues is true,
  // the six thicknesses are skin, fat, muscle, fascia, cartilage, bone and the
  // builder may use this array instead of walking `tissues`.
  std::array<float, 6> fast_tissue_thickness_m{};
  bool has_fast_tissues = false;

  std::uint32_t functions = 0; // mask of BodyFunction values
  bool vital = false;
};

struct BodyPlanDef {
  BodyPlanId id = 0;
  std::string key; // "body:humanoid"
  std::string name_key;
  std::string desc_key;
  std::vector<BodyPlanId> includes; // composed plans, loaded before this one
  std::vector<BodyPartDef> parts;
};

// ---------------------------------------------------------------------------
// Creatures
// ---------------------------------------------------------------------------

enum class BodySelectorBy : std::uint8_t {
  Part = 0,
  Category = 1,
  Type = 2,
};

// Selects the target body part(s) of an attack/syndrome effect.
struct BodyPartSelector {
  BodySelectorBy by = BodySelectorBy::Category;
  BodyPartId part = 0;
  BodyPartCategoryId category = 0;
  BodyPartTypeId type = 0;
};

enum class AttackPriority : std::uint8_t {
  Main = 0,
  Second = 1,
  Third = 2,
};

enum class AttackFlag : std::uint16_t {
  Edge = 1u << 0,
  Latch = 1u << 1,
  NoMulti = 1u << 2,
};
using AttackFlagMask = std::uint16_t;

struct AttackInject {
  DefId material = 0;
  MaterialState state = MaterialState::Liquid;
  std::uint16_t amount = 0; // units, interpretation by the material
  std::uint8_t pct = 0;     // 0..100 chance to inject on hit
};

struct CreatureAttack {
  std::string verb;        // "bite" — boundary localization fallback
  std::string verb_plural; // "bites"
  SkillId skill = 0;
  BodyPartSelector selector;
  std::uint8_t contact_pct = 100;
  std::uint8_t penetration_pct = 100;
  std::uint8_t prepare_ticks = 0;
  std::uint8_t recover_ticks = 0;
  AttackPriority priority = AttackPriority::Main;
  AttackFlagMask flags = 0;
  float velocity_mod = 1.0f;
  std::optional<AttackInject> inject;
};

enum class GaitKind : std::uint8_t {
  Walk = 0,
  Run = 1,
  Sprint = 2,
  Crawl = 3,
  Climb = 4,
  Swim = 5,
  Fly = 6,
  Count = 7,
};

// Six speeds (m/s) in DF-like order: walk, run, sprint, crawl, climb, swim.
// Unused entries are 0; flyers use walk/run/sprint for flight.
struct GaitDef {
  GaitKind kind = GaitKind::Walk;
  std::array<float, 6> speed_m_s{};
};

struct BodySizePoint {
  std::uint16_t year = 0;
  std::uint16_t day = 0;
  float size = 1.0f; // relative body volume
};

struct CasteDef {
  DefId id = 0; // registry-assigned caste id, 0 = default
  std::string key;
  std::string name_key;
  bool male = false;
  bool female = false;
  float size_multiplier = 1.0f;
  std::vector<TraitId> traits;
};

// Named creature abilities. These are explicit enum values, not TagIds, so
// hot code can branch on them without registry lookups.
enum class CreatureAbility : std::uint8_t {
  Fly = 0,
  Swim = 1,
  Amphibious = 2,
  Climb = 3,
  Web = 4,
  FireImmune = 5,
  Venom = 6,
  Echolocation = 7,
  Count = 8,
};

// Deci-kelvin comfort band; min <= max. 0/0 = not specified.
struct TemperatureBand {
  std::uint16_t min_dk = 0;
  std::uint16_t max_dk = 0;
};

struct VisionDef {
  float range_m = 0.0f;
  float low_light_m = 0.0f; // 0 = no low-light vision
};

enum class BreathMedium : std::uint8_t {
  Air = 0,
  Water = 1,
};

struct BreathDef {
  BreathMedium medium = BreathMedium::Air;
  float capacity_l = 0.0f;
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

  std::vector<CreatureAttack> attacks;
  std::vector<GaitDef> gaits;
  std::vector<BodySizePoint> body_size_curve;
  std::uint16_t max_age = 0; // years
  std::vector<CasteDef> castes;
  std::uint16_t homeotherm_dk = 0; // 0 = ectotherm
  TemperatureBand comfort_band_dk;
  VisionDef vision;
  BreathDef breath;
  std::vector<CreatureAbility> abilities;
  std::vector<TagId> tags;
};

// ---------------------------------------------------------------------------
// Recipes
// ---------------------------------------------------------------------------

// Reagent selector. `count` is a unit count. At most one of the narrow
// selectors is set; the loader validates and normalizes them.
struct ReagentSelector {
  DefKind kind = DefKind::Item; // Item, Fluid, Gas, Material
  DefId def = 0;
  DefId material = 0;
  TagId tag = 0;
  std::uint16_t reaction_class = 0;
  std::uint16_t body_component = 0; // BodyPartCategoryId/TypeId
  DefId contains = 0;               // required contained item/material
  std::uint16_t count = 1;
  bool empty = false;
  bool unrotten = false;
  bool has_edge = false;
  bool preserve = false;
};

enum class ProductUnits : std::uint8_t {
  Count = 0,
  Milliliters = 1,
  Liters = 2,
  Grams = 3,
};

struct ProductDef {
  std::uint8_t probability_pct = 100; // 0..100
  std::uint16_t count = 1;
  DefKind kind = DefKind::Item;
  DefId def = 0;
  DefId material = 0;
  std::uint8_t from_reagent = 0; // 1-based input index; 0 = not from input
  bool to_container = false;
  ProductUnits units = ProductUnits::Count;
};

struct RecipeDef {
  DefId id = 0;
  std::string key; // "recipe:smelt_steel"
  std::string name_key;
  std::string desc_key;
  std::vector<ReagentSelector> inputs;
  std::vector<ProductDef> outputs;
  std::vector<ProductDef> byproducts;
  bool fuel = false;
  std::vector<DefId> tools; // required ToolDef ids
  float heat_required_k = 0.0f;
  std::vector<TagId> categories;
  float work_seconds = 0.0f;
  float power_w = 0.0f;
  float heat_w = 0.0f;
  SkillId skill = 0;
  std::uint8_t skill_level = 0;
  std::vector<TagId> machine_tags;
};

// ---------------------------------------------------------------------------
// Machines
// ---------------------------------------------------------------------------

enum class MachinePortKind : std::uint8_t {
  Item = 0,
  Fluid = 1,
  Gas = 2,
};

struct MachinePort {
  Vec3i direction{}; // relative tile offset from the machine origin
  MachinePortKind kind = MachinePortKind::Item;
  float capacity = 0.0f; // items/units or litres, by kind
  std::vector<TagId> filter_tags;
};

struct MachineDef {
  DefId id = 0;
  std::string key; // "machine:smelter"
  std::string name_key;
  std::string desc_key;
  Vec3i size{}; // tiles, each axis >= 1
  std::vector<RecipeStack> build_cost;
  std::uint32_t build_labor = 0; // work units at the base work rate
  SkillId build_skill = 0;
  Vec3i work_location{}; // relative tile offset of the worker spot
  float power_produce_w = 0.0f;
  float power_demand_w = 0.0f;
  float heat_w = 0.0f;
  std::uint16_t operating_temp_dk = 0; // 0 = ambient
  std::int16_t fuel_slot = -1;         // -1 = no fuel slot
  std::uint8_t tool_slots = 0;
  std::vector<MachinePort> ports;
  std::vector<SkillId> allowed_skills;
  std::uint16_t queue = 0; // max queued orders, 0 = unlimited
  std::vector<TagId> recipe_tags;
  std::vector<TagId> tags;
};

// ---------------------------------------------------------------------------
// Factions
// ---------------------------------------------------------------------------

enum class FactionSuccession : std::uint8_t {
  Appointment = 0,
  Inheritance = 1,
  Election = 2,
  Trial = 3,
  Count = 4,
};

enum class FactionResponsibility : std::uint16_t {
  None = 0,
  Leadership = 1u << 0,
  Military = 1u << 1,
  Trade = 1u << 2,
  Justice = 1u << 3,
  Diplomacy = 1u << 4,
  Religion = 1u << 5,
  Labor = 1u << 6,
  Research = 1u << 7,
};
using FactionResponsibilityMask = std::uint16_t;

struct FactionPosition {
  std::uint16_t number = 1; // how many holders
  FactionSuccession succession = FactionSuccession::Appointment;
  FactionResponsibilityMask responsibilities = 0;
  std::uint16_t appointed_by = 0; // position index, 0 = none
  bool squad = false;             // position also defines a squad slot
  std::vector<TagId> requirements;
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

  std::vector<std::uint16_t> ethics; // registry-assigned ethic ids
  std::vector<std::uint16_t> values; // registry-assigned value ids
  std::vector<FactionPosition> positions;
  std::vector<DefId> currencies; // ItemDef ids
  // JobKind values from sim.hpp, kept as uint16 to avoid a data -> sim
  // dependency. 0 = none.
  std::vector<std::uint16_t> permitted_jobs;
  std::vector<RecipeStack> equipment;
  std::vector<std::uint16_t> sites;     // worldgen site ids
  std::vector<std::uint16_t> biomes;    // registry-assigned biome ids
  std::vector<std::uint16_t> religions; // registry-assigned religion ids
  std::uint32_t max_pop = 1000;
  std::vector<TagId> tags;
};

// ---------------------------------------------------------------------------
// Conditions, thoughts, skills, fluids, gases, tools, events
// ---------------------------------------------------------------------------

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

struct SkillDef {
  SkillId id = 0;
  std::string key; // "skill:mining"
  std::string name_key;
  std::string desc_key;
  std::uint8_t max_level = 20; // level cap; recipes clamp skill_level
  std::vector<TagId> tags;
};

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

struct ToolDef {
  DefId id = 0;
  std::string key; // "tool:pickaxe"
  std::string name_key;
  std::string desc_key;
  SkillId skill = 0;       // 0 = general purpose
  float efficiency = 1.0f; // work-speed multiplier, > 0
  std::vector<TagId> tags;
};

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

// ---------------------------------------------------------------------------
// Syndrome / interaction / plant (DF-grounded, minimal)
// ---------------------------------------------------------------------------

enum class SyndromeRoute : std::uint8_t {
  Injected = 1u << 0,
  Inhaled = 1u << 1,
  Ingested = 1u << 2,
  Contact = 1u << 3,
};
using SyndromeRouteMask = std::uint8_t;

struct SyndromeEffect {
  DefId condition = 0;       // ConditionDef id
  std::uint8_t severity = 0; // 0..100
  std::uint8_t probability_pct = 100;
  std::uint32_t start_ticks = 0;
  std::uint32_t peak_ticks = 0;
  std::uint32_t end_ticks = 0; // 0 = never ends
  bool resistable = false;
  bool size_dilutes = false;
  BodyPartSelector body_selector;
};

struct SyndromeDef {
  DefId id = 0;
  std::string key; // "syndrome:spider_bite"
  std::string name_key;
  std::string desc_key;
  SyndromeRouteMask routes = 0;
  std::vector<DefId> immune_creatures;
  std::vector<std::uint16_t> immune_classes; // registry-assigned class ids
  std::uint32_t dose = 0;
  std::vector<SyndromeEffect> effects;
  std::vector<TagId> tags;
};

enum class InteractionSource : std::uint8_t {
  CreatureAction = 0,
  Count = 1,
};

enum class InteractionEffect : std::uint8_t {
  Clean = 0,
  Contact = 1,
  MaterialEmission = 2,
  Hide = 3,
  Count = 4,
};

struct InteractionTarget {
  std::uint8_t role = 0; // 0 = A, 1 = B, ...
  DefKind kind = DefKind::Creature;
  std::uint16_t location = 0; // registry-assigned location/context id
  bool manual_input = false;
};

struct InteractionDef {
  DefId id = 0;
  std::string key; // "interaction:pet_animal"
  std::string name_key;
  std::string desc_key;
  InteractionSource source = InteractionSource::CreatureAction;
  std::vector<InteractionTarget> targets;
  InteractionEffect effect = InteractionEffect::Contact;
  std::vector<TagId> tags;
};

enum class SeasonFlag : std::uint8_t {
  Spring = 1u << 0,
  Summer = 1u << 1,
  Autumn = 1u << 2,
  Winter = 1u << 3,
};
using SeasonMask = std::uint8_t;

struct PlantGrowth {
  std::uint8_t stage = 0;
  std::uint32_t grow_ticks = 0;
  DefId item = 0;     // harvest item, 0 = none
  DefId material = 0; // plant material for this stage, 0 = default
};

struct PlantSeed {
  DefId item = 0;
  std::uint16_t amount = 1;
  SkillId skill = 0; // 0 = no skill gate
};

struct PlantDef {
  DefId id = 0;
  std::string key; // "plant:plump_helmet"
  std::string name_key;
  std::string desc_key;
  std::vector<PlantGrowth> growths;
  SeasonMask seasons = 0;
  std::vector<std::uint16_t> biomes; // registry-assigned biome ids
  std::vector<PlantSeed> seeds;
  std::vector<RecipeStack> byproducts;
  std::vector<TagId> tags;
};

// Generic tagged reference returned by Registry::def(). The active alternative
// determines the record type; the pointer is borrowed and never null when the
// optional is engaged.
using DefRef =
    std::variant<const MaterialDef*, const ItemDef*, const CreatureDef*, const RecipeDef*,
                 const MachineDef*, const FactionDef*, const BodyPlanDef*, const ConditionDef*,
                 const ThoughtDef*, const SkillDef*, const FluidDef*, const GasDef*, const ToolDef*,
                 const EventDef*, const SyndromeDef*, const InteractionDef*, const PlantDef*>;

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
  const SyndromeDef* syndrome(DefId id) const;
  const InteractionDef* interaction(DefId id) const;
  const PlantDef* plant(DefId id) const;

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
