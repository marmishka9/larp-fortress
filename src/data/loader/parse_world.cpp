// Парсеры дефов «мира»: материал, предмет, рецепт, станок (M2-LOAD-01).
//
// Зона: src/data/loader/**. Схемы — data/schema/{material,item,recipe,machine}.

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "loader_internal.hpp"

namespace nd::data::loader_detail {

namespace {

constexpr std::string_view kPhaseNames[static_cast<std::size_t>(MaterialState::Count)] = {
    "solid", "liquid", "gas", "powder"};

bool parse_stack_kind(JsonFields& fields, std::string_view name, DefKind& kind) {
  std::string key;
  if (!fields.string(name, key, false)) {
    return false;
  }
  if (key.empty()) {
    return true;
  }
  if (key == "item") {
    kind = DefKind::Item;
  } else if (key == "fluid") {
    kind = DefKind::Fluid;
  } else if (key == "gas") {
    kind = DefKind::Gas;
  } else if (key == "material") {
    kind = DefKind::Material;
  } else {
    fields.error(name, "expected item|fluid|gas|material");
    return false;
  }
  return true;
}

void read_name_identity(JsonFields& fields, std::string& key, std::string& name_key,
                        std::string& desc_key, bool& ok) {
  ok &= fields.string("id", key, true);
  ok &= fields.string("name_key", name_key, true);
  ok &= fields.string("desc_key", desc_key, false);
}

} // namespace

bool parse_material(ParseSink& sink, const simdjson::dom::object& object) {
  JsonFields fields(sink.file, object, sink.result.errors, sink.result.warnings);
  MaterialDef def;
  bool ok = true;
  read_name_identity(fields, def.key, def.name_key, def.desc_key, ok);

  ok &= fields.number("density_kg_m3", def.density_kg_m3, false);
  ok &= fields.number("hardness", def.hardness, false);
  ok &= fields.number("elastic_modulus_pa", def.elastic_modulus_pa, false);
  ok &= fields.number("melting_k", def.melting_k, false);
  ok &= fields.number("boiling_k", def.boiling_k, false);
  ok &= fields.number("ignition_k", def.ignition_k, false);
  ok &= fields.number("conductivity_w_mk", def.conductivity_w_mk, false);
  ok &= fields.number("electrical_conductivity", def.electrical_conductivity, false);
  ok &= fields.number("specific_heat_j_kgk", def.specific_heat_j_kgk, false);
  ok &= fields.number("radioactivity_bq_kg", def.radioactivity_bq_kg, false);
  ok &= fields.number("toxicity", def.toxicity, false);
  ok &= fields.number("value", def.value, false);
  ok &= fields.color("color", def.color, false);

  ok &= fields.number("tensile_yield_pa", def.tensile_yield_pa, false);
  ok &= fields.number("compressive_yield_pa", def.compressive_yield_pa, false);
  ok &= fields.number("shear_yield_pa", def.shear_yield_pa, false);
  ok &= fields.number("tensile_fracture_pa", def.tensile_fracture_pa, false);
  ok &= fields.number("compressive_fracture_pa", def.compressive_fracture_pa, false);
  ok &= fields.number("shear_fracture_pa", def.shear_fracture_pa, false);
  ok &= fields.number("tensile_strain_at_yield", def.tensile_strain_at_yield, false);
  ok &= fields.number("compressive_strain_at_yield", def.compressive_strain_at_yield, false);
  ok &= fields.number("shear_strain_at_yield", def.shear_strain_at_yield, false);

  const auto read_stress = [&fields, &ok](std::string_view name, StressProps& out) {
    if (!fields.has(name)) {
      return;
    }
    simdjson::dom::object stress;
    if (!fields.object(name, stress, true)) {
      ok = false;
      return;
    }
    JsonFields nested = fields.child(name, stress);
    ok &= nested.number("yield_pa", out.yield_pa, false);
    ok &= nested.number("fracture_pa", out.fracture_pa, false);
    ok &= nested.number("strain_at_yield", out.strain_at_yield, false);
  };
  read_stress("torsion", def.torsion);
  read_stress("bending", def.bending);
  read_stress("impact", def.impact);

  ok &= fields.number("max_edge", def.max_edge, false);
  ok &= fields.number("absorption", def.absorption, false);
  ok &= fields.number("heat_damage_k", def.heat_damage_k, false);
  ok &= fields.number("cold_damage_k", def.cold_damage_k, false);
  ok &= fields.number("fixed_temp_k", def.fixed_temp_k, false);

  if (fields.has("phases")) {
    simdjson::dom::object phases;
    if (!fields.object("phases", phases, true)) {
      ok = false;
    } else {
      JsonFields phase_fields = fields.child("phases", phases);
      for (std::size_t state = 0; state < static_cast<std::size_t>(MaterialState::Count); ++state) {
        const std::string_view name = kPhaseNames[state];
        if (!phase_fields.has(name)) {
          continue;
        }
        simdjson::dom::object phase;
        if (!phase_fields.object(name, phase, true)) {
          ok = false;
          continue;
        }
        JsonFields nested = phase_fields.child(name, phase);
        MaterialPhase& target = def.phases[state];
        ok &= nested.string("name_key", target.name_key, false);
        ok &= nested.color("color", target.color, false);
        ok &= nested.number("density_kg_m3", target.density_kg_m3, false);
      }
    }
  }

  ok &= read_interned(fields, "reaction_classes", sink.ctx.reaction_classes, def.reaction_classes,
                      false);

  if (fields.has("reaction_products")) {
    simdjson::dom::array products;
    if (!fields.array("reaction_products", products, true)) {
      ok = false;
    } else {
      std::size_t index = 0;
      for (const simdjson::dom::element item : products) {
        simdjson::dom::object product;
        if (item.get_object().get(product) != simdjson::SUCCESS) {
          fields.error(std::string("reaction_products[") + std::to_string(index) + "]",
                       "expected object");
          ok = false;
          ++index;
          continue;
        }
        JsonFields nested = fields.indexed("reaction_products", index, product);
        ReactionProduct parsed;
        std::string reaction_class;
        if (!nested.string("reaction_class", reaction_class, true)) {
          ok = false;
        } else {
          parsed.reaction_class = sink.ctx.reaction_classes.intern(reaction_class);
        }
        std::string material_key;
        if (!nested.string("material", material_key, true)) {
          ok = false;
        } else {
          parsed.material = resolve_ref(nested, sink.ctx.ids, "material", material_key,
                                        DefKind::Material, sink.ctx.fail_on_unresolved_reference);
        }
        def.reaction_products.push_back(parsed);
        ++index;
      }
    }
  }

  ok &= fields.boolean("rots", def.rots, false);
  ok &= fields.boolean("miasma", def.miasma, false);

  std::vector<std::string> edible;
  if (!read_string_array(fields, "edible", edible, false)) {
    ok = false;
  }
  for (const std::string& value : edible) {
    if (value == "raw") {
      def.edible = static_cast<EdibleMask>(static_cast<std::uint8_t>(def.edible) |
                                           static_cast<std::uint8_t>(EdibleFlag::Raw));
    } else if (value == "cooked") {
      def.edible = static_cast<EdibleMask>(static_cast<std::uint8_t>(def.edible) |
                                           static_cast<std::uint8_t>(EdibleFlag::Cooked));
    } else if (value == "vermin") {
      def.edible = static_cast<EdibleMask>(static_cast<std::uint8_t>(def.edible) |
                                           static_cast<std::uint8_t>(EdibleFlag::Vermin));
    } else {
      fields.warn("edible", "unknown edible flag '" + value + "'");
    }
  }

  if (fields.has("phase_links")) {
    simdjson::dom::object links;
    if (!fields.object("phase_links", links, true)) {
      ok = false;
    } else {
      JsonFields nested = fields.child("phase_links", links);
      std::string key;
      if (!nested.string("liquid", key, false)) {
        ok = false;
      } else if (!key.empty()) {
        def.phase_links.liquid_fluid =
            resolve_ref(nested, sink.ctx.ids, "liquid", key, DefKind::Fluid,
                        sink.ctx.fail_on_unresolved_reference);
      }
      if (!nested.string("gas", key, false)) {
        ok = false;
      } else if (!key.empty()) {
        def.phase_links.gas_fluid = resolve_ref(nested, sink.ctx.ids, "gas", key, DefKind::Gas,
                                                sink.ctx.fail_on_unresolved_reference);
      }
    }
  }

  ok &= read_tags(fields, sink.ctx.tags, "tags", def.tags, false);
  if (!ok) {
    return false;
  }
  sink.store.add_material(std::move(def));
  return true;
}

bool parse_item(ParseSink& sink, const simdjson::dom::object& object) {
  JsonFields fields(sink.file, object, sink.result.errors, sink.result.warnings);
  ItemDef def;
  bool ok = true;
  read_name_identity(fields, def.key, def.name_key, def.desc_key, ok);

  std::string category;
  if (!fields.string("category", category, false)) {
    ok = false;
  } else if (!category.empty()) {
    if (const auto parsed = parse_item_category(category)) {
      def.category = *parsed;
    } else {
      fields.error("category", "unknown item category '" + category + "'");
      ok = false;
    }
  }

  ok &= fields.number("mass_kg", def.mass_kg, false);
  ok &= fields.number("volume_l", def.volume_l, false);
  std::int64_t integer = 0;
  if (fields.integer("stack_max", integer, false)) {
    def.stack_max = as_u16(integer);
  } else {
    ok = false;
  }
  if (fields.integer("max_durability", integer, false)) {
    def.max_durability = as_u16(integer);
  } else {
    ok = false;
  }
  ok &= fields.color("color", def.color, false);

  if (fields.has("weapon")) {
    simdjson::dom::object weapon;
    if (!fields.object("weapon", weapon, true)) {
      ok = false;
    } else {
      JsonFields nested = fields.child("weapon", weapon);
      WeaponDef parsed;
      ok &= nested.number("damage", parsed.damage, false);
      ok &= nested.number("penetration", parsed.penetration, false);
      ok &= nested.number("accuracy", parsed.accuracy, false);
      ok &= nested.number("range_m", parsed.range_m, false);
      const bool has_new = nested.has("fire_rate_per_s");
      const bool has_legacy = nested.has("fire_rate");
      if (has_new && has_legacy) {
        nested.error("fire_rate", "both fire_rate_per_s and fire_rate are set");
        ok = false;
      } else if (has_new) {
        ok &= nested.number("fire_rate_per_s", parsed.fire_rate_per_s, false);
      } else if (has_legacy) {
        ok &= nested.number("fire_rate", parsed.fire_rate_per_s, false);
      }
      integer = 0;
      if (nested.integer("magazine", integer, false)) {
        parsed.magazine = as_u16(integer);
      } else {
        ok = false;
      }
      ok &= nested.string("ammo", parsed.ammo, false);
      def.weapon = std::move(parsed);
    }
  }

  if (fields.has("food")) {
    simdjson::dom::object food;
    if (!fields.object("food", food, true)) {
      ok = false;
    } else {
      JsonFields nested = fields.child("food", food);
      FoodDef parsed;
      ok &= nested.number("calories_kcal", parsed.calories_kcal, false);
      ok &= nested.number("water_ml", parsed.water_ml, false);
      ok &= nested.number("spoilage_s", parsed.spoilage_s, false);
      def.food = parsed;
    }
  }

  if (fields.has("tool")) {
    simdjson::dom::object tool;
    if (!fields.object("tool", tool, true)) {
      ok = false;
    } else {
      JsonFields nested = fields.child("tool", tool);
      ToolStats parsed;
      parsed.skill = read_def_ref(nested, sink.ctx.ids, "skill", DefKind::Skill, false,
                                  sink.ctx.fail_on_unresolved_reference);
      ok &= nested.number("efficiency", parsed.efficiency, false);
      def.tool = parsed;
    }
  }

  if (fields.has("container")) {
    simdjson::dom::object container;
    if (!fields.object("container", container, true)) {
      ok = false;
    } else {
      JsonFields nested = fields.child("container", container);
      ContainerDef parsed;
      ok &= nested.number("capacity_l", parsed.capacity_l, false);
      integer = 0;
      if (nested.integer("slots", integer, false)) {
        parsed.slots = as_u16(integer);
      } else {
        ok = false;
      }
      def.container = parsed;
    }
  }

  ok &= read_tags(fields, sink.ctx.tags, "tags", def.tags, false);
  if (!ok) {
    return false;
  }
  sink.store.add_item(std::move(def));
  return true;
}

bool parse_recipe(ParseSink& sink, const simdjson::dom::object& object) {
  JsonFields fields(sink.file, object, sink.result.errors, sink.result.warnings);
  RecipeDef def;
  bool ok = true;
  read_name_identity(fields, def.key, def.name_key, def.desc_key, ok);

  if (fields.has("inputs")) {
    simdjson::dom::array inputs;
    if (!fields.array("inputs", inputs, true)) {
      ok = false;
    } else {
      std::size_t index = 0;
      for (const simdjson::dom::element item : inputs) {
        simdjson::dom::object input;
        if (item.get_object().get(input) != simdjson::SUCCESS) {
          fields.error(std::string("inputs[") + std::to_string(index) + "]", "expected object");
          ok = false;
          ++index;
          continue;
        }
        JsonFields nested = fields.indexed("inputs", index, input);
        ReagentSelector selector;

        if (!parse_stack_kind(nested, "kind", selector.kind)) {
          ok = false;
        }
        selector.def = read_def_ref(nested, sink.ctx.ids, "def", selector.kind, false,
                                    sink.ctx.fail_on_unresolved_reference);
        selector.material = read_def_ref(nested, sink.ctx.ids, "material", DefKind::Material, false,
                                         sink.ctx.fail_on_unresolved_reference);

        std::string key;
        if (!nested.string("tag", key, false)) {
          ok = false;
        } else if (!key.empty()) {
          selector.tag = sink.ctx.tags.intern(key);
        }
        if (!nested.string("reaction_class", key, false)) {
          ok = false;
        } else if (!key.empty()) {
          selector.reaction_class = sink.ctx.reaction_classes.intern(key);
        }
        if (!nested.string("body_component", key, false)) {
          ok = false;
        } else if (!key.empty()) {
          selector.body_component = sink.ctx.body_categories.intern(key);
        }
        if (!nested.string("contains", key, false)) {
          ok = false;
        } else if (!key.empty()) {
          selector.contains = resolve_ref(nested, sink.ctx.ids, "contains", key, std::nullopt,
                                          sink.ctx.fail_on_unresolved_reference);
        }

        std::int64_t count = 1;
        if (!nested.integer("count", count, false)) {
          ok = false;
        }
        selector.count = as_u16(count == 0 ? 1 : count);
        ok &= nested.boolean("empty", selector.empty, false);
        ok &= nested.boolean("unrotten", selector.unrotten, false);
        ok &= nested.boolean("has_edge", selector.has_edge, false);
        ok &= nested.boolean("preserve", selector.preserve, false);

        def.inputs.push_back(selector);
        ++index;
      }
    }
  }

  const auto read_products = [&](std::string_view name, std::vector<ProductDef>& out) {
    if (!fields.has(name)) {
      return;
    }
    simdjson::dom::array products;
    if (!fields.array(name, products, true)) {
      ok = false;
      return;
    }
    std::size_t index = 0;
    for (const simdjson::dom::element item : products) {
      simdjson::dom::object product;
      if (item.get_object().get(product) != simdjson::SUCCESS) {
        fields.error(std::string(name) + "[" + std::to_string(index) + "]", "expected object");
        ok = false;
        ++index;
        continue;
      }
      JsonFields nested = fields.indexed(name, index, product);
      ProductDef parsed;

      std::int64_t integer = 100;
      if (!nested.integer("probability_pct", integer, false)) {
        ok = false;
      }
      parsed.probability_pct = as_u8(integer);
      integer = 1;
      if (!nested.integer("count", integer, false)) {
        ok = false;
      }
      parsed.count = as_u16(integer == 0 ? 1 : integer);

      if (!parse_stack_kind(nested, "kind", parsed.kind)) {
        ok = false;
      }
      parsed.def = read_def_ref(nested, sink.ctx.ids, "def", parsed.kind, true,
                                sink.ctx.fail_on_unresolved_reference);
      parsed.material = read_def_ref(nested, sink.ctx.ids, "material", DefKind::Material, false,
                                     sink.ctx.fail_on_unresolved_reference);

      integer = 0;
      if (!nested.integer("from_reagent", integer, false)) {
        ok = false;
      }
      parsed.from_reagent = as_u8(integer);
      ok &= nested.boolean("to_container", parsed.to_container, false);

      std::string units;
      if (!nested.string("units", units, false)) {
        ok = false;
      } else if (!units.empty()) {
        if (const auto value = parse_product_units(units)) {
          parsed.units = *value;
        } else {
          nested.error("units", "unknown product units '" + units + "'");
          ok = false;
        }
      }

      out.push_back(parsed);
      ++index;
    }
  };
  read_products("outputs", def.outputs);
  read_products("byproducts", def.byproducts);

  ok &= fields.boolean("fuel", def.fuel, false);
  ok &= read_def_refs(fields, sink.ctx.ids, "tools", DefKind::Tool, def.tools, false,
                      sink.ctx.fail_on_unresolved_reference);
  ok &= fields.number("heat_required_k", def.heat_required_k, false);
  ok &= read_tags(fields, sink.ctx.tags, "categories", def.categories, false);
  ok &= fields.number("work_seconds", def.work_seconds, false);
  ok &= fields.number("power_w", def.power_w, false);
  ok &= fields.number("heat_w", def.heat_w, false);
  def.skill = static_cast<SkillId>(read_def_ref(fields, sink.ctx.ids, "skill", DefKind::Skill,
                                                false, sink.ctx.fail_on_unresolved_reference));

  std::int64_t level = 0;
  if (fields.integer("skill_level", level, false)) {
    def.skill_level = as_u8(level);
  } else {
    ok = false;
  }
  ok &= read_tags(fields, sink.ctx.tags, "machine_tags", def.machine_tags, false);

  if (!ok) {
    return false;
  }
  sink.store.add_recipe(std::move(def));
  return true;
}

bool parse_machine(ParseSink& sink, const simdjson::dom::object& object) {
  JsonFields fields(sink.file, object, sink.result.errors, sink.result.warnings);
  MachineDef def;
  bool ok = true;
  read_name_identity(fields, def.key, def.name_key, def.desc_key, ok);

  ok &= read_vec3i(fields, "size", def.size, false);
  ok &= read_recipe_stacks(fields, sink.ctx.ids, "build_cost", def.build_cost, false,
                           sink.ctx.fail_on_unresolved_reference);
  std::int64_t integer = 0;
  if (fields.integer("build_labor", integer, false)) {
    def.build_labor = as_u32(integer);
  } else {
    ok = false;
  }
  def.build_skill =
      static_cast<SkillId>(read_def_ref(fields, sink.ctx.ids, "build_skill", DefKind::Skill, false,
                                        sink.ctx.fail_on_unresolved_reference));

  ok &= read_vec3i(fields, "work_location", def.work_location, false);
  ok &= fields.number("power_produce_w", def.power_produce_w, false);
  ok &= fields.number("power_demand_w", def.power_demand_w, false);
  ok &= fields.number("heat_w", def.heat_w, false);

  integer = 0;
  if (fields.integer("operating_temp_dk", integer, false)) {
    def.operating_temp_dk = as_u16(integer);
  } else {
    ok = false;
  }
  integer = -1;
  if (fields.integer("fuel_slot", integer, false)) {
    def.fuel_slot = as_i16(integer);
  } else {
    ok = false;
  }
  integer = 0;
  if (fields.integer("tool_slots", integer, false)) {
    def.tool_slots = as_u8(integer);
  } else {
    ok = false;
  }
  integer = 0;
  if (fields.integer("queue", integer, false)) {
    def.queue = as_u16(integer);
  } else {
    ok = false;
  }

  if (fields.has("ports")) {
    simdjson::dom::array ports;
    if (!fields.array("ports", ports, true)) {
      ok = false;
    } else {
      std::size_t index = 0;
      for (const simdjson::dom::element item : ports) {
        simdjson::dom::object port;
        if (item.get_object().get(port) != simdjson::SUCCESS) {
          fields.error(std::string("ports[") + std::to_string(index) + "]", "expected object");
          ok = false;
          ++index;
          continue;
        }
        JsonFields nested = fields.indexed("ports", index, port);
        MachinePort parsed;
        ok &= read_vec3i(nested, "dir", parsed.direction, true);
        std::string kind;
        if (!nested.string("kind", kind, false)) {
          ok = false;
        } else if (!kind.empty()) {
          if (const auto value = parse_machine_port_kind(kind)) {
            parsed.kind = *value;
          } else {
            nested.error("kind", "unknown port kind '" + kind + "'");
            ok = false;
          }
        }
        ok &= nested.number("capacity", parsed.capacity, false);
        ok &= read_tags(nested, sink.ctx.tags, "filter_tags", parsed.filter_tags, false);
        def.ports.push_back(std::move(parsed));
        ++index;
      }
    }
  }

  ok &= read_def_refs(fields, sink.ctx.ids, "allowed_skills", DefKind::Skill, def.allowed_skills,
                      false, sink.ctx.fail_on_unresolved_reference);
  ok &= read_tags(fields, sink.ctx.tags, "recipe_tags", def.recipe_tags, false);
  ok &= read_tags(fields, sink.ctx.tags, "tags", def.tags, false);

  if (!ok) {
    return false;
  }
  sink.store.add_machine(std::move(def));
  return true;
}

} // namespace nd::data::loader_detail
