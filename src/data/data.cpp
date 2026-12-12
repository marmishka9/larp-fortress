#include "data.hpp"

namespace nd {

void register_data() {
  // TODO(T0.9): загрузка дефов (data/*.json) и реестры появятся в M1.
}

// Реестр пока пуст: любой запрос — «нет такого дефа».

const MaterialDef* Registry::material(DefId) const {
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

const TagId* Registry::tag(std::string_view) const {
  return nullptr;
}

DefId Registry::find(std::string_view) const {
  return kInvalidDef;
}

} // namespace nd
