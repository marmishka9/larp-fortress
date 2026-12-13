// ---------------------------------------------------------------------------
// src/industry/fluids/pipe_network.cpp — решатель давления/потока
// (M6-FLUIDS-01/02).
//
// Зона: src/industry/fluids/** (AGENTS.md §2). Здесь живут:
//   * реализация `nd::PipeNetwork::Impl` helpers из fluids.hpp;
//   * методы контрактного `nd::PipeNetwork` (add_pipe/update).
//
// M6-FLUIDS-02 добавляет к базовой модели (M6-FLUIDS-01):
//   * поток в обе стороны: направление задаёт давление, а не порядок индексов
//     узлов (раньше ребро (i, j) умело качать только i -> j);
//   * напор насоса `pump_head`: прибавляется к давлению насоса, поэтому насос
//     выталкивает жидкость в узел с давлением выше на величину напора;
//   * утечку конкретного узла (`set_node_leak`, разрыв трубы) вдобавок к
//     глобальной доле объёма труб (`set_leak_rate`);
//   * приоритеты 1..5: список соседей узла отсортирован по приоритету соседа,
//     поэтому при нехватке жидкости первыми обслуживаются высшие приоритеты
//     (сортировка при изменении топологии, не в тике);
//   * клампы и учёт: объём всегда в [0, capacity], давление >= 0, срезанный
//     объём попадает в `FluidStats::purged_l`, поэтому сохраняется тождество
//     total_volume + leaked_l + purged_l == исходная масса.
//
// Внимание интегратору: `src/industry/industry.cpp` всё ещё содержит
// заглушки PipeNetwork::add_pipe/update. Пока в один линк не попадают
// одновременно `register_industry()` (industry.o) и решатель (эта цель),
// дублирования символов нет (см. отчёт M6-FLUIDS-01). Заглушки нужно убрать
// из industry.cpp при интеграции — так же, как это сделано для Registry в
// src/data/data.cpp.
//
// Сборка: cmake --build build/tasks/M6-FLUIDS-02 --target industry_fluids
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

constexpr std::uint32_t kInvalidIndex = static_cast<std::uint32_t>(-1);

inline std::uint32_t find_index(const PipeNetwork::Impl& net, Vec3i pos) noexcept {
  const auto it = net.by_pos.find(pos_key(pos));
  return it == net.by_pos.end() ? kInvalidIndex : it->second;
}

inline float clampf(float value, float lo, float hi) noexcept {
  if (value < lo) {
    return lo;
  }
  if (value > hi) {
    return hi;
  }
  return value;
}

inline std::uint8_t clamp_priority(std::uint8_t priority) noexcept {
  if (priority < kFluidPriorityMin) {
    return kFluidPriorityMin;
  }
  if (priority > kFluidPriorityMax) {
    return kFluidPriorityMax;
  }
  return priority;
}

// Давление узла = доля заполнения, всегда в [0, 1]: объём клампится в
// [0, capacity], а ёмкость положительна по построению.
inline float node_pressure(const FluidNode& node) noexcept {
  if (!(node.capacity_l > 0.0f)) {
    return 0.0f;
  }
  const float pressure = node.volume_l / node.capacity_l;
  if (!(pressure > 0.0f)) {
    return 0.0f;
  }
  return pressure > 1.0f ? 1.0f : pressure;
}

// Напор учитывается только у насосов (у остальных kind поле всегда 0).
inline float node_head(const FluidNode& node) noexcept {
  return node.kind == FluidNodeKind::Pump ? node.pump_head : 0.0f;
}

inline bool valve_blocks(const FluidNode& node) noexcept {
  return node.kind == FluidNodeKind::Valve && !node.valve_open;
}

// Клампы узла: объём в [0, capacity], пустой узел теряет FluidId. Срезанный
// объём не исчезает молча — он учитывается в `purged_l` (масса сходится).
inline void clamp_node(FluidNode& node, FluidStats& st) noexcept {
  if (node.volume_l > node.capacity_l) {
    st.purged_l += node.volume_l - node.capacity_l;
    node.volume_l = node.capacity_l;
  } else if (node.volume_l < 0.0f) {
    st.purged_l -= node.volume_l;
    node.volume_l = 0.0f;
  }
  if (node.volume_l <= kVolumeEps) {
    if (node.volume_l > 0.0f) {
      st.purged_l += node.volume_l;
    }
    node.volume_l = 0.0f;
    node.fluid = kInvalidDef;
  }
}

// Вставляет `b` в список связей `a` по приоритету соседа (стабильно: равные
// приоритеты сохраняют порядок добавления). Порядок влияет на раздачу
// жидкости при нехватке, поэтому он фиксируется на изменении топологии, а не
// пересортировывается в тике.
void link_one(PipeNetwork::Impl& net, std::uint32_t a, std::uint32_t b) {
  std::vector<std::uint32_t>& links = net.nodes[a].links;
  if (std::find(links.begin(), links.end(), b) != links.end()) {
    return;
  }
  const std::uint8_t priority = net.nodes[b].priority;
  auto pos = links.begin();
  while (pos != links.end() && net.nodes[*pos].priority <= priority) {
    ++pos;
  }
  links.insert(pos, b);
}

