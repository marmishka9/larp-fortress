#include "data.hpp"

namespace nd {

void register_data() {
  // TODO(M2): загрузка дефов (data/*.json) и реестры появятся в M2.
}

// Реестр пока пуст: любой запрос — «нет такого дефа». Владелец Impl —
// data-модуль; заглушка его не создаёт.
struct Registry::Impl {};

const MaterialDef* Registry::material(DefId) const {
  (void)impl_; // v0.1: view is intentionally empty until M2
  return nullptr;
}
const ItemDef* Registry::item(DefId) const {
  return nullptr;
}
const CreatureDef* Registry::creature(DefId) const {
  return nullptr;
}
const RecipeDef* Registry::recipe(DefId) const {
  return nullptr;
}
const MachineDef* Registry::machine(DefId) const {
  return nullptr;
}
const FactionDef* Registry::faction(DefId) const {
  return nullptr;
}
const BodyPlanDef* Registry::body_plan(BodyPlanId) const {
  return nullptr;
}
const ConditionDef* Registry::condition(DefId) const {
  return nullptr;
}
const ThoughtDef* Registry::thought(DefId) const {
  return nullptr;
}
const SkillDef* Registry::skill(SkillId) const {
  return nullptr;
}
const FluidDef* Registry::fluid(DefId) const {
  return nullptr;
}
const GasDef* Registry::gas(DefId) const {
  return nullptr;
}
const ToolDef* Registry::tool(DefId) const {
  return nullptr;
}
const EventDef* Registry::event(DefId) const {
  return nullptr;
}
const SyndromeDef* Registry::syndrome(DefId) const {
  return nullptr;
}
const InteractionDef* Registry::interaction(DefId) const {
  return nullptr;
}
const PlantDef* Registry::plant(DefId) const {
  return nullptr;
}

const TagId* Registry::tag(std::string_view) const {
  return nullptr;
}

std::optional<DefRef> Registry::def(DefKind, DefId) const {
  return std::nullopt;
}

DefId Registry::find(std::string_view) const {
  return kInvalidDef;
}

DefId Registry::find(DefKind, std::string_view) const {
  return kInvalidDef;
}

} // namespace nd
