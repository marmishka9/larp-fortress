#include "data_validator.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "registry_store.hpp"
#include "tag_table.hpp"

namespace nd::data {

namespace {

constexpr std::size_t kKindCount = static_cast<std::size_t>(DefKind::Count);

bool contains_tag(const std::vector<TagId>& tags, TagId tag) {
  return std::find(tags.begin(), tags.end(), tag) != tags.end();
}

template <typename Def, typename Fn>
void for_each_def(const Registry& view, std::size_t count, DefKind kind, Fn&& fn) {
  for (std::size_t position = 1; position <= count; ++position) {
    const auto ref = view.def(kind, static_cast<DefId>(position));
    if (!ref.has_value()) {
      continue;
    }
    if (const Def* const* def = std::get_if<const Def*>(&*ref)) {
      fn(**def);
    }
  }
}

std::string format_issues(const std::vector<ValidationIssue>& issues, std::size_t max) {
  std::string result;
  const std::size_t limit = std::min(max, issues.size());
  for (std::size_t index = 0; index < limit; ++index) {
    if (index != 0) {
      result.push_back('\n');
    }
    result.append(issues[index].format());
  }
  if (issues.size() > limit) {
    result.append("\n... и ещё ");
    result.append(std::to_string(issues.size() - limit));
  }
  return result;
}

class Checker {
public:
  Checker(const RegistryStore& store, const TagTable& tags, const ValidationSources& sources,
          ValidationReport& report)
      : view_(store.view()), tags_(tags), sources_(sources), report_(report) {
    for (std::size_t index = 0; index < kKindCount; ++index) {
      counts_[index] = store.size(static_cast<DefKind>(index));
    }
  }

  void run() {
    collect_machine_tags();
    check_materials();
    check_items();
    check_creatures();
    check_body_plans();
    check_recipes();
    check_machines();
    check_factions();
    check_syndromes();
    check_interactions();
    check_plants();
    check_tools();
    check_reachability();
  }

private:
  [[nodiscard]] std::string source_of(std::string_view key) const {
    const auto it = sources_.find(key);
    return it == sources_.end() ? std::string{} : it->second;
  }

  void add_issue(std::vector<ValidationIssue>& out, ValidationCode code, std::string_view key,
                 std::string_view field, std::string message) const {
    ValidationIssue issue;
    issue.code = code;
    issue.file = source_of(key);
    issue.field = std::string(field);
    issue.message = std::move(message);
    issue.key = std::string(key);
    out.push_back(std::move(issue));
  }

  void error(ValidationCode code, std::string_view key, std::string_view field,
             std::string message) const {
    add_issue(report_.errors, code, key, field, std::move(message));
  }

  void warning(ValidationCode code, std::string_view key, std::string_view field,
               std::string message) const {
    add_issue(report_.warnings, code, key, field, std::move(message));
  }

  [[nodiscard]] std::size_t count(DefKind kind) const {
    return counts_[static_cast<std::size_t>(kind)];
  }

  void check_ref(DefKind kind, DefId id, std::string_view owner, std::string_view field) const {
    if (id == kInvalidDef) {
      return;
    }
    if (view_.def(kind, id).has_value()) {
      return;
    }
    std::string message = "unresolved reference: ";
    message.append(def_kind_prefix(kind));
    message.append(" id ");
    message.append(std::to_string(id));
    error(ValidationCode::UnresolvedReference, owner, field, std::move(message));
  }

  void check_any_ref(DefId id, std::string_view owner, std::string_view field) const {
    if (id == kInvalidDef) {
      return;
    }
    static constexpr DefKind kStackKinds[] = {DefKind::Item, DefKind::Material, DefKind::Fluid,
                                              DefKind::Gas};
    for (const DefKind kind : kStackKinds) {
      if (view_.def(kind, id).has_value()) {
        return;
      }
    }
    std::string message = "unresolved reference: id ";
    message.append(std::to_string(id));
    message.append(" not found in item/material/fluid/gas");
    error(ValidationCode::UnresolvedReference, owner, field, std::move(message));
  }

