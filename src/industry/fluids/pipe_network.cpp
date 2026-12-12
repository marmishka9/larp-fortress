// ---------------------------------------------------------------------------
// src/industry/fluids/pipe_network.cpp — решатель давления/потока (M6-FLUIDS-01).
//
// Зона: src/industry/fluids/** (AGENTS.md §2). Здесь живут:
//   * реализация `nd::PipeNetwork::Impl` helpers из fluids.hpp;
//   * методы контрактного `nd::PipeNetwork` (add_pipe/update).
//
// Внимание интегратору: `src/industry/industry.cpp` всё ещё содержит
// заглушки PipeNetwork::add_pipe/update. Пока в один линк не попадают
// одновременно `register_industry()` (industry.o) и решатель (эта цель),
// дублирования символов нет (см. отчёт M6-FLUIDS-01). Заглушки нужно убрать
// из industry.cpp при интеграции — так же, как это сделано для Registry в
// src/data/data.cpp.
//
// Сборка: cmake --build build/tasks/M6-FLUIDS-01 --target industry_fluids
// ---------------------------------------------------------------------------

#include "fluids.hpp"

#include <algorithm>
#include <cstdint>

namespace nd {
namespace fluids {

namespace {

// 6-соседство в тайловой сетке.
constexpr int kNeighborDirs[6][3] = {
    {1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1},
};

inline std::uint32_t find_index(const PipeNetwork::Impl& net, Vec3i pos) noexcept {
  const auto it = net.by_pos.find(pos_key(pos));
  return it == net.by_pos.end() ? static_cast<std::uint32_t>(-1) : it->second;
}

// Двунаправленная связь без дублей. `a` != `b` гарантируется вызывающим.
void link_both(PipeNetwork::Impl& net, std::uint32_t a, std::uint32_t b) {
  auto& la = net.nodes[a].links;
  if (std::find(la.begin(), la.end(), b) == la.end()) {
    la.push_back(b);
  }
  auto& lb = net.nodes[b].links;
  if (std::find(lb.begin(), lb.end(), a) == lb.end()) {
    lb.push_back(a);
  }
}

inline float node_pressure(const FluidNode& node) noexcept {
  return node.capacity_l > 0.0f ? node.volume_l / node.capacity_l : 0.0f;
}

inline bool valve_blocks(const FluidNode& node) noexcept {
  return node.kind == FluidNodeKind::Valve && !node.valve_open;
}

} // namespace

std::uint64_t pos_key(Vec3i p) noexcept {
  const auto x = static_cast<std::uint64_t>(
      static_cast<std::uint16_t>(static_cast<std::int32_t>(p.x) + 32768));
  const auto y = static_cast<std::uint64_t>(
      static_cast<std::uint16_t>(static_cast<std::int32_t>(p.y) + 32768));
  const auto z = static_cast<std::uint64_t>(
      static_cast<std::uint16_t>(static_cast<std::int32_t>(p.z) + 32768));
  return (x << 32) | (y << 16) | z;
}

std::uint32_t add_node(PipeNetwork::Impl& net, Vec3i pos, FluidNodeKind kind, float capacity_l,
                       float throughput_l, float pump_boost, bool valve_open) {
  const std::uint64_t key = pos_key(pos);
  const auto existing = net.by_pos.find(key);
  if (existing != net.by_pos.end()) {
    return existing->second;
  }

  FluidNode node;
  node.pos = pos;
  node.kind = kind;
  node.capacity_l = capacity_l > 0.0f ? capacity_l : kDefaultPipeCapacityL;
  node.throughput_l = throughput_l >= 0.0f ? throughput_l : 0.0f;
  node.pump_boost = pump_boost > 0.0f ? pump_boost : 0.0f;
  node.valve_open = valve_open;

  const auto index = static_cast<std::uint32_t>(net.nodes.size());
  net.nodes.push_back(node);
  net.by_pos.emplace(key, index);

  // Авто-связывание с уже существующими соседями по 6-соседству.
  for (const auto& dir : kNeighborDirs) {
    const Vec3i npos{static_cast<std::int16_t>(pos.x + dir[0]),
                     static_cast<std::int16_t>(pos.y + dir[1]),
                     static_cast<std::int16_t>(pos.z + dir[2])};
    const std::uint32_t neighbor = find_index(net, npos);
    if (neighbor != static_cast<std::uint32_t>(-1) && neighbor != index) {
      link_both(net, index, neighbor);
    }
  }
  return index;
}

std::uint32_t add_pipe(PipeNetwork::Impl& net, Vec3i pos) {
  return add_node(net, pos, FluidNodeKind::Pipe, kDefaultPipeCapacityL, kDefaultPipeThroughputL,
                  0.0f, true);
}

std::uint32_t add_tank(PipeNetwork::Impl& net, Vec3i pos, DefId fluid, float capacity_l,
                       float initial_l) {
  const std::uint32_t index =
      add_node(net, pos, FluidNodeKind::Tank, capacity_l, kDefaultTankThroughputL, 0.0f, true);
  FluidNode& node = net.nodes[index];
  node.fluid = fluid;
  if (initial_l > 0.0f) {
    const float clamped = std::min(initial_l, node.capacity_l);
    if (initial_l > node.capacity_l + kVolumeEps) {
      ++net.stats.overflow_events;
    }
    node.volume_l = clamped;
  }
  return index;
}

std::uint32_t add_pump(PipeNetwork::Impl& net, Vec3i pos, float boost) {
  return add_node(net, pos, FluidNodeKind::Pump, kDefaultPipeCapacityL, kDefaultPipeThroughputL,
                  boost, true);
}

std::uint32_t add_valve(PipeNetwork::Impl& net, Vec3i pos, bool open) {
  return add_node(net, pos, FluidNodeKind::Valve, kDefaultPipeCapacityL, kDefaultPipeThroughputL,
                  0.0f, open);
}

bool connect(PipeNetwork::Impl& net, Vec3i a, Vec3i b) {
  const std::uint32_t ia = find_index(net, a);
  const std::uint32_t ib = find_index(net, b);
  if (ia == static_cast<std::uint32_t>(-1) || ib == static_cast<std::uint32_t>(-1) || ia == ib) {
    return false;
  }
  link_both(net, ia, ib);
  return true;
}

bool set_valve(PipeNetwork::Impl& net, Vec3i pos, bool open) {
  const std::uint32_t index = find_index(net, pos);
  if (index == static_cast<std::uint32_t>(-1)) {
    return false;
  }
  FluidNode& node = net.nodes[index];
  if (node.kind != FluidNodeKind::Valve) {
    return false;
  }
  node.valve_open = open;
  return true;
}

float inject(PipeNetwork::Impl& net, Vec3i pos, DefId fluid, float volume_l) {
  const std::uint32_t index = find_index(net, pos);
  if (index == static_cast<std::uint32_t>(-1) || volume_l <= 0.0f) {
    return 0.0f;
  }
  FluidNode& node = net.nodes[index];
  if (node.fluid != kInvalidDef && node.fluid != fluid) {
    return 0.0f; // не смешиваем разные жидкости
  }
  const float space = std::max(node.capacity_l - node.volume_l, 0.0f);
  const float added = std::min(volume_l, space);
  if (added < volume_l - kVolumeEps) {
    ++net.stats.overflow_events; // перелив: излишек не влез
  }
  if (added > 0.0f) {
    node.volume_l += added;
    node.fluid = fluid;
  }
  return added;
}

void solve(PipeNetwork::Impl& net, float dt_seconds) {
  FluidStats& st = net.stats;
  st.nodes = static_cast<std::uint32_t>(net.nodes.size());
  st.edges = 0;
  st.moved_l = 0.0f;
  st.max_edge_flow_l = 0.0f;
  ++st.ticks;

  if (net.nodes.empty() || dt_seconds <= 0.0f) {
    return;
  }
  const float scale = dt_seconds / kFluidTickSeconds;

  // Утечки: доля объёма труб за шаг. Баки и клапаны не текут.
  if (net.leak_rate > 0.0f) {
    for (FluidNode& node : net.nodes) {
      if (node.kind == FluidNodeKind::Pipe && node.fluid != kInvalidDef && node.volume_l > 0.0f) {
        const float leaked = node.volume_l * net.leak_rate * scale;
        node.volume_l -= leaked;
        st.leaked_l += leaked;
        if (node.volume_l <= kVolumeEps) {
          node.volume_l = 0.0f;
          node.fluid = kInvalidDef;
        }
      }
    }
  }

  float moved = 0.0f;
  float max_flow = 0.0f;

  const auto node_count = static_cast<std::uint32_t>(net.nodes.size());
  for (std::uint32_t i = 0; i < node_count; ++i) {
    // Копия списка не нужна: solve не меняет топологию, только объёмы.
    const std::vector<std::uint32_t>& links = net.nodes[i].links;
    for (const std::uint32_t j : links) {
      if (j <= i) {
        continue; // каждое ребро обрабатываем один раз
      }
      ++st.edges;

      FluidNode& a = net.nodes[i];
      FluidNode& b = net.nodes[j];
      if (valve_blocks(a) || valve_blocks(b)) {
        continue; // закрытый клапан перекрывает поток
      }

      const float pa = node_pressure(a);
      const float pb = node_pressure(b);
      if (pa <= pb + kVolumeEps) {
        continue; // поток идёт только от большего давления к меньшему
      }

      // Разные непустые жидкости не смешиваются.
      if (a.fluid != kInvalidDef && b.fluid != kInvalidDef && a.fluid != b.fluid) {
        continue;
      }

      float throughput = std::min(a.throughput_l, b.throughput_l);
      if (a.kind == FluidNodeKind::Pump) {
        throughput *= 1.0f + a.pump_boost;
      }
      if (b.kind == FluidNodeKind::Pump) {
        throughput *= 1.0f + b.pump_boost;
      }

      const float min_cap = std::min(a.capacity_l, b.capacity_l);
      const float desired = (pa - pb) * kFlowGain * min_cap * scale;
      float amount = std::min(desired, throughput * scale);
      amount = std::min(amount, a.volume_l);
      amount = std::min(amount, std::max(b.capacity_l - b.volume_l, 0.0f));
      if (amount <= kVolumeEps) {
        continue;
      }

      a.volume_l -= amount;
      b.volume_l += amount;
      if (b.fluid == kInvalidDef) {
        b.fluid = a.fluid;
      }
      if (a.volume_l <= kVolumeEps) {
        a.volume_l = 0.0f;
        a.fluid = kInvalidDef;
      }

      moved += amount;
      max_flow = std::max(max_flow, amount);
    }
  }

  st.moved_l = moved;
  st.max_edge_flow_l = max_flow;
}

const FluidNode* find_node(const PipeNetwork::Impl& net, Vec3i pos) noexcept {
  const std::uint32_t index = find_index(net, pos);
  if (index == static_cast<std::uint32_t>(-1)) {
    return nullptr;
  }
  return &net.nodes[index];
}

float volume_at(const PipeNetwork::Impl& net, Vec3i pos) noexcept {
  const FluidNode* node = find_node(net, pos);
  return node != nullptr ? node->volume_l : 0.0f;
}

float pressure_at(const PipeNetwork::Impl& net, Vec3i pos) noexcept {
  const FluidNode* node = find_node(net, pos);
  return node != nullptr ? node_pressure(*node) : 0.0f;
}

DefId fluid_at(const PipeNetwork::Impl& net, Vec3i pos) noexcept {
  const FluidNode* node = find_node(net, pos);
  return node != nullptr ? node->fluid : kInvalidDef;
}

std::uint32_t node_count(const PipeNetwork::Impl& net) noexcept {
  return static_cast<std::uint32_t>(net.nodes.size());
}

std::uint32_t edge_count(const PipeNetwork::Impl& net) noexcept {
  std::uint32_t count = 0;
  for (std::size_t i = 0; i < net.nodes.size(); ++i) {
    for (const std::uint32_t j : net.nodes[i].links) {
      if (j > i) {
        ++count;
      }
    }
  }
  return count;
}

float total_volume(const PipeNetwork::Impl& net) noexcept {
  float total = 0.0f;
  for (const FluidNode& node : net.nodes) {
    total += node.volume_l;
  }
  return total;
}

float total_volume(const PipeNetwork::Impl& net, DefId fluid) noexcept {
  float total = 0.0f;
  for (const FluidNode& node : net.nodes) {
    if (node.fluid == fluid) {
      total += node.volume_l;
    }
  }
  return total;
}

std::uint32_t active_networks(const PipeNetwork::Impl& net) {
  const std::size_t n = net.nodes.size();
  if (n == 0) {
    return 0;
  }
  std::vector<std::uint8_t> visited(n, 0);
  std::vector<std::uint32_t> stack;
  std::uint32_t active = 0;

  for (std::uint32_t start = 0; start < n; ++start) {
    if (visited[start] != 0) {
      continue;
    }
    stack.clear();
    stack.push_back(start);
    visited[start] = 1;
    float component_volume = 0.0f;
    while (!stack.empty()) {
      const std::uint32_t current = stack.back();
      stack.pop_back();
      component_volume += net.nodes[current].volume_l;
      for (const std::uint32_t next : net.nodes[current].links) {
        if (visited[next] == 0) {
          visited[next] = 1;
          stack.push_back(next);
        }
      }
    }
    if (component_volume > kVolumeEps) {
      ++active;
    }
  }
  return active;
}

void set_leak_rate(PipeNetwork::Impl& net, float rate) noexcept {
  net.leak_rate = rate > 0.0f ? rate : 0.0f;
}

const FluidStats& stats(const PipeNetwork::Impl& net) noexcept {
  return net.stats;
}

void reset_stats(PipeNetwork::Impl& net) noexcept {
  net.stats = FluidStats{};
}

} // namespace fluids

// --- Контрактный handle PipeNetwork ---------------------------------------

void PipeNetwork::add_pipe(Vec3i p) {
  if (impl_ != nullptr) {
    fluids::add_pipe(*impl_, p);
  }
}

void PipeNetwork::update(float dt_seconds) {
  if (impl_ != nullptr) {
    fluids::solve(*impl_, dt_seconds);
  }
}

} // namespace nd
