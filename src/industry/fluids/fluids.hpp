#pragma once

// ---------------------------------------------------------------------------
// src/industry/fluids/fluids.hpp — трубы, давление и потоки (M6-FLUIDS-01).
//
// Зона: src/industry/fluids/** (AGENTS.md §2). Заголовок описывает
// реализацию контрактного `nd::PipeNetwork::Impl` и вспомогательный
// `nd::FluidSystem`. Наружу (за пределы зоны) он не выводится: sim и
// остальные модули видят только `include/contracts/industry.hpp`.
//
// Модель (docs/SPEC.md §10.5):
//   * узел графа — труба, насос, клапан или бак; узлы соединяются по
//     6-соседству тайлов (и явно через connect());
//   * в узле хранится один FluidId и объём в литрах; ёмкость задаёт предел;
//   * давление узла = объём / ёмкость (доля заполнения);
//   * поток через ребро идёт от большего давления к меньшему и ограничен
//     пропускной способностью обоих узлов (л за тик 10 Гц);
//   * насос умножает пропускную способность своих рёбер на (1 + boost);
//   * закрытый клапан полностью перекрывает инцидентные рёбра;
//   * две непустые разные жидкости через ребро не смешиваются;
//   * объём переносится точным вычитанием/сложением, поэтому не создаётся
//     и не исчезает (кроме явных утечек/переливов, учтённых в статистике).
//
// Частота: `PipeNetwork::update(dt)` вызывается на 10 Гц (docs/SPEC.md §3,
// SystemRate::Hz10). `FluidSystem` аккумулирует dt и запускает шаги ровно с
// шагом 0.1 с.
// ---------------------------------------------------------------------------

#include <cstdint>
#include <unordered_map>
#include <vector>

#include "contracts/core.hpp"
#include "contracts/data.hpp"
#include "contracts/industry.hpp"