  void check_item_key(std::string_view owner, std::string_view field, std::string_view key) const {
    if (key.empty()) {
      return;
    }
    const auto colon = key.find(':');
    if (colon == std::string_view::npos) {
      if (view_.find(DefKind::Item, key) != kInvalidDef) {
        return;
      }
      error(ValidationCode::UnresolvedReference, owner, field,
            "unresolved item reference '" + std::string(key) + "'");
      return;
    }
    const std::string_view prefix = key.substr(0, colon);
    if (prefix == "item") {
      if (view_.find(DefKind::Item, key) != kInvalidDef) {
        return;
      }
      error(ValidationCode::UnresolvedReference, owner, field,
            "unresolved item reference '" + std::string(key) + "'");
      return;
    }
    if (prefix == "ammo") {
      std::string full = "item:";
      full.append(key.substr(colon + 1));
      if (view_.find(DefKind::Item, full) != kInvalidDef) {
        return;
      }
      error(ValidationCode::UnresolvedReference, owner, field,
            "unresolved item reference '" + std::string(key) + "'");
      return;
    }
    error(ValidationCode::InvalidReference, owner, field,
          "reference '" + std::string(key) + "' is not an item");
  }

  void collect_machine_tags() {
    machine_recipe_tags_.clear();
    machine_recipe_tags_.reserve(count(DefKind::Machine));
    for_each_def<MachineDef>(
        view_, count(DefKind::Machine), DefKind::Machine,
        [this](const MachineDef& machine) { machine_recipe_tags_.push_back(machine.recipe_tags); });
  }

  [[nodiscard]] bool recipe_has_machine(const RecipeDef& recipe) const {
    if (recipe.machine_tags.empty()) {
      return true; // ручная работа без станка
    }
    for (const std::vector<TagId>& machine_tags : machine_recipe_tags_) {
      bool all = true;
      for (const TagId tag : recipe.machine_tags) {
        if (!contains_tag(machine_tags, tag)) {
          all = false;
          break;
        }
      }
      if (all) {
        return true;
      }
    }
    return false;
  }

  void check_materials() const {
    for_each_def<MaterialDef>(
        view_, count(DefKind::Material), DefKind::Material, [this](const MaterialDef& material) {
          for (std::size_t index = 0; index < material.reaction_products.size(); ++index) {
            check_ref(DefKind::Material, material.reaction_products[index].material, material.key,
                      "reaction_products[" + std::to_string(index) + "].material");
          }
          check_ref(DefKind::Fluid, material.phase_links.liquid_fluid, material.key,
                    "phase_links.liquid");
          check_ref(DefKind::Gas, material.phase_links.gas_fluid, material.key, "phase_links.gas");
        });
  }

  void check_items() const {
    for_each_def<ItemDef>(view_, count(DefKind::Item), DefKind::Item, [this](const ItemDef& item) {
      if (item.weapon.has_value()) {
        check_item_key(item.key, "weapon.ammo", item.weapon->ammo);
      }
      if (item.tool.has_value()) {
        check_ref(DefKind::Skill, static_cast<DefId>(item.tool->skill), item.key, "tool.skill");
      }
    });
  }

  void check_attack_selector(const CreatureAttack& attack, const BodyPlanDef* body,
                             std::string_view owner, std::string_view field) const {
    // Селектор по категории/типу — семантика контента (категории могут
    // приходить из includes), а не DefId-ссылка. Проверяем только явный part,
    // и то предупреждением: part может быть объявлен во включаемом body plan.
    if (body == nullptr || attack.selector.by != BodySelectorBy::Part ||
        attack.selector.part == 0) {
      return;
    }
    const auto matches = [&attack](const BodyPartDef& part) {
      return part.id == attack.selector.part;
    };
    if (std::any_of(body->parts.begin(), body->parts.end(), matches)) {
      return;
    }
    warning(ValidationCode::UnknownBodyPart, owner, field,
            "body selector part " + std::to_string(attack.selector.part) +
                " is not declared in the body plan");
  }

  void check_creatures() const {
    for_each_def<CreatureDef>(
        view_, count(DefKind::Creature), DefKind::Creature, [this](const CreatureDef& creature) {
          check_ref(DefKind::BodyPlan, static_cast<DefId>(creature.body), creature.key, "body");
          const BodyPlanDef* body = view_.body_plan(creature.body);
          for (std::size_t index = 0; index < creature.attacks.size(); ++index) {
            const CreatureAttack& attack = creature.attacks[index];
            const std::string prefix = "attacks[" + std::to_string(index) + "]";
            check_ref(DefKind::Skill, static_cast<DefId>(attack.skill), creature.key,
                      prefix + ".skill");
            if (attack.inject.has_value()) {
              check_ref(DefKind::Material, attack.inject->material, creature.key,
                        prefix + ".inject.material");
            }
            check_attack_selector(attack, body, creature.key, prefix + ".selector");
          }
        });
  }

