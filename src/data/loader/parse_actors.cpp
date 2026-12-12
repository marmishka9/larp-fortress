// Парсеры существ, планов тела и фракций (M2-LOAD-01).
//
// Зона: src/data/loader/**. Схемы — data/schema/{creature,body,faction}.

#include <array>
#include <cstddef>
#include <cstdint>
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

bool read_speed_array(JsonFields& fields, std::string_view name, std::array<float, 6>& out) {
  if (!fields.has(name)) {
    return true;
  }
  simdjson::dom::array array;
  if (!fields.array(name, array, true)) {
    return false;
  }
  if (array.size() != out.size()) {
    fields.error(name, "expected exactly 6 speeds");
    return false;
  }
  std::size_t index = 0;
  bool ok = true;
  for (const simdjson::dom::element item : array) {
    double value = 0.0;
    if (item.get_double().get(value) != simdjson::SUCCESS) {
      fields.error(std::string(name) + "[" + std::to_string(index) + "]", "expected number");
      ok = false;
    } else {
      out[index] = static_cast<float>(value);
    }
    ++index;
  }
  return ok;
}

} // namespace

// ---------------------------------------------------------------------------
// Существо
// ---------------------------------------------------------------------------

bool parse_creature(ParseSink& sink, const simdjson::dom::object& object) {
  JsonFields fields(sink.file, object, sink.result.errors, sink.result.warnings);
  CreatureDef def;
  bool ok = read_identity(fields, def.key, def.name_key, def.desc_key);

  def.body = read_def_ref(fields, sink.ctx.ids, "body", DefKind::BodyPlan, false,
                          sink.ctx.fail_on_unresolved_reference);
  ok &= fields.number("size", def.size, false);
  ok &= fields.number("move_speed_m_s", def.move_speed_m_s, false);

  std::string text;
  if (!fields.string("diet", text, false)) {
    ok = false;
  } else if (!text.empty()) {
    if (const auto parsed = parse_diet(text)) {
      def.diet = *parsed;
    } else {
      fields.error("diet", "unknown diet '" + text + "'");
      ok = false;
    }
  }

  if (fields.has("need_rates")) {
    simdjson::dom::object rates;
    if (!fields.object("need_rates", rates, true)) {
      ok = false;
    } else {
      JsonFields nested = fields.child("need_rates", rates);
      struct NeedField {
        const char* name;
        NeedKind need;
        bool required;
      };
      static constexpr NeedField kNeedFields[] = {
          {"hunger_per_hour", NeedKind::Hunger, true},
          {"thirst_per_hour", NeedKind::Thirst, true},
          {"sleep_per_hour", NeedKind::Sleep, true},
          {"comfort_per_hour", NeedKind::Comfort, false},
          {"hygiene_per_hour", NeedKind::Hygiene, false},
          {"social_per_hour", NeedKind::Social, false},
          {"fun_per_hour", NeedKind::Fun, false},
          {"safety_per_hour", NeedKind::Safety, false},
      };
      for (const NeedField& need_field : kNeedFields) {
        float rate = 0.0f;
        if (!nested.number(need_field.name, rate, need_field.required)) {
          ok = false;
          continue;
        }
        if (nested.has(need_field.name)) {
          def.need_rates.push_back(NeedRate{need_field.need, rate});
        }
      }
    }
  }

  if (fields.has("attacks")) {
    simdjson::dom::array attacks;
    if (!fields.array("attacks", attacks, true)) {
      ok = false;
    } else {
      std::size_t index = 0;
      for (const simdjson::dom::element item : attacks) {
        simdjson::dom::object attack;
        if (item.get_object().get(attack) != simdjson::SUCCESS) {
          fields.error(std::string("attacks[") + std::to_string(index) + "]", "expected object");
          ok = false;
          ++index;
          continue;
        }
        JsonFields nested = fields.indexed("attacks", index, attack);
        CreatureAttack parsed;

        ok &= nested.string("verb", parsed.verb, true);
        ok &= nested.string("verb_plural", parsed.verb_plural, false);
        parsed.skill =
            static_cast<SkillId>(read_def_ref(nested, sink.ctx.ids, "skill", DefKind::Skill, false,
                                              sink.ctx.fail_on_unresolved_reference));

        if (nested.has("selector")) {
          if (!read_body_selector(nested, sink.ctx, "selector", parsed.selector)) {
            ok = false;
          }
        }

        std::int64_t integer = parsed.contact_pct;
        if (nested.integer("contact_pct", integer, false)) {
          parsed.contact_pct = as_u8(integer);
        } else {
          ok = false;
        }
        integer = parsed.penetration_pct;
        if (nested.integer("penetration_pct", integer, false)) {
          parsed.penetration_pct = as_u8(integer);
        } else {
          ok = false;
        }
        integer = 0;
        if (nested.integer("prepare_ticks", integer, false)) {
          parsed.prepare_ticks = as_u8(integer);
        } else {
          ok = false;
        }
        integer = 0;
        if (nested.integer("recover_ticks", integer, false)) {
          parsed.recover_ticks = as_u8(integer);
        } else {
          ok = false;
        }

        if (!nested.string("priority", text, false)) {
          ok = false;
        } else if (!text.empty()) {
          if (const auto value = parse_attack_priority(text)) {
            parsed.priority = *value;
          } else {
            nested.error("priority", "unknown attack priority '" + text + "'");
            ok = false;
          }
        }

        std::vector<std::string> flags;
        if (!read_string_array(nested, "flags", flags, false)) {
          ok = false;
        }
        for (const std::string& flag : flags) {
          const AttackFlagMask bit = parse_attack_flag(flag);
          if (bit == 0) {
            nested.warn("flags", "unknown attack flag '" + flag + "'");
          } else {
            parsed.flags = static_cast<AttackFlagMask>(parsed.flags | bit);
          }
        }

        ok &= nested.number("velocity_mod", parsed.velocity_mod, false);

        if (nested.has("inject")) {
          simdjson::dom::object inject;
          if (!nested.object("inject", inject, true)) {
            ok = false;
          } else {
            JsonFields inject_fields = nested.child("inject", inject);
            AttackInject target;
            target.material =
                read_def_ref(inject_fields, sink.ctx.ids, "material", DefKind::Material, true,
                             sink.ctx.fail_on_unresolved_reference);
            if (!inject_fields.string("state", text, false)) {
              ok = false;
            } else if (!text.empty()) {
              if (const auto value = parse_material_state(text)) {
                target.state = *value;
              } else {
                inject_fields.error("state", "unknown material state '" + text + "'");
                ok = false;
              }
            }
            integer = 0;
            if (inject_fields.integer("amount", integer, false)) {
              target.amount = as_u16(integer);
            } else {
              ok = false;
            }
            integer = 0;
            if (inject_fields.integer("pct", integer, false)) {
              target.pct = as_u8(integer);
            } else {
              ok = false;
            }
            parsed.inject = target;
          }
        }

        def.attacks.push_back(std::move(parsed));
        ++index;
      }
    }
  }

  if (fields.has("gaits")) {
    simdjson::dom::array gaits;
    if (!fields.array("gaits", gaits, true)) {
      ok = false;
    } else {
      std::size_t index = 0;
      for (const simdjson::dom::element item : gaits) {
        simdjson::dom::object gait;
        if (item.get_object().get(gait) != simdjson::SUCCESS) {
          fields.error(std::string("gaits[") + std::to_string(index) + "]", "expected object");
          ok = false;
          ++index;
          continue;
        }
        JsonFields nested = fields.indexed("gaits", index, gait);
        GaitDef parsed;
        if (!nested.string("kind", text, false)) {
          ok = false;
        } else if (!text.empty()) {
          if (const auto value = parse_gait_kind(text)) {
            parsed.kind = *value;
          } else {
            nested.error("kind", "unknown gait kind '" + text + "'");
            ok = false;
          }
        }
        ok &= read_speed_array(nested, "speed_m_s", parsed.speed_m_s);
        def.gaits.push_back(parsed);
        ++index;
      }
    }
  }

  if (fields.has("body_size_curve")) {
    simdjson::dom::array curve;
    if (!fields.array("body_size_curve", curve, true)) {
      ok = false;
    } else {
      std::size_t index = 0;
      for (const simdjson::dom::element item : curve) {
        simdjson::dom::object point;
        if (item.get_object().get(point) != simdjson::SUCCESS) {
          fields.error(std::string("body_size_curve[") + std::to_string(index) + "]",
                       "expected object");
          ok = false;
          ++index;
          continue;
        }
        JsonFields nested = fields.indexed("body_size_curve", index, point);
        BodySizePoint parsed;
        std::int64_t integer = 0;
        if (nested.integer("year", integer, false)) {
          parsed.year = as_u16(integer);
        } else {
          ok = false;
        }
        integer = 0;
        if (nested.integer("day", integer, false)) {
          parsed.day = as_u16(integer);
        } else {
          ok = false;
        }
        ok &= nested.number("size", parsed.size, false);
        def.body_size_curve.push_back(parsed);
        ++index;
      }
    }
  }

  std::int64_t integer = 0;
  if (fields.integer("max_age", integer, false)) {
    def.max_age = as_u16(integer);
  } else {
    ok = false;
  }

  if (fields.has("castes")) {
    simdjson::dom::array castes;
    if (!fields.array("castes", castes, true)) {
      ok = false;
    } else {
      std::size_t index = 0;
      for (const simdjson::dom::element item : castes) {
        simdjson::dom::object caste;
        if (item.get_object().get(caste) != simdjson::SUCCESS) {
          fields.error(std::string("castes[") + std::to_string(index) + "]", "expected object");
          ok = false;
          ++index;
          continue;
        }
        JsonFields nested = fields.indexed("castes", index, caste);
        CasteDef parsed;
        integer = 0;
        if (nested.integer("id", integer, false)) {
          parsed.id = as_u16(integer);
        } else {
          ok = false;
        }
        ok &= nested.string("key", parsed.key, false);
        ok &= nested.string("name_key", parsed.name_key, false);
        ok &= nested.boolean("male", parsed.male, false);
        ok &= nested.boolean("female", parsed.female, false);
        ok &= nested.number("size_multiplier", parsed.size_multiplier, false);
        ok &= read_interned(nested, "traits", sink.ctx.traits, parsed.traits, false);
        def.castes.push_back(std::move(parsed));
        ++index;
      }
    }
  }

  integer = 0;
  if (fields.integer("homeotherm_dk", integer, false)) {
    def.homeotherm_dk = as_u16(integer);
  } else {
    ok = false;
  }

  if (fields.has("comfort_band_dk")) {
    simdjson::dom::object band;
    if (!fields.object("comfort_band_dk", band, true)) {
      ok = false;
    } else {
      JsonFields nested = fields.child("comfort_band_dk", band);
      integer = 0;
      if (nested.integer("min_dk", integer, false)) {
        def.comfort_band_dk.min_dk = as_u16(integer);
      } else {
        ok = false;
      }
      integer = 0;
      if (nested.integer("max_dk", integer, false)) {
        def.comfort_band_dk.max_dk = as_u16(integer);
      } else {
        ok = false;
      }
    }
  }

  if (fields.has("vision")) {
    simdjson::dom::object vision;
    if (!fields.object("vision", vision, true)) {
      ok = false;
    } else {
      JsonFields nested = fields.child("vision", vision);
      ok &= nested.number("range_m", def.vision.range_m, false);
      ok &= nested.number("low_light_m", def.vision.low_light_m, false);
    }
  }

  if (fields.has("breath")) {
    simdjson::dom::object breath;
    if (!fields.object("breath", breath, true)) {
      ok = false;
    } else {
      JsonFields nested = fields.child("breath", breath);
      if (!nested.string("medium", text, false)) {
        ok = false;
      } else if (!text.empty()) {
        if (const auto value = parse_breath_medium(text)) {
          def.breath.medium = *value;
        } else {
          nested.error("medium", "unknown breath medium '" + text + "'");
          ok = false;
        }
      }
      ok &= nested.number("capacity_l", def.breath.capacity_l, false);
    }
  }

  std::vector<std::string> abilities;
  if (!read_string_array(fields, "abilities", abilities, false)) {
    ok = false;
  }
  for (const std::string& ability : abilities) {
    if (const auto value = parse_creature_ability(ability)) {
      def.abilities.push_back(*value);
    } else {
      fields.warn("abilities", "unknown creature ability '" + ability + "'");
    }
  }

  ok &= read_interned(fields, "traits", sink.ctx.traits, def.traits, false);
  ok &= read_tags(fields, sink.ctx.tags, "tags", def.tags, false);

  if (!ok) {
    return false;
  }
  sink.store.add_creature(std::move(def));
  return true;
}

