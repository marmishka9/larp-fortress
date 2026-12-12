// Парсеры DF-дефов: syndrome, interaction, plant (M2-LOAD-01).
//
// Зона: src/data/loader/**. Схемы —
// data/schema/{syndrome,interaction,plant}.schema.json.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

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

// role в схеме — "A", "B", ...; в контракте InteractionTarget::role это
// 0-based индекс роли (0 = A). Берём первую букву, хвост ("A1") не нужен.
std::optional<std::uint8_t> parse_role(std::string_view value) {
  if (value.empty() || value.front() < 'A' || value.front() > 'Z') {
    return std::nullopt;
  }
  return static_cast<std::uint8_t>(value.front() - 'A');
}

// "location" — цель без дефа (контекст/место); DefKind::Count помечает это,
// сам контекст лежит в InteractionTarget::location.
std::optional<DefKind> parse_target_kind(std::string_view value) {
  if (value == "creature") {
    return DefKind::Creature;
  }
  if (value == "item") {
    return DefKind::Item;
  }
  if (value == "material") {
    return DefKind::Material;
  }
  if (value == "location") {
    return DefKind::Count;
  }
  return std::nullopt;
}

} // namespace

// ---------------------------------------------------------------------------
// Синдром
// ---------------------------------------------------------------------------

bool parse_syndrome(ParseSink& sink, const simdjson::dom::object& object) {
  JsonFields fields(sink.file, object, sink.result.errors, sink.result.warnings);
  SyndromeDef def;
  bool ok = read_identity(fields, def.key, def.name_key, def.desc_key);

  std::vector<std::string> routes;
  if (!read_string_array(fields, "routes", routes, false)) {
    ok = false;
  }
  for (const std::string& route : routes) {
    const SyndromeRouteMask bit = parse_syndrome_route(route);
    if (bit == 0) {
      fields.warn("routes", "unknown syndrome route '" + route + "'");
    } else {
      def.routes = static_cast<SyndromeRouteMask>(def.routes | bit);
    }
  }

  ok &= read_def_refs(fields, sink.ctx.ids, "immune_creatures", DefKind::Creature,
                      def.immune_creatures, false, sink.ctx.fail_on_unresolved_reference);
  ok &= read_interned(fields, "immune_classes", sink.ctx.classes, def.immune_classes, false);

  std::int64_t integer = 0;
  if (fields.integer("dose", integer, false)) {
    def.dose = as_u32(integer);
  } else {
    ok = false;
  }

  if (fields.has("effects")) {
    simdjson::dom::array effects;
    if (!fields.array("effects", effects, true)) {
      ok = false;
    } else {
      std::size_t index = 0;
      for (const simdjson::dom::element item : effects) {
        simdjson::dom::object effect;
        if (item.get_object().get(effect) != simdjson::SUCCESS) {
          fields.error(std::string("effects[") + std::to_string(index) + "]", "expected object");
          ok = false;
          ++index;
          continue;
        }
        JsonFields nested = fields.indexed("effects", index, effect);
        SyndromeEffect parsed;

        parsed.condition = read_def_ref(nested, sink.ctx.ids, "condition", DefKind::Condition, true,
                                        sink.ctx.fail_on_unresolved_reference);

        integer = 0;
        if (nested.integer("severity", integer, false)) {
          parsed.severity = as_u8(integer);
        } else {
          ok = false;
        }
        integer = parsed.probability_pct;
        if (nested.integer("probability_pct", integer, false)) {
          parsed.probability_pct = as_u8(integer);
        } else {
          ok = false;
        }
        integer = 0;
        if (nested.integer("start_ticks", integer, false)) {
          parsed.start_ticks = as_u16(integer);
        } else {
          ok = false;
        }
        integer = 0;
        if (nested.integer("peak_ticks", integer, false)) {
          parsed.peak_ticks = as_u16(integer);
        } else {
          ok = false;
        }
        integer = 0;
        if (nested.integer("end_ticks", integer, false)) {
          parsed.end_ticks = as_u16(integer);
        } else {
          ok = false;
        }
        ok &= nested.boolean("resistable", parsed.resistable, false);
        ok &= nested.boolean("size_dilutes", parsed.size_dilutes, false);

        if (nested.has("body_selector")) {
          if (!read_body_selector(nested, sink.ctx, "body_selector", parsed.body_selector)) {
            ok = false;
          }
        }

        def.effects.push_back(parsed);
        ++index;
      }
    }
  }

  ok &= read_tags(fields, sink.ctx.tags, "tags", def.tags, false);
  if (!ok) {
    return false;
  }
  sink.store.add_syndrome(std::move(def));
  return true;
}

// ---------------------------------------------------------------------------
// Взаимодействие
// ---------------------------------------------------------------------------