  void check_body_plans() const {
    for_each_def<BodyPlanDef>(
        view_, count(DefKind::BodyPlan), DefKind::BodyPlan, [this](const BodyPlanDef& body) {
          for (std::size_t index = 0; index < body.includes.size(); ++index) {
            const DefId include = body.includes[index];
            check_ref(DefKind::BodyPlan, include, body.key,
                      "includes[" + std::to_string(index) + "]");
            if (include != kInvalidDef && static_cast<DefId>(body.id) == include) {
              error(ValidationCode::SelfReference, body.key,
                    "includes[" + std::to_string(index) + "]", "body plan includes itself");
            }
          }
          const auto has_part = [&body](BodyPartId id) {
            return std::any_of(body.parts.begin(), body.parts.end(),
                               [id](const BodyPartDef& part) { return part.id == id; });
          };
          for (std::size_t index = 0; index < body.parts.size(); ++index) {
            const BodyPartDef& part = body.parts[index];
            const std::string prefix = "parts[" + std::to_string(index) + "]";
            if (part.parent != 0 && !has_part(part.parent)) {
              error(ValidationCode::UnknownBodyPart, body.key, prefix + ".parent",
                    "unknown parent body part id " + std::to_string(part.parent));
            }
            for (std::size_t tissue_index = 0; tissue_index < part.tissues.size(); ++tissue_index) {
              check_ref(DefKind::Material, part.tissues[tissue_index].material, body.key,
                        prefix + ".tissues[" + std::to_string(tissue_index) + "].material");
            }
          }
        });
  }

  void check_recipes() {
    recipe_machine_ok_.assign(count(DefKind::Recipe) + 1, false);
    for_each_def<RecipeDef>(
        view_, count(DefKind::Recipe), DefKind::Recipe, [this](const RecipeDef& recipe) {
          for (std::size_t index = 0; index < recipe.inputs.size(); ++index) {
            const ReagentSelector& selector = recipe.inputs[index];
            const std::string prefix = "inputs[" + std::to_string(index) + "]";
            check_ref(selector.kind, selector.def, recipe.key, prefix + ".def");
            check_ref(DefKind::Material, selector.material, recipe.key, prefix + ".material");
            check_any_ref(selector.contains, recipe.key, prefix + ".contains");
          }
          const auto check_products = [this, &recipe](const std::vector<ProductDef>& products,
                                                      std::string_view name) {
            for (std::size_t index = 0; index < products.size(); ++index) {
              const ProductDef& product = products[index];
              const std::string prefix = std::string(name) + "[" + std::to_string(index) + "]";
              check_ref(product.kind, product.def, recipe.key, prefix + ".def");
              check_ref(DefKind::Material, product.material, recipe.key, prefix + ".material");
            }
          };
          check_products(recipe.outputs, "outputs");
          check_products(recipe.byproducts, "byproducts");
          for (std::size_t index = 0; index < recipe.tools.size(); ++index) {
            check_ref(DefKind::Tool, recipe.tools[index], recipe.key,
                      "tools[" + std::to_string(index) + "]");
          }
          check_ref(DefKind::Skill, static_cast<DefId>(recipe.skill), recipe.key, "skill");

          const bool machine_ok = recipe_has_machine(recipe);
          recipe_machine_ok_[static_cast<std::size_t>(recipe.id)] = machine_ok;
          if (!machine_ok) {
            error(ValidationCode::RecipeWithoutMachine, recipe.key, "machine_tags",
                  "recipe '" + recipe.key + "' has no machine matching machine_tags");
          }
        });
  }