namespace nd {

// --- параметры модели ------------------------------------------------------
inline constexpr float kFluidTickSeconds = 0.1f;          // 10 Гц
inline constexpr float kDefaultPipeCapacityL = 10.0f;     // литров на трубу
inline constexpr float kDefaultPipeThroughputL = 5.0f;    // л за тик через трубу
inline constexpr float kDefaultTankThroughputL = 1000.0f; // бак не бутылочное горлышко
inline constexpr float kFlowGain = 0.5f;                  // доля min(capacity) на единицу давления
inline constexpr float kVolumeEps = 1e-4f;                // ниже — считаем пустым

enum class FluidNodeKind : std::uint8_t {
  Pipe = 0,
  Pump = 1,
  Valve = 2,
  Tank = 3,
};

// Один узел сети. `links` — индексы соседей в `PipeNetwork::Impl::nodes`;
// связи симметричны. Один узел держит только один FluidId.
struct FluidNode {
  Vec3i pos{};
  FluidNodeKind kind = FluidNodeKind::Pipe;
  DefId fluid = kInvalidDef;
  float volume_l = 0.0f;
  float capacity_l = kDefaultPipeCapacityL;
  float throughput_l = kDefaultPipeThroughputL; // л за тик 10 Гц
  float pump_boost = 0.0f; // насос: множитель (1 + boost) к пропускной способности
  bool valve_open = true;  // клапан
  std::vector<std::uint32_t> links;
};

// Статистика сети. `moved_l`/`max_edge_flow_l` — за последний шаг; счётчики
// `overflow_events`/`leaked_l` — накопительные.
struct FluidStats {
  std::uint32_t nodes = 0;
  std::uint32_t edges = 0;
  float moved_l = 0.0f;
  float max_edge_flow_l = 0.0f;
  float leaked_l = 0.0f;
  std::uint32_t overflow_events = 0;
  std::uint32_t ticks = 0;
};

// Полное состояние одной сети. Владелец — industry (или FluidSystem);
// `PipeNetwork` держит только заимствованный указатель на этот Impl.
struct PipeNetwork::Impl {
  std::vector<FluidNode> nodes;
  std::unordered_map<std::uint64_t, std::uint32_t> by_pos; // pos_key -> index
  float leak_rate = 0.0f; // доля объёма труб, теряемая за шаг; 0 = без утечек
  FluidStats stats;
};

// Вспомогательные функции над состоянием сети (реализация в pipe_network.cpp).
namespace fluids {

// Тайл -> 64-битный ключ. Все три оси сдвигаются в неотрицательный диапазон
// (int16 -> uint16), поэтому ключ уникален в пределах координатной сетки.
std::uint64_t pos_key(Vec3i p) noexcept;

// Создаёт узел (или возвращает индекс уже существующего в этой точке).
std::uint32_t add_node(PipeNetwork::Impl& net, Vec3i pos, FluidNodeKind kind, float capacity_l,
                       float throughput_l, float pump_boost, bool valve_open);

std::uint32_t add_pipe(PipeNetwork::Impl& net, Vec3i pos);
std::uint32_t add_tank(PipeNetwork::Impl& net, Vec3i pos, DefId fluid, float capacity_l,
                       float initial_l);
std::uint32_t add_pump(PipeNetwork::Impl& net, Vec3i pos, float boost);
std::uint32_t add_valve(PipeNetwork::Impl& net, Vec3i pos, bool open);

// Явно соединяет два существующих узла (дополняет авто-связывание по соседству).
bool connect(PipeNetwork::Impl& net, Vec3i a, Vec3i b);

// Открыть/закрыть клапан. Возвращает false, если узла нет или это не клапан.
bool set_valve(PipeNetwork::Impl& net, Vec3i pos, bool open);

// Добавляет жидкость в узел. Возвращает фактически добавленный объём; излишек
// сверх ёмкости отбрасывается и учитывается в overflow_events.
float inject(PipeNetwork::Impl& net, Vec3i pos, DefId fluid, float volume_l);

// Один шаг решателя давления/потока. `dt_seconds` масштабирует перенос.
void solve(PipeNetwork::Impl& net, float dt_seconds);

// Чтение состояния (live: давление всегда пересчитывается из объёма).
const FluidNode* find_node(const PipeNetwork::Impl& net, Vec3i pos) noexcept;
float volume_at(const PipeNetwork::Impl& net, Vec3i pos) noexcept;
float pressure_at(const PipeNetwork::Impl& net, Vec3i pos) noexcept;
DefId fluid_at(const PipeNetwork::Impl& net, Vec3i pos) noexcept;

std::uint32_t node_count(const PipeNetwork::Impl& net) noexcept;
std::uint32_t edge_count(const PipeNetwork::Impl& net) noexcept;
float total_volume(const PipeNetwork::Impl& net) noexcept;
float total_volume(const PipeNetwork::Impl& net, DefId fluid) noexcept;

// Число связных компонент с ненулевым объёмом ("активные сети"). Аллоцирует
// рабочую память; вызывать вне тика (для UI/статистики).
std::uint32_t active_networks(const PipeNetwork::Impl& net);

void set_leak_rate(PipeNetwork::Impl& net, float rate) noexcept;
const FluidStats& stats(const PipeNetwork::Impl& net) noexcept;
void reset_stats(PipeNetwork::Impl& net) noexcept;

} // namespace fluids

// Удобная обёртка: 10 Гц-тик, аккумулятор dt, статистика и число активных
// сетей. Владеет одним `PipeNetwork::Impl`. Не копируется и не переносится:
// внутренний `PipeNetwork` держит указатель на член-Impl.
struct FluidSystem {
  FluidSystem() = default;
  ~FluidSystem() = default;
  FluidSystem(const FluidSystem&) = delete;
  FluidSystem& operator=(const FluidSystem&) = delete;
  FluidSystem(FluidSystem&&) = delete;
  FluidSystem& operator=(FluidSystem&&) = delete;

  PipeNetwork::Impl& impl() noexcept {
    return impl_;
  }
  const PipeNetwork::Impl& impl() const noexcept {
    return impl_;
  }

  // Контрактный handle над тем же состоянием.
  PipeNetwork network() noexcept {
    return PipeNetwork{&impl_};
  }

  void add_pipe(Vec3i pos) {
    fluids::add_pipe(impl_, pos);
  }
  std::uint32_t add_tank(Vec3i pos, DefId fluid, float capacity_l, float initial_l = 0.0f) {
    return fluids::add_tank(impl_, pos, fluid, capacity_l, initial_l);
  }
  std::uint32_t add_pump(Vec3i pos, float boost) {
    return fluids::add_pump(impl_, pos, boost);
  }
  std::uint32_t add_valve(Vec3i pos, bool open = true) {
    return fluids::add_valve(impl_, pos, open);
  }

  // Аккумулирует dt и запускает шаги строго по kFluidTickSeconds (10 Гц).
  void update(float dt_seconds);

  // Принудительный один шаг 0.1 с (детерминизм в тестах/отладке).
  void tick();

  const FluidStats& stats() const noexcept {
    return impl_.stats;
  }
  std::uint32_t active_networks() const {
    return fluids::active_networks(impl_);
  }
  std::uint32_t steps() const noexcept {
    return steps_;
  }

private:
  PipeNetwork::Impl impl_;
  PipeNetwork net_{&impl_}; // borrowed view над impl_
  float accumulator_ = 0.0f;
  std::uint32_t steps_ = 0;
};

} // namespace nd