bool parse_interaction(ParseSink& sink, const simdjson::dom::object& object) {
  JsonFields fields(sink.file, object, sink.result.errors, sink.result.warnings);
  InteractionDef def;
  bool ok = read_identity(fields, def.key, def.name_key, def.desc_key);

  std::string text;
  if (!fields.string("source", text, false)) {
    ok = false;
  } else if (!text.empty()) {
    if (const auto value = parse_interaction_source(text)) {
      def.source = *value;
    } else {
      fields.error("source", "unknown interaction source '" + text + "'");
      ok = false;
    }
  }

  if (fields.has("targets")) {
    simdjson::dom::array targets;
    if (!fields.array("targets", targets, true)) {
      ok = false;
    } else {
      std::size_t index = 0;
      for (const simdjson::dom::element item : targets) {
        simdjson::dom::object target;
        if (item.get_object().get(target) != simdjson::SUCCESS) {
          fields.error(std::string("targets[") + std::to_string(index) + "]", "expected object");
          ok = false;
          ++index;
          continue;
        }
        JsonFields nested = fields.indexed("targets", index, target);
        InteractionTarget parsed;

        std::string role;
        if (!nested.string("role", role, true)) {
          ok = false;
        } else if (const auto value = parse_role(role)) {
          parsed.role = *value;
        } else {
          nested.error("role", "expected role letter A..Z");
          ok = false;
        }

        if (!nested.string("kind", text, true)) {
          ok = false;
        } else if (const auto value = parse_target_kind(text)) {
          parsed.kind = *value;
        } else {
          nested.error("kind", "unknown target kind '" + text + "'");
          ok = false;
        }

        if (!nested.string("location", text, false)) {
          ok = false;
        } else if (!text.empty()) {
          parsed.location = sink.ctx.contexts.intern(text);
        }
        ok &= nested.boolean("manual_input", parsed.manual_input, false);

        def.targets.push_back(parsed);
        ++index;
      }
    }
  }

  if (!fields.string("effect", text, false)) {
    ok = false;
  } else if (!text.empty()) {
    if (const auto value = parse_interaction_effect(text)) {
      def.effect = *value;
    } else {
      fields.error("effect", "unknown interaction effect '" + text + "'");
      ok = false;
    }
  }

  ok &= read_tags(fields, sink.ctx.tags, "tags", def.tags, false);
  if (!ok) {
    return false;
  }
  sink.store.add_interaction(std::move(def));
  return true;
}

// ---------------------------------------------------------------------------
// Растение
// ---------------------------------------------------------------------------

bool parse_plant(ParseSink& sink, const simdjson::dom::object& object) {
  JsonFields fields(sink.file, object, sink.result.errors, sink.result.warnings);
  PlantDef def;
  bool ok = read_identity(fields, def.key, def.name_key, def.desc_key);

  if (fields.has("growths")) {
    simdjson::dom::array growths;
    if (!fields.array("growths", growths, true)) {
      ok = false;
    } else {
      std::size_t index = 0;
      for (const simdjson::dom::element item : growths) {
        simdjson::dom::object growth;
        if (item.get_object().get(growth) != simdjson::SUCCESS) {
          fields.error(std::string("growths[") + std::to_string(index) + "]", "expected object");
          ok = false;
          ++index;
          continue;
        }
        JsonFields nested = fields.indexed("growths", index, growth);
        PlantGrowth parsed;

        std::int64_t integer = 0;
        if (nested.integer("stage", integer, false)) {
          parsed.stage = as_u8(integer);
        } else {
          ok = false;
        }
        integer = 0;
        if (nested.integer("grow_ticks", integer, false)) {
          parsed.grow_ticks = as_u32(integer);
        } else {
          ok = false;
        }
        parsed.item = read_def_ref(nested, sink.ctx.ids, "item", DefKind::Item, false,
                                   sink.ctx.fail_on_unresolved_reference);
        parsed.material = read_def_ref(nested, sink.ctx.ids, "material", DefKind::Material, false,
                                       sink.ctx.fail_on_unresolved_reference);

        def.growths.push_back(parsed);
        ++index;
      }
    }
  }

  std::vector<std::string> seasons;
  if (!read_string_array(fields, "seasons", seasons, false)) {
    ok = false;
  }
  for (const std::string& season : seasons) {
    const SeasonMask bit = parse_season(season);
    if (bit == 0) {
      fields.warn("seasons", "unknown season '" + season + "'");
    } else {
      def.seasons = static_cast<SeasonMask>(def.seasons | bit);
    }
  }

  ok &= read_interned(fields, "biomes", sink.ctx.biomes, def.biomes, false);

  if (fields.has("seeds")) {
    simdjson::dom::array seeds;
    if (!fields.array("seeds", seeds, true)) {
      ok = false;
    } else {
      std::size_t index = 0;
      for (const simdjson::dom::element item : seeds) {
        simdjson::dom::object seed;
        if (item.get_object().get(seed) != simdjson::SUCCESS) {
          fields.error(std::string("seeds[") + std::to_string(index) + "]", "expected object");
          ok = false;
          ++index;
          continue;
        }
        JsonFields nested = fields.indexed("seeds", index, seed);
        PlantSeed parsed;

        parsed.item = read_def_ref(nested, sink.ctx.ids, "item", DefKind::Item, true,
                                   sink.ctx.fail_on_unresolved_reference);
        std::int64_t integer = 1;
        if (nested.integer("amount", integer, false)) {
          parsed.amount = as_u16(integer == 0 ? 1 : integer);
        } else {
          ok = false;
        }
        parsed.skill =
            static_cast<SkillId>(read_def_ref(nested, sink.ctx.ids, "skill", DefKind::Skill, false,
                                              sink.ctx.fail_on_unresolved_reference));

        def.seeds.push_back(parsed);
        ++index;
      }
    }
  }

  ok &= read_recipe_stacks(fields, sink.ctx.ids, "byproducts", def.byproducts, false,
                           sink.ctx.fail_on_unresolved_reference);
  ok &= read_tags(fields, sink.ctx.tags, "tags", def.tags, false);

  if (!ok) {
    return false;
  }
  sink.store.add_plant(std::move(def));
  return true;
}

} // namespace nd::data::loader_detail