  void check_machines() const {
    for_each_def<MachineDef>(
        view_, count(DefKind::Machine), DefKind::Machine, [this](const MachineDef& machine) {
          for (std::size_t index = 0; index < machine.build_cost.size(); ++index) {
            const RecipeStack& stack = machine.build_cost[index];
            const std::string prefix = "build_cost[" + std::to_string(index) + "]";
            check_ref(stack.kind, stack.def, machine.key, prefix + ".def");
            check_ref(DefKind::Material, stack.material, machine.key, prefix + ".material");
          }
          check_ref(DefKind::Skill, static_cast<DefId>(machine.build_skill), machine.key,
                    "build_skill");
          for (std::size_t index = 0; index < machine.allowed_skills.size(); ++index) {
            check_ref(DefKind::Skill, static_cast<DefId>(machine.allowed_skills[index]),
                      machine.key, "allowed_skills[" + std::to_string(index) + "]");
          }
          if (machine.size.x < 1 || machine.size.y < 1 || machine.size.z < 1) {
            error(ValidationCode::InvalidSize, machine.key, "size",
                  "machine size axes must be >= 1");
          }
          for (std::size_t index = 0; index < machine.ports.size(); ++index) {
            const MachinePort& port = machine.ports[index];
            if (port.capacity < 0.0f) {
              error(ValidationCode::InvalidCapacity, machine.key,
                    "ports[" + std::to_string(index) + "].capacity",
                    "machine port capacity must be >= 0");
            }
          }
        });
  }

  void check_factions() const {
    for_each_def<FactionDef>(
        view_, count(DefKind::Faction), DefKind::Faction, [this](const FactionDef& faction) {
          for (std::size_t index = 0; index < faction.currencies.size(); ++index) {
            check_ref(DefKind::Item, faction.currencies[index], faction.key,
                      "currencies[" + std::to_string(index) + "]");
          }
          for (std::size_t index = 0; index < faction.equipment.size(); ++index) {
            const RecipeStack& stack = faction.equipment[index];
            const std::string prefix = "equipment[" + std::to_string(index) + "]";
            check_ref(stack.kind, stack.def, faction.key, prefix + ".def");
            check_ref(DefKind::Material, stack.material, faction.key, prefix + ".material");
          }
          for (std::size_t index = 0; index < faction.sites.size(); ++index) {
            if (faction.sites[index] == 0) {
              warning(ValidationCode::InvalidSite, faction.key,
                      "sites[" + std::to_string(index) + "]",
                      "worldgen site id 0 is not a valid site");
            }
          }
        });
  }

  void check_syndromes() const {
    for_each_def<SyndromeDef>(
        view_, count(DefKind::Syndrome), DefKind::Syndrome, [this](const SyndromeDef& syndrome) {
          for (std::size_t index = 0; index < syndrome.immune_creatures.size(); ++index) {
            check_ref(DefKind::Creature, syndrome.immune_creatures[index], syndrome.key,
                      "immune_creatures[" + std::to_string(index) + "]");
          }
          for (std::size_t index = 0; index < syndrome.effects.size(); ++index) {
            check_ref(DefKind::Condition, syndrome.effects[index].condition, syndrome.key,
                      "effects[" + std::to_string(index) + "].condition");
          }
        });
  }

  void check_interactions() const {
    for_each_def<InteractionDef>(view_, count(DefKind::Interaction), DefKind::Interaction,
                                 [this](const InteractionDef& interaction) {
                                   for (std::size_t index = 0; index < interaction.targets.size();
                                        ++index) {
                                     const InteractionTarget& target = interaction.targets[index];
                                     if (target.kind == DefKind::Count && target.location == 0) {
                                       warning(ValidationCode::InvalidLocation, interaction.key,
                                               "targets[" + std::to_string(index) + "].location",
                                               "location target has no location id");
                                     }
                                   }
                                 });
  }

  void check_plants() const {
    for_each_def<PlantDef>(
        view_, count(DefKind::Plant), DefKind::Plant, [this](const PlantDef& plant) {
          for (std::size_t index = 0; index < plant.growths.size(); ++index) {
            const PlantGrowth& growth = plant.growths[index];
            const std::string prefix = "growths[" + std::to_string(index) + "]";
            check_ref(DefKind::Item, growth.item, plant.key, prefix + ".item");
            check_ref(DefKind::Material, growth.material, plant.key, prefix + ".material");
          }
          for (std::size_t index = 0; index < plant.seeds.size(); ++index) {
            const PlantSeed& seed = plant.seeds[index];
            const std::string prefix = "seeds[" + std::to_string(index) + "]";
            check_ref(DefKind::Item, seed.item, plant.key, prefix + ".item");
            check_ref(DefKind::Skill, static_cast<DefId>(seed.skill), plant.key, prefix + ".skill");
          }
          for (std::size_t index = 0; index < plant.byproducts.size(); ++index) {
            const RecipeStack& stack = plant.byproducts[index];
            const std::string prefix = "byproducts[" + std::to_string(index) + "]";
            check_ref(stack.kind, stack.def, plant.key, prefix + ".def");
            check_ref(DefKind::Material, stack.material, plant.key, prefix + ".material");
          }
        });
  }

