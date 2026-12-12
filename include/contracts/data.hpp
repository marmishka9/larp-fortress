#pragma once

// ---------------------------------------------------------------------------
// contracts/data.hpp
// Stability: FROZEN (docs/CONTRACTS.md §1.1).
//
// Definition records loaded from data/*.json (validated by data/schema/*) and
// stored in immutable registries. `key` strings exist only at the loading/UI
// boundary; hot code uses the stable DefId. DefId 0 is "none".
// ---------------------------------------------------------------------------

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

#include "contracts/core.hpp"

namespace nd {

// ---------------------------------------------------------------------------
// Shared enumerations and auxiliary ids (declared here per docs/CONTRACTS.md
// §2, "вспомогательные типы").
// ---------------------------------------------------------------------------

using TraitId = std::uint16_t;  // stable trait id, registry-assigned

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

// ---------------------------------------------------------------------------
// Defs
// ---------------------------------------------------------------------------

struct MaterialDef {
  DefId id = 0;
  std::string key;       // "material:steel" — boundary only
  std::string name_key;  // localization key

  float density_kg_m3 = 0.0f;
  float hardness = 0.0f;             // dimensionless, 0..~1000
  float tensile_yield_pa = 0.0f;
  float compressive_yield_pa = 0.0f;
  float shear_yield_pa = 0.0f;
  float elastic_modulus_pa = 0.0f;
  float melting_k = 0.0f;
  float boiling_k = 0.0f;
  float ignition_k = 0.0f;           // 0 = not flammable
  float conductivity_w_mk = 0.0f;
  float electrical_conductivity = 0.0f;  // S/m
  float specific_heat_j_kgk = 0.0f;
  float radioactivity_bq_kg = 0.0f;
  float toxicity = 0.0f;             // dimensionless index
  float value = 0.0f;                // abstract trade value per unit
  std::uint32_t color = 0;           // 0xRRGGBB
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
  std::uint32_t record = 0;     // 0 = no history, else ItemRecord index
};
static_assert(sizeof(ItemStack) == 12, "ItemStack must stay 12 bytes");
static_assert(alignof(ItemStack) == 4, "ItemStack alignment is part of layout");
static_assert(std::is_trivially_copyable_v<ItemStack>,
              "ItemStack is copied by belts and must stay trivially copyable");

// Optional stat blocks referenced from ItemDef. All values are SI unless
// stated otherwise; the JSON field names carry the same units.
struct WeaponDef {
  float damage = 0.0f;
  float penetration = 0.0f;    // 0..1
  float accuracy = 0.0f;       // 0..1
  float range_m = 0.0f;
  float fire_rate_per_s = 0.0f;  // shots per second (JSON: fire_rate_per_s;
                                 // legacy fire_rate accepted in v0 data)
  std::uint16_t magazine = 0;    // rounds
  std::string ammo;              // def key, boundary only ("ammo:762x39")
};

struct FoodDef {
  float calories_kcal = 0.0f;
  float water_ml = 0.0f;
  float spoilage_s = 0.0f;  // time to spoil at room temperature
};

struct ToolDef {
  SkillId skill = 0;
  float efficiency = 1.0f;  // work-speed multiplier
};

struct ContainerDef {
  float capacity_l = 0.0f;
  std::uint16_t slots = 0;
};

struct ItemDef {
  DefId id = 0;
  std::string key;       // "item:rifle_ak"
  std::string name_key;
  ItemCategory category = ItemCategory::Misc;
  float mass_kg = 0.0f;
  float volume_l = 0.0f;
  std::uint16_t stack_max = 1;
  std::uint16_t max_durability = 0;  // 0 = indestructible / not tracked
  std::vector<TagId> tags;

  std::optional<WeaponDef> weapon;
  std::optional<FoodDef> food;
  std::optional<ToolDef> tool;
  std::optional<ContainerDef> container;
};

struct CreatureDef {
  DefId id = 0;
  std::string key;  // "creature:human"
  std::string name_key;
  BodyPlanId body = 0;
  float size = 1.0f;              // relative body-size multiplier
  std::vector<NeedRate> need_rates;
  std::vector<TraitId> traits;
  Diet diet = Diet::Omnivore;
  float move_speed_m_s = 0.0f;
};

struct RecipeDef {
  DefId id = 0;
  std::string key;  // "recipe:smelt_steel"
  std::string name_key;
  std::vector<ItemStack> inputs;
  std::vector<ItemStack> outputs;
  float work_seconds = 0.0f;
  float power_w = 0.0f;
  float heat_w = 0.0f;
  SkillId skill = 0;
  std::uint8_t skill_level = 0;
  std::vector<TagId> machine_tags;
};

struct MachineDef {
  DefId id = 0;
  std::string key;  // "machine:smelter"
  std::string name_key;
  Vec3i size{};  // tiles, each axis >= 1
  float power_demand_w = 0.0f;
  float heat_w = 0.0f;
  std::vector<TagId> recipe_tags;
  std::vector<TagId> tags;
};

struct FactionDef {
  DefId id = 0;
  std::string key;  // "faction:raiders"
  std::string name_key;
  std::string archetype;  // "raider_gang"
  float aggression = 0.0f;  // 0..1
  float trade = 0.0f;       // 0..1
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
  std::uint32_t functions = 0;  // mask of BodyFunction values
  bool vital = false;
};

struct BodyPlanDef {
  BodyPlanId id = 0;
  std::string key;  // "body:humanoid"
  std::string name_key;
  std::vector<BodyPartDef> parts;
};

// Immutable registry of the currently loaded def set. Owned by the data
// module; consumers get borrowed const pointers that stay valid until the def
// set is reloaded (never during a tick).
struct Registry {
  const MaterialDef* material(DefId id) const;
  const ItemDef* item(DefId id) const;
  const CreatureDef* creature(DefId id) const;
  const RecipeDef* recipe(DefId id) const;
  const MachineDef* machine(DefId id) const;
  const FactionDef* faction(DefId id) const;
  const BodyPlanDef* body_plan(BodyPlanId id) const;
  const TagId* tag(std::string_view key) const;

  // Boundary lookup: "material:steel" -> DefId, kInvalidDef if absent.
  DefId find(std::string_view key) const;
};

}  // namespace nd
