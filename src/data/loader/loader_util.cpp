#include "loader_internal.hpp"

#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "tag_table.hpp"

namespace nd::data::loader_detail {

namespace {

std::optional<DefKind> kind_from_key(std::string_view full_key) {
  const auto colon = full_key.find(':');
  const std::string_view prefix =
      colon == std::string_view::npos ? full_key : full_key.substr(0, colon);
  for (std::size_t index = 0; index < kKindCount; ++index) {
    const auto kind = static_cast<DefKind>(index);
    if (prefix == def_kind_prefix(kind)) {
      return kind;
    }
  }
  return std::nullopt;
}

bool array_of_strings(JsonFields& fields, std::string_view name, std::vector<std::string>& out,
                      bool required) {
  if (!fields.has(name)) {
    if (required) {
      fields.error(name, "missing required array");
    }
    return !required;
  }
  simdjson::dom::array array;
  if (!fields.array(name, array, false)) {
    return false;
  }
  out.clear();
  out.reserve(array.size());
  for (const simdjson::dom::element item : array) {
    std::string_view text;
    if (item.get_string().get(text) != simdjson::SUCCESS) {
      fields.error(name, "expected array of strings");
      return false;
    }
    out.emplace_back(text);
  }
  return true;
}

} // namespace

// ---------------------------------------------------------------------------
// InternTable / IdIndex
// ---------------------------------------------------------------------------

std::uint16_t InternTable::intern(std::string_view key) {
  if (key.empty()) {
    return 0;
  }
  if (const auto it = ids.find(key); it != ids.end()) {
    return it->second;
  }
  constexpr auto kMaxId = std::numeric_limits<std::uint16_t>::max();
  if (names.size() >= static_cast<std::size_t>(kMaxId)) {
    return 0;
  }
  const auto id = static_cast<std::uint16_t>(names.size() + 1);
  names.emplace_back(key);
  ids.emplace(names.back(), id);
  return id;
}

std::uint16_t InternTable::find(std::string_view key) const {
  const auto it = ids.find(key);
  return it == ids.end() ? 0 : it->second;
}

DefId IdIndex::find(std::string_view full_key) const {
  const auto it = ids.find(full_key);
  return it == ids.end() ? kInvalidDef : it->second;
}

// ---------------------------------------------------------------------------
// Общие чтения
// ---------------------------------------------------------------------------

bool read_tags(JsonFields& fields, TagTable& tags, std::string_view name, std::vector<TagId>& out,
               bool required) {
  std::vector<std::string> keys;
  if (!array_of_strings(fields, name, keys, required)) {
    return false;
  }
  out.reserve(keys.size());
  for (const std::string& key : keys) {
    const TagId id = tags.intern(key);
    if (id == TagTable::kNoTag && !key.empty()) {
      fields.error(name, "tag table overflow");
      return false;
    }
    if (id == TagTable::kNoTag) {
      fields.error(name, "empty tag");
      return false;
    }
    out.push_back(id);
  }
  return true;
}

bool read_string_array(JsonFields& fields, std::string_view name, std::vector<std::string>& out,
                       bool required) {
  return array_of_strings(fields, name, out, required);
}

bool read_interned(JsonFields& fields, std::string_view name, InternTable& table,
                   std::vector<std::uint16_t>& out, bool required) {
  std::vector<std::string> keys;
  if (!array_of_strings(fields, name, keys, required)) {
    return false;
  }
  out.reserve(keys.size());
  for (const std::string& key : keys) {
    const std::uint16_t id = table.intern(key);
    if (id == 0) {
      fields.error(name, "registry id space exhausted for '" + key + "'");
      return false;
    }
    out.push_back(id);
  }
  return true;
}

DefId resolve_ref(JsonFields& fields, const IdIndex& ids, std::string_view field,
                  std::string_view full_key, std::optional<DefKind> kind, bool fail_on_unresolved) {
  if (full_key.empty()) {
    return kInvalidDef;
  }
  if (kind.has_value()) {
    const auto actual = kind_from_key(full_key);
    if (!actual.has_value() || *actual != *kind) {
      std::string message = "reference '";
      message.append(full_key);
      message.append("' is not a ");
      message.append(def_kind_prefix(*kind));
      if (fail_on_unresolved) {
        fields.error(field, std::move(message));
      } else {
        fields.warn(field, std::move(message));
      }
      return kInvalidDef;
    }
  }
  const DefId id = ids.find(full_key);
  if (id == kInvalidDef) {
    std::string message = "unknown reference '";
    message.append(full_key);
    message.push_back('\'');
    if (fail_on_unresolved) {
      fields.error(field, std::move(message));
    } else {
      fields.warn(field, std::move(message));
    }
  }
  return id;
}

bool read_def_refs(JsonFields& fields, const IdIndex& ids, std::string_view name, DefKind kind,
                   std::vector<DefId>& out, bool required, bool fail_on_unresolved) {
  std::vector<std::string> keys;
  if (!array_of_strings(fields, name, keys, required)) {
    return false;
  }
  out.reserve(keys.size());
  for (const std::string& key : keys) {
    const DefId id = resolve_ref(fields, ids, name, key, kind, fail_on_unresolved);
    out.push_back(id);
  }
  return true;
}

DefId read_def_ref(JsonFields& fields, const IdIndex& ids, std::string_view name, DefKind kind,
                   bool required, bool fail_on_unresolved) {
  std::string key;
  if (!fields.string(name, key, required)) {
    return kInvalidDef;
  }
  if (key.empty()) {
    return kInvalidDef;
  }
  return resolve_ref(fields, ids, name, key, kind, fail_on_unresolved);
}

bool read_vec3i(JsonFields& fields, std::string_view name, Vec3i& out, bool required) {
  if (!fields.has(name)) {
    if (required) {
      fields.error(name, "missing required [x, y, z]");
    }
    return !required;
  }
  simdjson::dom::array array;
  if (!fields.array(name, array, false)) {
    return false;
  }
  if (array.size() != 3) {
    fields.error(name, "expected exactly 3 integers");
    return false;
  }
  std::int64_t values[3] = {0, 0, 0};
  std::size_t index = 0;
  for (const simdjson::dom::element item : array) {
    std::int64_t parsed = 0;
    if (item.get_int64().get(parsed) != simdjson::SUCCESS) {
      fields.error(name, "expected exactly 3 integers");
      return false;
    }
    values[index++] = parsed;
  }
  out = Vec3i{static_cast<std::int16_t>(std::clamp<std::int64_t>(values[0], -32768, 32767)),
              static_cast<std::int16_t>(std::clamp<std::int64_t>(values[1], -32768, 32767)),
              static_cast<std::int16_t>(std::clamp<std::int64_t>(values[2], -32768, 32767))};
  return true;
}

bool read_recipe_stack(JsonFields& fields, const IdIndex& ids, RecipeStack& out,
                       bool fail_on_unresolved) {
  std::string kind_key;
  if (!fields.string("kind", kind_key, false)) {
    return false;
  }
  if (!kind_key.empty()) {
    if (kind_key == "item") {
      out.kind = DefKind::Item;
    } else if (kind_key == "fluid") {
      out.kind = DefKind::Fluid;
    } else if (kind_key == "gas") {
      out.kind = DefKind::Gas;
    } else if (kind_key == "material") {
      out.kind = DefKind::Material;
    } else {
      fields.error("kind", "expected item|fluid|gas|material");
      return false;
    }
  }
  std::string def_key;
  if (!fields.string("def", def_key, true)) {
    return false;
  }
  out.def = resolve_ref(fields, ids, "def", def_key, out.kind, fail_on_unresolved);
  std::string material_key;
  if (!fields.string("material", material_key, false)) {
    return false;
  }
  if (!material_key.empty()) {
    out.material =
        resolve_ref(fields, ids, "material", material_key, DefKind::Material, fail_on_unresolved);
  }
  std::int64_t count = 1;
  if (!fields.integer("count", count, false)) {
    return false;
  }
  out.count = as_u16(count == 0 ? 1 : count);
  return true;
}

bool read_recipe_stacks(JsonFields& fields, const IdIndex& ids, std::string_view name,
                        std::vector<RecipeStack>& out, bool required, bool fail_on_unresolved) {
  if (!fields.has(name)) {
    if (required) {
      fields.error(name, "missing required array");
    }
    return !required;
  }
  simdjson::dom::array array;
  if (!fields.array(name, array, false)) {
    return false;
  }
  out.reserve(array.size());
  std::size_t index = 0;
  for (const simdjson::dom::element item : array) {
    simdjson::dom::object object;
    if (item.get_object().get(object) != simdjson::SUCCESS) {
      fields.error(std::string(name) + "[" + std::to_string(index) + "]", "expected object");
      return false;
    }
    JsonFields nested = fields.indexed(name, index, object);
    RecipeStack stack;
    if (!read_recipe_stack(nested, ids, stack, fail_on_unresolved)) {
      return false;
    }
    out.push_back(stack);
    ++index;
  }
  return true;
}

bool read_body_selector(JsonFields& fields, LoadContext& context, std::string_view name,
                        BodyPartSelector& out) {
  simdjson::dom::object selector;
  if (!fields.object(name, selector, true)) {
    return false;
  }
  JsonFields nested = fields.child(name, selector);
  bool ok = true;

  std::string by;
  if (!nested.string("by", by, true)) {
    ok = false;
  } else if (const auto parsed = parse_body_selector(by)) {
    out.by = *parsed;
  } else {
    nested.error("by", "unknown selector kind '" + by + "'");
    ok = false;
  }

  std::int64_t part = 0;
  if (!nested.integer("part", part, false)) {
    ok = false;
  } else if (part > 0) {
    out.part = as_u16(part);
  }

  std::string key;
  if (!nested.string("category", key, false)) {
    ok = false;
  } else if (!key.empty()) {
    out.category = context.body_categories.intern(key);
  }
  if (!nested.string("type", key, false)) {
    ok = false;
  } else if (!key.empty()) {
    out.type = context.body_types.intern(key);
  }
  return ok;
}

// ---------------------------------------------------------------------------
// Приведения чисел
// ---------------------------------------------------------------------------

std::uint8_t as_u8(std::int64_t value) {
  return static_cast<std::uint8_t>(std::clamp<std::int64_t>(value, 0, 255));
}
std::uint16_t as_u16(std::int64_t value) {
  return static_cast<std::uint16_t>(std::clamp<std::int64_t>(value, 0, 65535));
}
std::uint32_t as_u32(std::int64_t value) {
  return static_cast<std::uint32_t>(std::clamp<std::int64_t>(value, 0, 0xFFFF'FFFFLL));
}
std::int16_t as_i16(std::int64_t value) {
  return static_cast<std::int16_t>(std::clamp<std::int64_t>(value, -32768, 32767));
}

// ---------------------------------------------------------------------------
// Перечисления
// ---------------------------------------------------------------------------

std::optional<ItemCategory> parse_item_category(std::string_view value) {
  if (value == "misc")
    return ItemCategory::Misc;
  if (value == "weapon")
    return ItemCategory::Weapon;
  if (value == "ammo")
    return ItemCategory::Ammo;
  if (value == "tool")
    return ItemCategory::Tool;
  if (value == "food")
    return ItemCategory::Food;
  if (value == "drink")
    return ItemCategory::Drink;
  if (value == "medicine")
    return ItemCategory::Medicine;
  if (value == "material")
    return ItemCategory::Material;
  if (value == "component")
    return ItemCategory::Component;
  if (value == "container")
    return ItemCategory::Container;
  if (value == "clothing")
    return ItemCategory::Clothing;
  if (value == "armor")
    return ItemCategory::Armor;
  if (value == "fuel")
    return ItemCategory::Fuel;
  if (value == "electronics")
    return ItemCategory::Electronics;
  if (value == "blueprint")
    return ItemCategory::Blueprint;
  return std::nullopt;
}

std::optional<Diet> parse_diet(std::string_view value) {
  if (value == "herbivore")
    return Diet::Herbivore;
  if (value == "carnivore")
    return Diet::Carnivore;
  if (value == "omnivore")
    return Diet::Omnivore;
  return std::nullopt;
}

std::optional<NeedKind> parse_need_kind(std::string_view value) {
  if (value == "none")
    return NeedKind::Count;
  if (value == "hunger")
    return NeedKind::Hunger;
  if (value == "thirst")
    return NeedKind::Thirst;
  if (value == "sleep")
    return NeedKind::Sleep;
  if (value == "comfort")
    return NeedKind::Comfort;
  if (value == "hygiene")
    return NeedKind::Hygiene;
  if (value == "social")
    return NeedKind::Social;
  if (value == "fun")
    return NeedKind::Fun;
  if (value == "safety")
    return NeedKind::Safety;
  return std::nullopt;
}

std::optional<ConditionKind> parse_condition_kind(std::string_view value) {
  if (value == "bleeding")
    return ConditionKind::Bleeding;
  if (value == "pain")
    return ConditionKind::Pain;
  if (value == "shock")
    return ConditionKind::Shock;
  if (value == "infection")
    return ConditionKind::Infection;
  if (value == "necrosis")
    return ConditionKind::Necrosis;
  if (value == "sepsis")
    return ConditionKind::Sepsis;
  if (value == "fracture")
    return ConditionKind::Fracture;
  if (value == "dislocation")
    return ConditionKind::Dislocation;
  if (value == "concussion")
    return ConditionKind::Concussion;
  if (value == "edema")
    return ConditionKind::Edema;
  if (value == "dehydration")
    return ConditionKind::Dehydration;
  if (value == "starvation")
    return ConditionKind::Starvation;
  if (value == "hypothermia")
    return ConditionKind::Hypothermia;
  if (value == "hyperthermia")
    return ConditionKind::Hyperthermia;
  if (value == "poisoning")
    return ConditionKind::Poisoning;
  if (value == "radiation")
    return ConditionKind::Radiation;
  if (value == "addiction")
    return ConditionKind::Addiction;
  if (value == "mental_break")
    return ConditionKind::MentalBreak;
  return std::nullopt;
}

std::optional<EventCategory> parse_event_category(std::string_view value) {
  if (value == "local")
    return EventCategory::Local;
  if (value == "settlement")
    return EventCategory::Settlement;
  if (value == "regional")
    return EventCategory::Regional;
  return std::nullopt;
}

std::optional<MaterialState> parse_material_state(std::string_view value) {
  if (value == "solid")
    return MaterialState::Solid;
  if (value == "liquid")
    return MaterialState::Liquid;
  if (value == "gas")
    return MaterialState::Gas;
  if (value == "powder")
    return MaterialState::Powder;
  return std::nullopt;
}

std::optional<BodyPartSide> parse_body_part_side(std::string_view value) {
  if (value == "none")
    return BodyPartSide::None;
  if (value == "left")
    return BodyPartSide::Left;
  if (value == "right")
    return BodyPartSide::Right;
  if (value == "center")
    return BodyPartSide::Center;
  return std::nullopt;
}

std::optional<BodyPartPosition> parse_body_part_position(std::string_view value) {
  if (value == "none")
    return BodyPartPosition::None;
  if (value == "above")
    return BodyPartPosition::Above;
  if (value == "below")
    return BodyPartPosition::Below;
  if (value == "front")
    return BodyPartPosition::Front;
  if (value == "back")
    return BodyPartPosition::Back;
  if (value == "embedded")
    return BodyPartPosition::Embedded;
  if (value == "internal")
    return BodyPartPosition::Internal;
  if (value == "socket")
    return BodyPartPosition::Socket;
  if (value == "aperture")
    return BodyPartPosition::Aperture;
  return std::nullopt;
}

std::optional<TissueShape> parse_tissue_shape(std::string_view value) {
  if (value == "layer")
    return TissueShape::Layer;
  if (value == "strands")
    return TissueShape::Strands;
  if (value == "scales")
    return TissueShape::Scales;
  if (value == "feathers")
    return TissueShape::Feathers;
  return std::nullopt;
}

std::optional<BodySelectorBy> parse_body_selector(std::string_view value) {
  if (value == "part")
    return BodySelectorBy::Part;
  if (value == "category")
    return BodySelectorBy::Category;
  if (value == "type")
    return BodySelectorBy::Type;
  return std::nullopt;
}

std::optional<AttackPriority> parse_attack_priority(std::string_view value) {
  if (value == "main")
    return AttackPriority::Main;
  if (value == "second")
    return AttackPriority::Second;
  if (value == "third")
    return AttackPriority::Third;
  return std::nullopt;
}

std::optional<GaitKind> parse_gait_kind(std::string_view value) {
  if (value == "walk")
    return GaitKind::Walk;
  if (value == "run")
    return GaitKind::Run;
  if (value == "sprint")
    return GaitKind::Sprint;
  if (value == "crawl")
    return GaitKind::Crawl;
  if (value == "climb")
    return GaitKind::Climb;
  if (value == "swim")
    return GaitKind::Swim;
  if (value == "fly")
    return GaitKind::Fly;
  return std::nullopt;
}

std::optional<CreatureAbility> parse_creature_ability(std::string_view value) {
  if (value == "fly")
    return CreatureAbility::Fly;
  if (value == "swim")
    return CreatureAbility::Swim;
  if (value == "amphibious")
    return CreatureAbility::Amphibious;
  if (value == "climb")
    return CreatureAbility::Climb;
  if (value == "web")
    return CreatureAbility::Web;
  if (value == "fire_immune")
    return CreatureAbility::FireImmune;
  if (value == "venom")
    return CreatureAbility::Venom;
  if (value == "echolocation")
    return CreatureAbility::Echolocation;
  return std::nullopt;
}

std::optional<BreathMedium> parse_breath_medium(std::string_view value) {
  if (value == "air")
    return BreathMedium::Air;
  if (value == "water")
    return BreathMedium::Water;
  return std::nullopt;
}

std::optional<FactionSuccession> parse_faction_succession(std::string_view value) {
  if (value == "appointment")
    return FactionSuccession::Appointment;
  if (value == "inheritance")
    return FactionSuccession::Inheritance;
  if (value == "election")
    return FactionSuccession::Election;
  if (value == "trial")
    return FactionSuccession::Trial;
  return std::nullopt;
}

std::optional<ProductUnits> parse_product_units(std::string_view value) {
  if (value == "count")
    return ProductUnits::Count;
  if (value == "milliliters")
    return ProductUnits::Milliliters;
  if (value == "liters")
    return ProductUnits::Liters;
  if (value == "grams")
    return ProductUnits::Grams;
  return std::nullopt;
}

std::optional<MachinePortKind> parse_machine_port_kind(std::string_view value) {
  if (value == "item")
    return MachinePortKind::Item;
  if (value == "fluid")
    return MachinePortKind::Fluid;
  if (value == "gas")
    return MachinePortKind::Gas;
  return std::nullopt;
}

std::optional<InteractionSource> parse_interaction_source(std::string_view value) {
  if (value == "creature_action")
    return InteractionSource::CreatureAction;
  return std::nullopt;
}

std::optional<InteractionEffect> parse_interaction_effect(std::string_view value) {
  if (value == "clean")
    return InteractionEffect::Clean;
  if (value == "contact")
    return InteractionEffect::Contact;
  if (value == "material_emission")
    return InteractionEffect::MaterialEmission;
  if (value == "hide")
    return InteractionEffect::Hide;
  return std::nullopt;
}

BodyPartRelationMask parse_body_relation(std::string_view value) {
  if (value == "connects_parent")
    return static_cast<BodyPartRelationMask>(BodyPartRelation::ConnectsToParent);
  if (value == "connects_category")
    return static_cast<BodyPartRelationMask>(BodyPartRelation::ConnectsToCategory);
  if (value == "contains")
    return static_cast<BodyPartRelationMask>(BodyPartRelation::Contains);
  if (value == "attached_to")
    return static_cast<BodyPartRelationMask>(BodyPartRelation::AttachedTo);
  if (value == "grasp")
    return static_cast<BodyPartRelationMask>(BodyPartRelation::Grasp);
  if (value == "stance")
    return static_cast<BodyPartRelationMask>(BodyPartRelation::Stance);
  if (value == "thought")
    return static_cast<BodyPartRelationMask>(BodyPartRelation::Thought);
  if (value == "sight")
    return static_cast<BodyPartRelationMask>(BodyPartRelation::Sight);
  if (value == "smell")
    return static_cast<BodyPartRelationMask>(BodyPartRelation::Smell);
  if (value == "breathe")
    return static_cast<BodyPartRelationMask>(BodyPartRelation::Breathe);
  if (value == "circulation")
    return static_cast<BodyPartRelationMask>(BodyPartRelation::Circulation);
  if (value == "nervous")
    return static_cast<BodyPartRelationMask>(BodyPartRelation::Nervous);
  if (value == "skeleton")
    return static_cast<BodyPartRelationMask>(BodyPartRelation::Skeleton);
  if (value == "digit")
    return static_cast<BodyPartRelationMask>(BodyPartRelation::Digit);
  if (value == "small")
    return static_cast<BodyPartRelationMask>(BodyPartRelation::Small);
  return 0;
}

TissueFlagMask parse_tissue_flag(std::string_view value) {
  if (value == "vascular")
    return static_cast<TissueFlagMask>(TissueFlag::Vascular);
  if (value == "pain")
    return static_cast<TissueFlagMask>(TissueFlag::Pain);
  if (value == "insulation")
    return static_cast<TissueFlagMask>(TissueFlag::Insulation);
  if (value == "structural")
    return static_cast<TissueFlagMask>(TissueFlag::Structural);
  if (value == "functional")
    return static_cast<TissueFlagMask>(TissueFlag::Functional);
  if (value == "connects")
    return static_cast<TissueFlagMask>(TissueFlag::Connects);
  if (value == "cosmetic")
    return static_cast<TissueFlagMask>(TissueFlag::Cosmetic);
  if (value == "settable")
    return static_cast<TissueFlagMask>(TissueFlag::Settable);
  if (value == "splintable")
    return static_cast<TissueFlagMask>(TissueFlag::Splintable);
  return 0;
}

BodyFunction parse_body_function(std::string_view value) {
  if (value == "sight")
    return BodyFunction::Sight;
  if (value == "hearing")
    return BodyFunction::Hearing;
  if (value == "breathing")
    return BodyFunction::Breathing;
  if (value == "circulation")
    return BodyFunction::Circulation;
  if (value == "digestion")
    return BodyFunction::Digestion;
  if (value == "movement")
    return BodyFunction::Movement;
  if (value == "grip")
    return BodyFunction::Grip;
  if (value == "standing")
    return BodyFunction::Standing;
  if (value == "speech")
    return BodyFunction::Speech;
  return static_cast<BodyFunction>(0);
}

AttackFlagMask parse_attack_flag(std::string_view value) {
  if (value == "edge")
    return static_cast<AttackFlagMask>(AttackFlag::Edge);
  if (value == "latch")
    return static_cast<AttackFlagMask>(AttackFlag::Latch);
  if (value == "no_multi")
    return static_cast<AttackFlagMask>(AttackFlag::NoMulti);
  return 0;
}

FactionResponsibilityMask parse_faction_responsibility(std::string_view value) {
  if (value == "leadership")
    return static_cast<FactionResponsibilityMask>(FactionResponsibility::Leadership);
  if (value == "military")
    return static_cast<FactionResponsibilityMask>(FactionResponsibility::Military);
  if (value == "trade")
    return static_cast<FactionResponsibilityMask>(FactionResponsibility::Trade);
  if (value == "justice")
    return static_cast<FactionResponsibilityMask>(FactionResponsibility::Justice);
  if (value == "diplomacy")
    return static_cast<FactionResponsibilityMask>(FactionResponsibility::Diplomacy);
  if (value == "religion")
    return static_cast<FactionResponsibilityMask>(FactionResponsibility::Religion);
  if (value == "labor")
    return static_cast<FactionResponsibilityMask>(FactionResponsibility::Labor);
  if (value == "research")
    return static_cast<FactionResponsibilityMask>(FactionResponsibility::Research);
  return 0;
}

SyndromeRouteMask parse_syndrome_route(std::string_view value) {
  if (value == "injected")
    return static_cast<SyndromeRouteMask>(SyndromeRoute::Injected);
  if (value == "inhaled")
    return static_cast<SyndromeRouteMask>(SyndromeRoute::Inhaled);
  if (value == "ingested")
    return static_cast<SyndromeRouteMask>(SyndromeRoute::Ingested);
  if (value == "contact")
    return static_cast<SyndromeRouteMask>(SyndromeRoute::Contact);
  return 0;
}

SeasonMask parse_season(std::string_view value) {
  if (value == "spring")
    return static_cast<SeasonMask>(SeasonFlag::Spring);
  if (value == "summer")
    return static_cast<SeasonMask>(SeasonFlag::Summer);
  if (value == "autumn")
    return static_cast<SeasonMask>(SeasonFlag::Autumn);
  if (value == "winter")
    return static_cast<SeasonMask>(SeasonFlag::Winter);
  return 0;
}

} // namespace nd::data::loader_detail