  void check_tools() const {
    for_each_def<ToolDef>(view_, count(DefKind::Tool), DefKind::Tool, [this](const ToolDef& tool) {
      check_ref(DefKind::Skill, static_cast<DefId>(tool.skill), tool.key, "skill");
    });
  }

  // -------------------------------------------------------------------------
  // Reachability
  // -------------------------------------------------------------------------

  void init_available() {
    for (std::size_t kind = 0; kind < kKindCount; ++kind) {
      available_[kind].assign(counts_[kind] + 1, false);
    }
    // Природное сырьё: материалы, жидкости и газы доступны с начала игры.
    for (const DefKind kind : {DefKind::Material, DefKind::Fluid, DefKind::Gas}) {
      std::vector<bool>& slot = available_[static_cast<std::size_t>(kind)];
      for (std::size_t id = 1; id < slot.size(); ++id) {
        slot[id] = true;
      }
    }
    const TagId raw = tags_.find("tag:raw");
    const TagId debug = tags_.find("tag:debug");
    for (std::size_t id = 1; id <= counts_[static_cast<std::size_t>(DefKind::Item)]; ++id) {
      const ItemDef* item = view_.item(static_cast<DefId>(id));
      if (item == nullptr) {
        continue;
      }
      if ((raw != TagTable::kNoTag && contains_tag(item->tags, raw)) ||
          (debug != TagTable::kNoTag && contains_tag(item->tags, debug))) {
        available_[static_cast<std::size_t>(DefKind::Item)][id] = true;
      }
    }
  }

  [[nodiscard]] bool available(DefKind kind, DefId id) const {
    if (!is_valid_def_kind(kind) || id == kInvalidDef) {
      return false;
    }
    const std::size_t index = static_cast<std::size_t>(kind);
    return id < available_[index].size() && available_[index][id];
  }

  bool mark_available(DefKind kind, DefId id) {
    if (!is_valid_def_kind(kind) || id == kInvalidDef) {
      return false;
    }
    const std::size_t index = static_cast<std::size_t>(kind);
    if (id >= available_[index].size() || available_[index][id]) {
      return false;
    }
    available_[index][id] = true;
    return true;
  }

  [[nodiscard]] bool def_has_tag(DefKind kind, DefId id, TagId tag) const {
    switch (kind) {
    case DefKind::Material: {
      const MaterialDef* def = view_.material(id);
      return def != nullptr && contains_tag(def->tags, tag);
    }
    case DefKind::Item: {
      const ItemDef* def = view_.item(id);
      return def != nullptr && contains_tag(def->tags, tag);
    }
    case DefKind::Fluid: {
      const FluidDef* def = view_.fluid(id);
      return def != nullptr && contains_tag(def->tags, tag);
    }
    case DefKind::Gas: {
      const GasDef* def = view_.gas(id);
      return def != nullptr && contains_tag(def->tags, tag);
    }
    case DefKind::Tool: {
      const ToolDef* def = view_.tool(id);
      return def != nullptr && contains_tag(def->tags, tag);
    }
    case DefKind::Condition: {
      const ConditionDef* def = view_.condition(id);
      return def != nullptr && contains_tag(def->tags, tag);
    }
    case DefKind::Thought: {
      const ThoughtDef* def = view_.thought(id);
      return def != nullptr && contains_tag(def->tags, tag);
    }
    case DefKind::Skill: {
      const SkillDef* def = view_.skill(id);
      return def != nullptr && contains_tag(def->tags, tag);
    }
    case DefKind::Event: {
      const EventDef* def = view_.event(id);
      return def != nullptr && contains_tag(def->tags, tag);
    }
    case DefKind::Syndrome: {
      const SyndromeDef* def = view_.syndrome(id);
      return def != nullptr && contains_tag(def->tags, tag);
    }
    case DefKind::Interaction: {
      const InteractionDef* def = view_.interaction(id);
      return def != nullptr && contains_tag(def->tags, tag);
    }
    case DefKind::Plant: {
      const PlantDef* def = view_.plant(id);
      return def != nullptr && contains_tag(def->tags, tag);
    }
    case DefKind::Creature:
    case DefKind::Recipe:
    case DefKind::Machine:
    case DefKind::Faction:
    case DefKind::BodyPlan:
    case DefKind::Count:
      break;
    }
    return false;
  }