// ---------------------------------------------------------------------------
// План тела
// ---------------------------------------------------------------------------

bool parse_body_plan(ParseSink& sink, const simdjson::dom::object& object) {
  JsonFields fields(sink.file, object, sink.result.errors, sink.result.warnings);
  BodyPlanDef def;
  bool ok = read_identity(fields, def.key, def.name_key, def.desc_key);

  ok &= read_def_refs(fields, sink.ctx.ids, "includes", DefKind::BodyPlan, def.includes, false,
                      sink.ctx.fail_on_unresolved_reference);

  if (fields.has("parts")) {
    simdjson::dom::array parts;
    if (!fields.array("parts", parts, true)) {
      ok = false;
    } else {
      std::size_t index = 0;
      for (const simdjson::dom::element item : parts) {
        simdjson::dom::object part;
        if (item.get_object().get(part) != simdjson::SUCCESS) {
          fields.error(std::string("parts[") + std::to_string(index) + "]", "expected object");
          ok = false;
          ++index;
          continue;
        }
        JsonFields nested = fields.indexed("parts", index, part);
        BodyPartDef parsed;
        std::int64_t integer = 0;
        if (nested.integer("id", integer, true)) {
          parsed.id = as_u16(integer);
        } else {
          ok = false;
        }
        integer = 0;
        if (nested.integer("parent", integer, false)) {
          parsed.parent = as_u16(integer);
        } else {
          ok = false;
        }
        ok &= nested.string("name_key", parsed.name_key, true);

        std::string text;
        if (!nested.string("category", text, false)) {
          ok = false;
        } else if (!text.empty()) {
          parsed.category = sink.ctx.body_categories.intern(text);
        }
        if (!nested.string("type", text, false)) {
          ok = false;
        } else if (!text.empty()) {
          parsed.type = sink.ctx.body_types.intern(text);
        }
        if (!nested.string("side", text, false)) {
          ok = false;
        } else if (!text.empty()) {
          if (const auto value = parse_body_part_side(text)) {
            parsed.side = *value;
          } else {
            nested.error("side", "unknown body part side '" + text + "'");
            ok = false;
          }
        }
        if (!nested.string("position", text, false)) {
          ok = false;
        } else if (!text.empty()) {
          if (const auto value = parse_body_part_position(text)) {
            parsed.position = *value;
          } else {
            nested.error("position", "unknown body part position '" + text + "'");
            ok = false;
          }
        }

        std::vector<std::string> relations;
        if (!read_string_array(nested, "relations", relations, false)) {
          ok = false;
        }
        for (const std::string& relation : relations) {
          const BodyPartRelationMask bit = parse_body_relation(relation);
          if (bit == 0) {
            nested.warn("relations", "unknown body relation '" + relation + "'");
          } else {
            parsed.relations = static_cast<BodyPartRelationMask>(parsed.relations | bit);
          }
        }

        if (!nested.has("relative_size") && nested.has("size")) {
          ok &= nested.number("size", parsed.relative_size, false);
        } else {
          ok &= nested.number("relative_size", parsed.relative_size, false);
        }

        if (nested.has("tissues")) {
          simdjson::dom::array tissues;
          if (!nested.array("tissues", tissues, true)) {
            ok = false;
          } else {
            std::size_t tissue_index = 0;
            for (const simdjson::dom::element tissue_item : tissues) {
              simdjson::dom::object tissue;
              if (tissue_item.get_object().get(tissue) != simdjson::SUCCESS) {
                nested.error(std::string("tissues[") + std::to_string(tissue_index) + "]",
                             "expected object");
                ok = false;
                ++tissue_index;
                continue;
              }
              JsonFields tissue_fields = nested.indexed("tissues", tissue_index, tissue);
              TissueTemplateRef parsed_tissue;
              std::string template_key;
              if (!tissue_fields.string("template", template_key, true)) {
                ok = false;
              } else {
                parsed_tissue.tissue_template = sink.ctx.tissue_templates.intern(template_key);
              }
              parsed_tissue.material =
                  read_def_ref(tissue_fields, sink.ctx.ids, "material", DefKind::Material, false,
                               sink.ctx.fail_on_unresolved_reference);
              ok &= tissue_fields.number("thickness_relative", parsed_tissue.thickness_relative,
                                         false);
              std::int64_t order = 0;
              if (tissue_fields.integer("order", order, false)) {
                parsed_tissue.order = as_u8(order);
              } else {
                ok = false;
              }
              std::string shape;
              if (!tissue_fields.string("shape", shape, false)) {
                ok = false;
              } else if (!shape.empty()) {
                if (const auto value = parse_tissue_shape(shape)) {
                  parsed_tissue.shape = *value;
                } else {
                  tissue_fields.error("shape", "unknown tissue shape '" + shape + "'");
                  ok = false;
                }
              }
              std::vector<std::string> flags;
              if (!read_string_array(tissue_fields, "flags", flags, false)) {
                ok = false;
              }
              for (const std::string& flag : flags) {
                const TissueFlagMask bit = parse_tissue_flag(flag);
                if (bit == 0) {
                  tissue_fields.warn("flags", "unknown tissue flag '" + flag + "'");
                } else {
                  parsed_tissue.flags = static_cast<TissueFlagMask>(parsed_tissue.flags | bit);
                }
              }
              parsed.tissues.push_back(parsed_tissue);
              ++tissue_index;
            }
          }
        }

        if (nested.has("tissue_thickness_m")) {
          simdjson::dom::array thickness;
          if (!nested.array("tissue_thickness_m", thickness, true)) {
            ok = false;
          } else if (thickness.size() != parsed.fast_tissue_thickness_m.size()) {
            nested.error("tissue_thickness_m", "expected exactly 6 thicknesses");
            ok = false;
          } else {
            std::size_t thick_index = 0;
            for (const simdjson::dom::element value : thickness) {
              double number = 0.0;
              if (value.get_double().get(number) != simdjson::SUCCESS) {
                nested.error("tissue_thickness_m", "expected numbers");
                ok = false;
              } else {
                parsed.fast_tissue_thickness_m[thick_index] = static_cast<float>(number);
              }
              ++thick_index;
            }
            parsed.has_fast_tissues = true;
          }
        }

        std::vector<std::string> functions;
        if (!read_string_array(nested, "functions", functions, false)) {
          ok = false;
        }
        for (const std::string& function : functions) {
          const auto bit = parse_body_function(function);
          if (static_cast<std::uint32_t>(bit) == 0) {
            nested.warn("functions", "unknown body function '" + function + "'");
          } else {
            parsed.functions |= static_cast<std::uint32_t>(bit);
          }
        }

        ok &= nested.boolean("vital", parsed.vital, false);
        def.parts.push_back(std::move(parsed));
        ++index;
      }
    }
  }

  if (!ok) {
    return false;
  }
  sink.store.add_body_plan(std::move(def));
  return true;
}

