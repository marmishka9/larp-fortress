#include "power_grid.hpp"

#include <algorithm>
#include <cmath>

namespace nd {
namespace {

constexpr float kEpsilonW = 1e-4f;
constexpr float kPi = 3.14159265358979323846f;

float normalize_hour(float hour) noexcept {
  if (!std::isfinite(hour)) {
    return 12.0f;
  }
  hour = std::fmod(hour, 24.0f);
  if (hour < 0.0f) {
    hour += 24.0f;
  }
  return hour;
}

float clampf(float value, float lo, float hi) {
  if (value < lo) {
    return lo;
  }
  if (value > hi) {
    return hi;
  }
  return value;
}

float distance_sq(Vec3i a, Vec3i b) {
  const float dx = static_cast<float>(a.x) - static_cast<float>(b.x);
  const float dy = static_cast<float>(a.y) - static_cast<float>(b.y);
  const float dz = static_cast<float>(a.z) - static_cast<float>(b.z);
  return dx * dx + dy * dy + dz * dz;
}

int find_root(std::vector<std::uint32_t>& parent, int index) {
  while (parent[static_cast<std::size_t>(index)] != static_cast<std::uint32_t>(index)) {
    parent[static_cast<std::size_t>(index)] = parent[parent[static_cast<std::size_t>(index)]];
    index = static_cast<int>(parent[static_cast<std::size_t>(index)]);
  }
  return index;
}

void union_sets(std::vector<std::uint32_t>& parent, int a, int b) {
  const int root_a = find_root(parent, a);
  const int root_b = find_root(parent, b);
  if (root_a != root_b) {
    parent[static_cast<std::size_t>(root_b)] = static_cast<std::uint32_t>(root_a);
  }
}

std::uint8_t clamp_priority(std::uint8_t priority) {
  if (priority < 1) {
    return 1;
  }
  if (priority > 5) {
    return 5;
  }
  return priority;
}

} // namespace

// --- суточный профиль генерации (M6-POWER-02) ------------------------------

float solar_generation_factor(float hour) noexcept {
  hour = normalize_hour(hour);
  if (hour < kSolarSunriseHours || hour >= kSolarSunsetHours) {
    return 0.0f;
  }
  const float span = kSolarSunsetHours - kSolarSunriseHours;
  const float t = (hour - kSolarSunriseHours) / span;
  return std::sin(kPi * t);
}

float wind_generation_factor(float hour) noexcept {
  hour = normalize_hour(hour);
  // Мягкий суточный цикл: сильнее перед рассветом, слабее в полдень, но
  // никогда не ноль (в отличие от солнца).
  const float phase = 2.0f * kPi * (hour - 3.0f) / 24.0f;
  return 0.6f + 0.4f * (0.5f + 0.5f * std::cos(phase));
}

float generation_factor(GeneratorProfile profile, float hour) noexcept {
  switch (profile) {
  case GeneratorProfile::Solar:
    return solar_generation_factor(hour);
  case GeneratorProfile::Wind:
    return wind_generation_factor(hour);
  case GeneratorProfile::Constant:
  default:
    return 1.0f;
  }
}

// --- узлы ------------------------------------------------------------------

int PowerGrid::Impl::node_index(EntityId e) const {
  for (std::size_t i = 0; i < nodes.size(); ++i) {
    if (nodes[i].entity == e) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

bool PowerGrid::Impl::has_node(EntityId e) const {
  return node_index(e) >= 0;
}

std::uint32_t PowerGrid::Impl::node_network(EntityId e) const {
  const int index = node_index(e);
  if (index < 0) {
    return kInvalidPowerNetwork;
  }
  return nodes[static_cast<std::size_t>(index)].network;
}

void PowerGrid::Impl::add_node(EntityId e) {
  if (e == kNoEntity) {
    return;
  }
  if (std::find(node_order.begin(), node_order.end(), e) != node_order.end()) {
    return;
  }
  node_order.push_back(e);
  topology_dirty_ = true;
}

void PowerGrid::Impl::remove_node(EntityId e) {
  const auto it = std::find(node_order.begin(), node_order.end(), e);
  if (it == node_order.end()) {
    return;
  }
  node_order.erase(it);
  cables.erase(std::remove_if(cables.begin(), cables.end(),
                              [e](const std::pair<EntityId, EntityId>& cable) {
                                return cable.first == e || cable.second == e;
                              }),
               cables.end());
  generator_profiles.erase(
      std::remove_if(generator_profiles.begin(), generator_profiles.end(),
                     [e](const GeneratorProfileEntry& entry) { return entry.entity == e; }),
      generator_profiles.end());
  topology_dirty_ = true;
  consumers_dirty_ = true;
}

void PowerGrid::Impl::set_time_of_day(float hours) noexcept {
  if (!std::isfinite(hours)) {
    return;
  }
  time_of_day_hours_ = normalize_hour(hours);
}

void PowerGrid::Impl::set_generator_profile(EntityId e, GeneratorProfile profile) {
  if (e == kNoEntity) {
    return;
  }
  bool found = false;
  for (GeneratorProfileEntry& entry : generator_profiles) {
    if (entry.entity == e) {
      entry.profile = profile;
      found = true;
      break;
    }
  }
  if (!found) {
    generator_profiles.push_back(GeneratorProfileEntry{e, profile});
  }
  const int index = node_index(e);
  if (index >= 0) {
    nodes[static_cast<std::size_t>(index)].profile = profile;
  }
}

GeneratorProfile PowerGrid::Impl::generator_profile(EntityId e) const noexcept {
  for (const GeneratorProfileEntry& entry : generator_profiles) {
    if (entry.entity == e) {
      return entry.profile;
    }
  }
  return GeneratorProfile::Constant;
}

void PowerGrid::Impl::add_cable(EntityId a, EntityId b) {
  if (a == kNoEntity || b == kNoEntity || a == b) {
    return;
  }
  cables.emplace_back(a, b);
  topology_dirty_ = true;
}

// --- топология -------------------------------------------------------------

void PowerGrid::Impl::rebuild() {
  // Перечитать живые узлы: удалённая сущность или снятый компонент выпадают.
  std::vector<EntityId> kept;
  kept.reserve(node_order.size());
  for (EntityId e : node_order) {
    if (registry == nullptr) {
      kept.push_back(e);
      continue;
    }
    if (registry->valid(e) && registry->try_get<PowerNode>(e) != nullptr) {
      kept.push_back(e);
    }
  }
  node_order.swap(kept);

  nodes.clear();
  nodes.reserve(node_order.size());
  for (EntityId e : node_order) {
    Node node;
    node.entity = e;
    if (registry != nullptr) {
      if (const PowerNode* component = registry->try_get<PowerNode>(e); component != nullptr) {
        node.kind = component->kind;
        node.pos = component->pos;
        node.capacity_j = std::max(0.0f, component->capacity_j);
        node.max_charge_w = std::max(0.0f, component->max_charge_w);
        node.max_discharge_w = std::max(0.0f, component->max_discharge_w);
        node.charge_j = clampf(component->charge_j, 0.0f, node.capacity_j);
        node.priority = clamp_priority(component->priority);
      }
    }
    node.profile = generator_profile(e);
    nodes.push_back(node);
  }

  // Union-find: явные кабели + радиус 6 тайлов.
  parent.resize(nodes.size());
  for (std::size_t i = 0; i < nodes.size(); ++i) {
    parent[i] = static_cast<std::uint32_t>(i);
  }
  for (const auto& cable : cables) {
    const int a = node_index(cable.first);
    const int b = node_index(cable.second);
    if (a >= 0 && b >= 0) {
      union_sets(parent, a, b);
    }
  }
  for (std::size_t i = 0; i < nodes.size(); ++i) {
    for (std::size_t j = i + 1; j < nodes.size(); ++j) {
      if (distance_sq(nodes[i].pos, nodes[j].pos) <= kPowerLinkRadiusSq) {
        union_sets(parent, static_cast<int>(i), static_cast<int>(j));
      }
    }
  }

  // Плотные id сетей.
  std::vector<std::uint32_t> root_to_network(nodes.size(), kInvalidPowerNetwork);
  std::uint32_t next_network = 0;
  for (std::size_t i = 0; i < nodes.size(); ++i) {
    const int root = find_root(parent, static_cast<int>(i));
    std::uint32_t& slot = root_to_network[static_cast<std::size_t>(root)];
    if (slot == kInvalidPowerNetwork) {
      slot = next_network++;
    }
    nodes[i].network = slot;
  }

  networks.assign(static_cast<std::size_t>(next_network), PowerNetworkStat{});
  for (const Node& node : nodes) {
    if (node.network == kInvalidPowerNetwork) {
      continue;
    }
    PowerNetworkStat& stat = networks[node.network];
    stat.node_count += 1;
    if (node.kind == PowerNodeKind::Battery) {
      stat.battery_capacity_j += node.capacity_j;
      stat.battery_charge_j += node.charge_j;
    }
  }

  // Привязать потребителей к ближайшей сети в пределах радиуса.
  for (PowerConsumerInfo& consumer_info : consumers) {
    consumer_info.network = kInvalidPowerNetwork;
    float best = kPowerLinkRadiusSq;
    for (const Node& node : nodes) {
      if (node.network == kInvalidPowerNetwork) {
        continue;
      }
      const float distance = distance_sq(consumer_info.pos, node.pos);
      if (distance <= best) {
        best = distance;
        consumer_info.network = node.network;
      }
    }
  }

  topology_dirty_ = false;
}

// --- потребители -----------------------------------------------------------

void PowerGrid::Impl::rebuild_priority_order() {
  priority_order.resize(consumers.size());
  for (std::size_t i = 0; i < consumers.size(); ++i) {
    priority_order[i] = static_cast<std::uint32_t>(i);
  }
  std::stable_sort(priority_order.begin(), priority_order.end(),
                   [this](std::uint32_t a, std::uint32_t b) {
                     return consumers[a].priority < consumers[b].priority;
                   });
  consumers_dirty_ = false;
}

std::uint32_t PowerGrid::Impl::add_consumer(EntityId e, Vec3i pos, float demand_w,
                                            std::uint8_t priority) {
  if (e == kNoEntity) {
    return kInvalidPowerNetwork;
  }
  const float demand = std::max(0.0f, demand_w);
  const std::uint8_t clamped_priority = clamp_priority(priority);

  for (std::size_t i = 0; i < consumers.size(); ++i) {
    if (consumers[i].entity == e) {
      consumers[i].pos = pos;
      consumers[i].demand_w = demand;
      consumers[i].priority = clamped_priority;
      consumers_dirty_ = true;
      topology_dirty_ = true;
      return static_cast<std::uint32_t>(i);
    }
  }

  PowerConsumerInfo info;
  info.entity = e;
  info.pos = pos;
  info.demand_w = demand;
  info.priority = clamped_priority;
  consumers.push_back(info);
  consumers_dirty_ = true;
  topology_dirty_ = true;
  return static_cast<std::uint32_t>(consumers.size() - 1);
}

void PowerGrid::Impl::remove_consumer(EntityId e) {
  const auto it = std::remove_if(consumers.begin(), consumers.end(),
                                 [e](const PowerConsumerInfo& info) { return info.entity == e; });
  if (it == consumers.end()) {
    return;
  }
  consumers.erase(it, consumers.end());
  consumers_dirty_ = true;
}

bool PowerGrid::Impl::set_consumer_demand(EntityId e, float demand_w) {
  for (PowerConsumerInfo& info : consumers) {
    if (info.entity == e) {
      info.demand_w = std::max(0.0f, demand_w);
      return true;
    }
  }
  return false;
}

const PowerConsumerInfo* PowerGrid::Impl::consumer(EntityId e) const {
  for (const PowerConsumerInfo& info : consumers) {
    if (info.entity == e) {
      return &info;
    }
  }
  return nullptr;
}

// --- пересчёт 4 Гц ---------------------------------------------------------

void PowerGrid::Impl::update(float dt_seconds) {
  if (!(dt_seconds > 0.0f)) {
    return;
  }
  if (topology_dirty_) {
    rebuild();
  }
  if (consumers_dirty_) {
    rebuild_priority_order();
  }

  for (PowerNetworkStat& stat : networks) {
    stat = PowerNetworkStat{};
  }

  // Генерация, лимиты батарей и пересчёт доступного заряда на шаг.
  for (Node& node : nodes) {
    if (node.network == kInvalidPowerNetwork) {
      continue;
    }
    PowerNetworkStat& stat = networks[node.network];
    stat.node_count += 1;
    switch (node.kind) {
    case PowerNodeKind::Generator:
      // Суточный профиль (M6-POWER-02): Constant — полная мощность,
      // Solar — ноль ночью, Wind — смягчённый цикл.
      stat.generation_w +=
          node.max_discharge_w * generation_factor(node.profile, time_of_day_hours_);
      break;
    case PowerNodeKind::Battery: {
      const float charge_headroom = std::max(0.0f, node.capacity_j - node.charge_j);
      node.charge_cap_w = std::min(node.max_charge_w, charge_headroom / dt_seconds);
      node.discharge_cap_w = std::min(node.max_discharge_w, node.charge_j / dt_seconds);
      stat.charge_capacity_w += node.charge_cap_w;
      stat.discharge_capacity_w += node.discharge_cap_w;
      stat.battery_charge_j += node.charge_j;
      stat.battery_capacity_j += node.capacity_j;
      break;
    }
    case PowerNodeKind::Substation:
      // Подстанция — соединитель, в упрощённой модели не даёт генерации.
      break;
    }
  }

  for (const PowerConsumerInfo& info : consumers) {
    if (info.network != kInvalidPowerNetwork && info.network < networks.size()) {
      networks[info.network].demand_w += info.demand_w;
    }
  }

  for (PowerNetworkStat& stat : networks) {
    stat.headroom_w = stat.generation_w + stat.discharge_capacity_w;
  }

  // Раздача по приоритетам: 1 (высший) .. 5 (низший).
  for (std::uint32_t index : priority_order) {
    PowerConsumerInfo& info = consumers[index];
    if (info.network == kInvalidPowerNetwork || info.network >= networks.size()) {
      info.served_w = 0.0f;
      info.powered = info.demand_w <= 0.0f;
      continue;
    }
    PowerNetworkStat& stat = networks[info.network];
    const float remaining = stat.headroom_w;
    const float served = clampf(info.demand_w, 0.0f, std::max(0.0f, remaining));
    info.served_w = served;
    info.powered = served + kEpsilonW >= info.demand_w;
    stat.headroom_w = remaining - served;
    stat.served_w += served;
    if (!info.powered) {
      stat.brownout_consumers += 1;
    }
  }

  // Баланс батарей: профицит заряжает, дефицит разряжает.
  for (PowerNetworkStat& stat : networks) {
    if (stat.generation_w >= stat.demand_w) {
      stat.charge_w = std::min(stat.generation_w - stat.demand_w, stat.charge_capacity_w);
      stat.discharge_w = 0.0f;
    } else {
      stat.discharge_w = std::min(stat.demand_w - stat.generation_w, stat.discharge_capacity_w);
      stat.charge_w = 0.0f;
    }
  }

  for (Node& node : nodes) {
    if (node.kind != PowerNodeKind::Battery || node.network == kInvalidPowerNetwork) {
      continue;
    }
    const PowerNetworkStat& stat = networks[node.network];
    float charge_w = 0.0f;
    float discharge_w = 0.0f;
    if (stat.charge_capacity_w > 0.0f) {
      charge_w = stat.charge_w * (node.charge_cap_w / stat.charge_capacity_w);
    }
    if (stat.discharge_capacity_w > 0.0f) {
      discharge_w = stat.discharge_w * (node.discharge_cap_w / stat.discharge_capacity_w);
    }
    node.charge_j =
        clampf(node.charge_j + (charge_w - discharge_w) * dt_seconds, 0.0f, node.capacity_j);
    if (registry != nullptr) {
      if (PowerNode* component = registry->try_get<PowerNode>(node.entity); component != nullptr) {
        component->charge_j = node.charge_j;
      }
    }
  }

  // Отчёт по заряду — после применения (сумма изменилась на charge-discharge).
  for (PowerNetworkStat& stat : networks) {
    stat.battery_charge_j += (stat.charge_w - stat.discharge_w) * dt_seconds;
  }
}

float PowerGrid::Impl::available_at(Vec3i pos) const {
  if (networks.empty()) {
    return 0.0f;
  }
  float best = 0.0f;
  for (const Node& node : nodes) {
    if (node.network == kInvalidPowerNetwork || node.network >= networks.size()) {
      continue;
    }
    if (distance_sq(pos, node.pos) <= kPowerLinkRadiusSq) {
      best = std::max(best, networks[node.network].headroom_w);
    }
  }
  return best;
}

// --- контрактный PowerGrid -------------------------------------------------

void PowerGrid::add_node(EntityId e) {
  if (impl_ != nullptr) {
    impl_->add_node(e);
  }
}

void PowerGrid::remove_node(EntityId e) {
  if (impl_ != nullptr) {
    impl_->remove_node(e);
  }
}

void PowerGrid::rebuild_links() {
  if (impl_ != nullptr) {
    impl_->rebuild();
  }
}

void PowerGrid::update(float dt_seconds) {
  if (impl_ != nullptr) {
    impl_->update(dt_seconds);
  }
}

float PowerGrid::available_at(Vec3i pos) const {
  return impl_ != nullptr ? impl_->available_at(pos) : 0.0f;
}

} // namespace nd