  [[nodiscard]] bool any_available_with_tag(DefKind kind, TagId tag) const {
    if (!is_valid_def_kind(kind) || tag == TagTable::kNoTag) {
      return false;
    }
    const std::size_t total = counts_[static_cast<std::size_t>(kind)];
    for (std::size_t id = 1; id <= total; ++id) {
      if (!available(kind, static_cast<DefId>(id))) {
        continue;
      }
      if (def_has_tag(kind, static_cast<DefId>(id), tag)) {
        return true;
      }
    }
    return false;
  }

  [[nodiscard]] bool any_available_id(DefId id) const {
    for (const DefKind kind : {DefKind::Item, DefKind::Material, DefKind::Fluid, DefKind::Gas}) {
      if (available(kind, id)) {
        return true;
      }
    }
    return false;
  }

  [[nodiscard]] bool selector_ready(const ReagentSelector& selector) const {
    if (selector.empty) {
      return true;
    }
    bool constrained = false;
    bool ready = true;
    if (selector.def != kInvalidDef) {
      constrained = true;
      ready = ready && available(selector.kind, selector.def);
    }
    if (selector.material != kInvalidDef) {
      constrained = true;
      ready = ready && available(DefKind::Material, selector.material);
    }
    if (selector.tag != TagTable::kNoTag) {
      constrained = true;
      ready = ready && any_available_with_tag(selector.kind, selector.tag);
    }
    if (selector.contains != kInvalidDef) {
      constrained = true;
      ready = ready && any_available_id(selector.contains);
    }
    if (selector.reaction_class != 0 || selector.body_component != 0) {
      // Внутренние id вне словаря DataValidator: считаем селектор выполнимым,
      // если он не требует конкретного дефа/тега.
      constrained = true;
    }
    return !constrained || ready;
  }

  [[nodiscard]] bool recipe_inputs_ready(const RecipeDef& recipe) const {
    return std::all_of(
        recipe.inputs.begin(), recipe.inputs.end(),
        [this](const ReagentSelector& selector) { return selector_ready(selector); });
  }

  bool apply_products(const std::vector<ProductDef>& products) {
    bool newly_available = false;
    for (const ProductDef& product : products) {
      if (product.probability_pct == 0) {
        continue;
      }
      newly_available = mark_available(product.kind, product.def) || newly_available;
    }
    return newly_available;
  }

  void check_reachability() {
    init_available();
    std::vector<bool> applied(counts_[static_cast<std::size_t>(DefKind::Recipe)] + 1, false);
    bool changed = true;
    while (changed) {
      changed = false;
      for (std::size_t id = 1; id < applied.size(); ++id) {
        if (applied[id]) {
          continue;
        }
        const RecipeDef* recipe = view_.recipe(static_cast<DefId>(id));
        if (recipe == nullptr) {
          continue;
        }
        if (!recipe_machine_ok_[id]) {
          continue;
        }
        if (!recipe_inputs_ready(*recipe)) {
          continue;
        }
        applied[id] = true;
        changed = apply_products(recipe->outputs) || changed;
        changed = apply_products(recipe->byproducts) || changed;
      }
    }

    const TagId raw = tags_.find("tag:raw");
    const TagId debug = tags_.find("tag:debug");
    for (std::size_t id = 1; id <= counts_[static_cast<std::size_t>(DefKind::Item)]; ++id) {
      const DefId def_id = static_cast<DefId>(id);
      if (available(DefKind::Item, def_id)) {
        continue;
      }
      const ItemDef* item = view_.item(def_id);
      if (item == nullptr) {
        continue;
      }
      if ((raw != TagTable::kNoTag && contains_tag(item->tags, raw)) ||
          (debug != TagTable::kNoTag && contains_tag(item->tags, debug))) {
        continue;
      }
      report_.orphans.push_back(item->key);
      warning(ValidationCode::UnreachableItem, item->key, "",
              "unreachable item '" + item->key +
                  "' (no reachable recipe produces it and it is not tagged raw/debug)");
    }
    // Контракт поля: ключи по возрастанию, независимо от порядка DefId.
    std::sort(report_.orphans.begin(), report_.orphans.end());
  }