// ---------------------------------------------------------------------------
// Фракция
// ---------------------------------------------------------------------------

bool parse_faction(ParseSink& sink, const simdjson::dom::object& object) {
  JsonFields fields(sink.file, object, sink.result.errors, sink.result.warnings);
  FactionDef def;
  bool ok = read_identity(fields, def.key, def.name_key, def.desc_key);

  ok &= fields.string("archetype", def.archetype, false);
  ok &= fields.number("aggression", def.aggression, false);
  ok &= fields.number("trade", def.trade, false);
  std::int64_t integer = 0;
  if (fields.integer("tech_level", integer, false)) {
    def.tech_level = as_u8(integer);
  } else {
    ok = false;
  }

  ok &= read_interned(fields, "ethics", sink.ctx.ethics, def.ethics, false);
  ok &= read_interned(fields, "values", sink.ctx.values, def.values, false);

  if (fields.has("positions")) {
    simdjson::dom::array positions;
    if (!fields.array("positions", positions, true)) {
      ok = false;
    } else {
      std::size_t index = 0;
      for (const simdjson::dom::element item : positions) {
        simdjson::dom::object position;
        if (item.get_object().get(position) != simdjson::SUCCESS) {
          fields.error(std::string("positions[") + std::to_string(index) + "]", "expected object");
          ok = false;
          ++index;
          continue;
        }
        JsonFields nested = fields.indexed("positions", index, position);
        FactionPosition parsed;
        integer = 1;
        if (nested.integer("number", integer, false)) {
          parsed.number = as_u16(integer == 0 ? 1 : integer);
        } else {
          ok = false;
        }
        std::string text;
        if (!nested.string("succession", text, false)) {
          ok = false;
        } else if (!text.empty()) {
          if (const auto value = parse_faction_succession(text)) {
            parsed.succession = *value;
          } else {
            nested.error("succession", "unknown succession '" + text + "'");
            ok = false;
          }
        }
        std::vector<std::string> responsibilities;
        if (!read_string_array(nested, "responsibilities", responsibilities, false)) {
          ok = false;
        }
        for (const std::string& responsibility : responsibilities) {
          const FactionResponsibilityMask bit = parse_faction_responsibility(responsibility);
          if (bit == 0) {
            nested.warn("responsibilities", "unknown responsibility '" + responsibility + "'");
          } else {
            parsed.responsibilities =
                static_cast<FactionResponsibilityMask>(parsed.responsibilities | bit);
          }
        }
        integer = 0;
        if (nested.integer("appointed_by", integer, false)) {
          parsed.appointed_by = as_u16(integer);
        } else {
          ok = false;
        }
        ok &= nested.boolean("squad", parsed.squad, false);
        ok &= read_tags(nested, sink.ctx.tags, "requirements", parsed.requirements, false);
        def.positions.push_back(std::move(parsed));
        ++index;
      }
    }
  }

  ok &= read_def_refs(fields, sink.ctx.ids, "currencies", DefKind::Item, def.currencies, false,
                      sink.ctx.fail_on_unresolved_reference);
  ok &= read_interned(fields, "permitted_jobs", sink.ctx.jobs, def.permitted_jobs, false);
  ok &= read_recipe_stacks(fields, sink.ctx.ids, "equipment", def.equipment, false,
                           sink.ctx.fail_on_unresolved_reference);

  if (fields.has("sites")) {
    simdjson::dom::array sites;
    if (!fields.array("sites", sites, true)) {
      ok = false;
    } else {
      for (const simdjson::dom::element item : sites) {
        std::int64_t value = 0;
        if (item.get_int64().get(value) != simdjson::SUCCESS) {
          fields.error("sites", "expected array of integers");
          ok = false;
          break;
        }
        def.sites.push_back(as_u16(value));
      }
    }
  }

  ok &= read_interned(fields, "biomes", sink.ctx.biomes, def.biomes, false);
  ok &= read_interned(fields, "religions", sink.ctx.religions, def.religions, false);

  integer = def.max_pop;
  if (fields.integer("max_pop", integer, false)) {
    def.max_pop = as_u32(integer);
  } else {
    ok = false;
  }

  ok &= read_tags(fields, sink.ctx.tags, "tags", def.tags, false);
  if (!ok) {
    return false;
  }
  sink.store.add_faction(std::move(def));
  return true;
}

} // namespace nd::data::loader_detail
