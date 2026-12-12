// Парсеры простых дефов: condition, thought, skill, fluid, gas, tool, event.
//
// Зона: src/data/loader/**. Схемы — data/schema/<type>.schema.json.

#include <cstdint>
#include <string>
#include <utility>

#include "loader_internal.hpp"

namespace nd::data::loader_detail {

namespace {

bool read_identity(JsonFields& fields, std::string& key, std::string& name_key,
                   std::string& desc_key) {
  bool ok = true;
  ok &= fields.string("id", key, true);
  ok &= fields.string("name_key", name_key, true);
  ok &= fields.string("desc_key", desc_key, false);
  return ok;
}

} // namespace

bool parse_condition(ParseSink& sink, const simdjson::dom::object& object) {
  JsonFields fields(sink.file, object, sink.result.errors, sink.result.warnings);
  ConditionDef def;
  bool ok = read_identity(fields, def.key, def.name_key, def.desc_key);

  std::string kind;
  if (!fields.string("kind", kind, false)) {
    ok = false;
  } else if (!kind.empty()) {
    if (const auto parsed = parse_condition_kind(kind)) {
      def.kind = *parsed;
    } else {
      fields.error("kind", "unknown condition kind '" + kind + "'");
      ok = false;
    }
  }

  ok &= fields.number("max_severity", def.max_severity, false);
  ok &= fields.number("decay_per_hour", def.decay_per_hour, false);
  ok &= fields.boolean("lethal", def.lethal, false);
  ok &= read_tags(fields, sink.ctx.tags, "tags", def.tags, false);
  if (!ok) {
    return false;
  }
  sink.store.add_condition(std::move(def));
  return true;
}

bool parse_thought(ParseSink& sink, const simdjson::dom::object& object) {
  JsonFields fields(sink.file, object, sink.result.errors, sink.result.warnings);
  ThoughtDef def;
  bool ok = read_identity(fields, def.key, def.name_key, def.desc_key);

  std::int64_t integer = 0;
  if (fields.integer("weight", integer, false)) {
    def.weight = as_i16(integer);
  } else {
    ok = false;
  }
  ok &= fields.number("decay_per_day", def.decay_per_day, false);
  integer = 0;
  if (fields.integer("duration_ticks", integer, false)) {
    def.duration_ticks = as_u32(integer);
  } else {
    ok = false;
  }

  std::string need;
  if (!fields.string("need", need, false)) {
    ok = false;
  } else if (!need.empty()) {
    if (const auto parsed = parse_need_kind(need)) {
      def.need = *parsed;
    } else {
      fields.error("need", "unknown need '" + need + "'");
      ok = false;
    }
  }

  ok &= read_tags(fields, sink.ctx.tags, "tags", def.tags, false);
  if (!ok) {
    return false;
  }
  sink.store.add_thought(std::move(def));
  return true;
}

bool parse_skill(ParseSink& sink, const simdjson::dom::object& object) {
  JsonFields fields(sink.file, object, sink.result.errors, sink.result.warnings);
  SkillDef def;
  bool ok = read_identity(fields, def.key, def.name_key, def.desc_key);

  std::int64_t integer = def.max_level;
  if (fields.integer("max_level", integer, false)) {
    def.max_level = as_u8(integer);
  } else {
    ok = false;
  }

  ok &= read_tags(fields, sink.ctx.tags, "tags", def.tags, false);
  if (!ok) {
    return false;
  }
  sink.store.add_skill(std::move(def));
  return true;
}

bool parse_fluid(ParseSink& sink, const simdjson::dom::object& object) {
  JsonFields fields(sink.file, object, sink.result.errors, sink.result.warnings);
  FluidDef def;
  bool ok = read_identity(fields, def.key, def.name_key, def.desc_key);

  ok &= fields.number("density_kg_m3", def.density_kg_m3, false);
  ok &= fields.number("viscosity_mpa_s", def.viscosity_mpa_s, false);
  ok &= fields.number("specific_heat_j_kgk", def.specific_heat_j_kgk, false);
  ok &= fields.number("thermal_conductivity_w_mk", def.thermal_conductivity_w_mk, false);
  ok &= fields.number("freezing_k", def.freezing_k, false);
  ok &= fields.number("boiling_k", def.boiling_k, false);
  ok &= fields.number("toxicity", def.toxicity, false);
  ok &= fields.number("flammability", def.flammability, false);
  ok &= fields.color("color", def.color, false);

  ok &= read_tags(fields, sink.ctx.tags, "tags", def.tags, false);
  if (!ok) {
    return false;
  }
  sink.store.add_fluid(std::move(def));
  return true;
}

bool parse_gas(ParseSink& sink, const simdjson::dom::object& object) {
  JsonFields fields(sink.file, object, sink.result.errors, sink.result.warnings);
  GasDef def;
  bool ok = read_identity(fields, def.key, def.name_key, def.desc_key);

  ok &= fields.number("molar_mass_g_mol", def.molar_mass_g_mol, false);
  ok &= fields.number("density_kg_m3", def.density_kg_m3, false);
  ok &= fields.number("ignition_k", def.ignition_k, false);
  ok &= fields.number("toxicity", def.toxicity, false);
  ok &= fields.boolean("asphyxiant", def.asphyxiant, false);
  ok &= fields.color("color", def.color, false);

  ok &= read_tags(fields, sink.ctx.tags, "tags", def.tags, false);
  if (!ok) {
    return false;
  }
  sink.store.add_gas(std::move(def));
  return true;
}

bool parse_tool(ParseSink& sink, const simdjson::dom::object& object) {
  JsonFields fields(sink.file, object, sink.result.errors, sink.result.warnings);
  ToolDef def;
  bool ok = read_identity(fields, def.key, def.name_key, def.desc_key);

  def.skill = static_cast<SkillId>(read_def_ref(fields, sink.ctx.ids, "skill", DefKind::Skill,
                                                false, sink.ctx.fail_on_unresolved_reference));
  ok &= fields.number("efficiency", def.efficiency, false);
  ok &= read_tags(fields, sink.ctx.tags, "tags", def.tags, false);
  if (!ok) {
    return false;
  }
  sink.store.add_tool(std::move(def));
  return true;
}

bool parse_event(ParseSink& sink, const simdjson::dom::object& object) {
  JsonFields fields(sink.file, object, sink.result.errors, sink.result.warnings);
  EventDef def;
  bool ok = read_identity(fields, def.key, def.name_key, def.desc_key);

  std::string category;
  if (!fields.string("category", category, false)) {
    ok = false;
  } else if (!category.empty()) {
    if (const auto parsed = parse_event_category(category)) {
      def.category = *parsed;
    } else {
      fields.error("category", "unknown event category '" + category + "'");
      ok = false;
    }
  }

  ok &= fields.number("weight", def.weight, false);
  std::int64_t integer = 0;
  if (fields.integer("cooldown_days", integer, false)) {
    def.cooldown_days = as_u32(integer);
  } else {
    ok = false;
  }
  ok &= read_tags(fields, sink.ctx.tags, "tags", def.tags, false);
  if (!ok) {
    return false;
  }
  sink.store.add_event(std::move(def));
  return true;
}

} // namespace nd::data::loader_detail