  Registry view_;
  const TagTable& tags_;
  const ValidationSources& sources_;
  ValidationReport& report_;
  std::array<std::size_t, kKindCount> counts_{};
  std::vector<std::vector<TagId>> machine_recipe_tags_;
  std::vector<bool> recipe_machine_ok_;
  std::array<std::vector<bool>, kKindCount> available_{};
};

} // namespace

std::string ValidationIssue::format() const {
  std::string result = file.empty() ? key : file;
  if (!field.empty()) {
    result.push_back(':');
    result.append(field);
  }
  result.append(": ");
  if (code != ValidationCode::Count) {
    result.push_back('[');
    result.append(validation_code_name(code));
    result.append("] ");
  }
  result.append(message);
  return result;
}

std::vector<ValidationCategory> ValidationReport::categories() const {
  std::array<ValidationCategory, static_cast<std::size_t>(ValidationCode::Count)> counts{};
  for (std::size_t index = 0; index < counts.size(); ++index) {
    counts[index].code = static_cast<ValidationCode>(index);
  }
  const auto add = [&counts](const ValidationIssue& issue, bool is_error) {
    const std::size_t index = static_cast<std::size_t>(issue.code);
    if (index >= counts.size()) {
      return;
    }
    if (is_error) {
      ++counts[index].errors;
    } else {
      ++counts[index].warnings;
    }
  };
  for (const ValidationIssue& issue : errors) {
    add(issue, true);
  }
  for (const ValidationIssue& issue : warnings) {
    add(issue, false);
  }
  std::vector<ValidationCategory> result;
  for (const ValidationCategory& category : counts) {
    if (category.total() != 0) {
      result.push_back(category);
    }
  }
  return result;
}

std::string ValidationReport::format_summary() const {
  std::string result = "defs: ";
  result.append(std::to_string(defs_checked));
  result.append(", errors: ");
  result.append(std::to_string(errors.size()));
  result.append(", warnings: ");
  result.append(std::to_string(warnings.size()));
  const std::vector<ValidationCategory> by_category = categories();
  if (!by_category.empty()) {
    result.append(" (");
    for (std::size_t index = 0; index < by_category.size(); ++index) {
      if (index != 0) {
        result.append(", ");
      }
      result.append(validation_code_name(by_category[index].code));
      result.push_back('=');
      result.append(std::to_string(by_category[index].total()));
    }
    result.push_back(')');
  }
  if (!orphans.empty()) {
    result.append(", orphans: ");
    result.append(std::to_string(orphans.size()));
  }
  if (elapsed_ms > 0.0) {
    char elapsed[32];
    std::snprintf(elapsed, sizeof(elapsed), ", %.1f ms", elapsed_ms);
    result.append(elapsed);
  }
  return result;
}

std::string ValidationReport::format_errors(std::size_t max) const {
  return format_issues(errors, max);
}

std::string ValidationReport::format_warnings(std::size_t max) const {
  return format_issues(warnings, max);
}

ValidationReport DataValidator::validate(const RegistryStore& store, const TagTable& tags,
                                         const ValidationSources& sources) const {
  ValidationReport report;
  if (!store.finalized()) {
    // Нефинализированный store: view() пуст, ссылки проверить нельзя.
    // Пустой набор сюда не попадает по контракту validate_data(): у пустого
    // набора нет версии (RegistryStore публикует её только при первом add_*),
    // поэтому validate_data() возвращает пустой отчёт, не вызывая валидатор.
    ValidationIssue issue;
    issue.code = ValidationCode::StoreNotFinalized;
    issue.message = "registry store is not finalized";
    report.errors.push_back(std::move(issue));
    return report;
  }
  report.defs_checked = store.size();
  Checker checker(store, tags, sources, report);
  checker.run();
  return report;
}

} // namespace nd::data