// Двунаправленная связь без дублей. `a` != `b` гарантируется вызывающим.
void link_both(PipeNetwork::Impl& net, std::uint32_t a, std::uint32_t b) {
  link_one(net, a, b);
  link_one(net, b, a);
}

// Утечки за шаг: глобальная доля для труб (M6-FLUIDS-01) и индивидуальная
// доля узла (M6-FLUIDS-02, «разрыв»). Баки и клапаны глобальной утечкой не
// затрагиваются — иначе вода исчезала бы из хранилищ.
void apply_leaks(PipeNetwork::Impl& net, float scale) {
  const float global_rate = net.leak_rate;
  for (FluidNode& node : net.nodes) {
    float rate = node.leak_rate;
    if (node.kind == FluidNodeKind::Pipe && global_rate > rate) {
      rate = global_rate;
    }
    if (!(rate > 0.0f) || node.fluid == kInvalidDef || !(node.volume_l > 0.0f)) {
      continue;
    }
    const float leaked = std::min(node.volume_l * rate * scale, node.volume_l);
    if (!(leaked > 0.0f)) {
      continue;
    }
    node.volume_l -= leaked;
    net.stats.leaked_l += leaked;
    clamp_node(node, net.stats);
  }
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
                       float throughput_l, float pump_boost, bool valve_open, float pump_head,
                       std::uint8_t priority) {
  const std::uint64_t key = pos_key(pos);
  const auto existing = net.by_pos.find(key);
  if (existing != net.by_pos.end()) {
    // Узел уже есть: обновляем настраиваемые параметры, не трогая объём и
    // ёмкость (иначе повторный add_* терял бы накопленную жидкость).
    FluidNode& node = net.nodes[existing->second];
    node.kind = kind;
    node.throughput_l = std::max(throughput_l, 0.0f);
    node.pump_boost = std::max(pump_boost, 0.0f);
    node.pump_head = clampf(pump_head, 0.0f, kMaxPumpHead);
    node.valve_open = valve_open;
    node.priority = clamp_priority(priority);
    return existing->second;
  }

  FluidNode node;
  node.pos = pos;
  node.kind = kind;
  node.capacity_l = capacity_l > 0.0f ? capacity_l : kDefaultPipeCapacityL;
  node.throughput_l = throughput_l >= 0.0f ? throughput_l : 0.0f;
  node.pump_boost = pump_boost > 0.0f ? pump_boost : 0.0f;
  node.pump_head = clampf(pump_head, 0.0f, kMaxPumpHead);
  node.valve_open = valve_open;
  node.priority = clamp_priority(priority);

  const auto index = static_cast<std::uint32_t>(net.nodes.size());
  net.nodes.push_back(node);
  net.by_pos.emplace(key, index);

  // Авто-связывание с уже существующими соседями по 6-соседству.
  for (const auto& dir : kNeighborDirs) {
    const Vec3i npos{static_cast<std::int16_t>(pos.x + dir[0]),
                     static_cast<std::int16_t>(pos.y + dir[1]),
                     static_cast<std::int16_t>(pos.z + dir[2])};
    const std::uint32_t neighbor = find_index(net, npos);
    if (neighbor != kInvalidIndex && neighbor != index) {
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

std::uint32_t add_pump(PipeNetwork::Impl& net, Vec3i pos, float boost, float head) {
  return add_node(net, pos, FluidNodeKind::Pump, kDefaultPipeCapacityL, kDefaultPipeThroughputL,
                  boost, true, head);
}

std::uint32_t add_valve(PipeNetwork::Impl& net, Vec3i pos, bool open) {
  return add_node(net, pos, FluidNodeKind::Valve, kDefaultPipeCapacityL, kDefaultPipeThroughputL,
                  0.0f, open);
}

bool connect(PipeNetwork::Impl& net, Vec3i a, Vec3i b) {
  const std::uint32_t ia = find_index(net, a);
  const std::uint32_t ib = find_index(net, b);
  if (ia == kInvalidIndex || ib == kInvalidIndex || ia == ib) {
    return false;
  }
  link_both(net, ia, ib);
  return true;
}

bool set_pump(PipeNetwork::Impl& net, Vec3i pos, float boost, float head) {
  const std::uint32_t index = find_index(net, pos);
  if (index == kInvalidIndex) {
    return false;
  }
  FluidNode& node = net.nodes[index];
  if (node.kind != FluidNodeKind::Pump) {
    return false;
  }
  node.pump_boost = std::max(boost, 0.0f);
  node.pump_head = clampf(head, 0.0f, kMaxPumpHead);
  return true;
}

bool set_valve(PipeNetwork::Impl& net, Vec3i pos, bool open) {
  const std::uint32_t index = find_index(net, pos);
  if (index == kInvalidIndex) {
    return false;
  }
  FluidNode& node = net.nodes[index];
  if (node.kind != FluidNodeKind::Valve) {
    return false;
  }
  node.valve_open = open;
  return true;
}

bool set_node_priority(PipeNetwork::Impl& net, Vec3i pos, std::uint8_t priority) {
  const std::uint32_t index = find_index(net, pos);
  if (index == kInvalidIndex) {
    return false;
  }
  const std::uint8_t clamped = clamp_priority(priority);
  if (net.nodes[index].priority == clamped) {
    return true;
  }
  net.nodes[index].priority = clamped;

  // Наш приоритет задаёт позицию в списках соседей — пересобираем их.
  for (const std::uint32_t neighbour : net.nodes[index].links) {
    std::vector<std::uint32_t>& links = net.nodes[neighbour].links;
    std::stable_sort(links.begin(), links.end(), [&net](std::uint32_t lhs, std::uint32_t rhs) {
      return net.nodes[lhs].priority < net.nodes[rhs].priority;
    });
  }
  return true;
}

bool set_node_leak(PipeNetwork::Impl& net, Vec3i pos, float rate) {
  const std::uint32_t index = find_index(net, pos);
  if (index == kInvalidIndex) {
    return false;
  }
  net.nodes[index].leak_rate = clampf(rate, 0.0f, kMaxLeakRate);
  return true;
}

float inject(PipeNetwork::Impl& net, Vec3i pos, DefId fluid, float volume_l) {
  const std::uint32_t index = find_index(net, pos);
  if (index == kInvalidIndex || !(volume_l > 0.0f)) {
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

  if (net.nodes.empty() || !(dt_seconds > 0.0f)) {
    return;
  }
  const float scale = dt_seconds / kFluidTickSeconds;

  apply_leaks(net, scale);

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

      // Разные непустые жидкости не смешиваются (проверяем до направления,
      // чтобы ребро не перекачивало чужую жидкость ни в одну сторону).
      if (a.fluid != kInvalidDef && b.fluid != kInvalidDef && a.fluid != b.fluid) {
        continue;
      }

      // Эффективное давление = давление + напор насоса. Направление потока
      // задаёт разность эффективных давлений, а не порядок индексов.
      float delta = (node_pressure(a) + node_head(a)) - (node_pressure(b) + node_head(b));
      FluidNode* src = &a;
      FluidNode* dst = &b;
      if (delta < 0.0f) {
        delta = -delta;
        src = &b;
        dst = &a;
      }
      if (delta <= kVolumeEps) {
        continue; // давления равны в пределах допуска
      }

      float throughput = std::min(a.throughput_l, b.throughput_l);
      if (a.kind == FluidNodeKind::Pump) {
        throughput *= 1.0f + a.pump_boost;
      }
      if (b.kind == FluidNodeKind::Pump) {
        throughput *= 1.0f + b.pump_boost;
      }

      const float min_cap = std::min(a.capacity_l, b.capacity_l);
      float amount = delta * kFlowGain * min_cap * scale;
      amount = std::min(amount, throughput * scale);
      amount = std::min(amount, src->volume_l);
      amount = std::min(amount, std::max(dst->capacity_l - dst->volume_l, 0.0f));
      if (amount <= kVolumeEps) {
        continue;
      }

      src->volume_l -= amount;
      dst->volume_l += amount;
      if (dst->fluid == kInvalidDef) {
        dst->fluid = src->fluid;
      }
      clamp_node(*src, st);
      clamp_node(*dst, st);

      moved += amount;
      max_flow = std::max(max_flow, amount);
    }
  }

  // Клампы после шага: объём в [0, capacity], давление >= 0, пустой узел без
  // FluidId. Срезанный объём учтён в purged_l.
  for (FluidNode& node : net.nodes) {
    clamp_node(node, st);
  }

  st.moved_l = moved;
  st.max_edge_flow_l = max_flow;
}

const FluidNode* find_node(const PipeNetwork::Impl& net, Vec3i pos) noexcept {
  const std::uint32_t index = find_index(net, pos);
  if (index == kInvalidIndex) {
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

float pump_head_at(const PipeNetwork::Impl& net, Vec3i pos) noexcept {
  const FluidNode* node = find_node(net, pos);
  return node != nullptr ? node->pump_head : 0.0f;
}

float node_leak_at(const PipeNetwork::Impl& net, Vec3i pos) noexcept {
  const FluidNode* node = find_node(net, pos);
  return node != nullptr ? node->leak_rate : 0.0f;
}

std::uint8_t priority_at(const PipeNetwork::Impl& net, Vec3i pos) noexcept {
  const FluidNode* node = find_node(net, pos);
  return node != nullptr ? node->priority : kFluidPriorityDefault;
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
