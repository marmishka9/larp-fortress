#include "register_all.hpp"

#include "combat/combat.hpp"
#include "core/core.hpp"
#include "data/data.hpp"
#include "economy/economy.hpp"
#include "entities/entities.hpp"
#include "industry/industry.hpp"
#include "ml/ml.hpp"
#include "modding/modding.hpp"
#include "render/render.hpp"
#include "save/save.hpp"
#include "sim/sim.hpp"
#include "ui_bridge/ui_bridge.hpp"
#include "world/world.hpp"
#include "worldgen/worldgen.hpp"

namespace nd {

void register_all() {
  register_core();
  register_data();
  register_world();
  register_worldgen();
  register_sim();
  register_entities();
  register_industry();
  register_combat();
  register_economy();
  register_render();
  register_ui_bridge();
  register_ml();
  register_modding();
  register_save();
}

} // namespace nd
