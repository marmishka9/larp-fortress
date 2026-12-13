#pragma once

// ---------------------------------------------------------------------------
// src/industry/fluids/fluids.hpp — трубы, давление и потоки (M6-FLUIDS-01/02).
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
//   * давление узла = объём / ёмкость (доля заполнения), всегда в [0, 1];
//   * поток через ребро идёт от большего давления к меньшему (в обе стороны,
//     порядок индексов узлов на направление не влияет) и ограничен
//     пропускной способностью обоих узлов (л за тик 10 Гц);
//   * насос умножает пропускную способность своих рёбер на (1 + boost) и
//     добавляет к собственному давлению напор `pump_head`: этого хватает,
//     чтобы выталкивать жидкость в узел с давлением выше на величину напора
//     (насос как источник давления). Обратная сторона правила: насос не
//     всосёт жидкость из узла, чьё давление не превышает (давление насоса +
//     напор), поэтому насос с напором питают через inject() — это моделирует
//     вход от трубы/машины;
//   * закрытый клапан полностью перекрывает инцидентные рёбра;
//   * две непустые разные жидкости через ребро не смешиваются;
//   * утечки: глобальная доля объёма труб за тик (set_leak_rate) плюс
//     индивидуальная доля узла (set_node_leak, «разрыв трубы»);
//   * приоритеты 1..5 задают порядок, в котором узел отдаёт жидкость: при
//     нехватке сначала обслуживаются соседи с меньшим priority. Порядок
//     хранится в списке связей и пересобирается только при изменении
//     топологии/приоритета, не в тике;
//   * клампы: объём всегда в [0, capacity], давление >= 0; срезанный объём
//     (перелив сверх ёмкости, остаток ниже kVolumeEps) не теряется молча —
//     он учитывается в `FluidStats::purged_l`;
//   * объём переносится точным вычитанием/сложением, поэтому не создаётся и
//     не исчезает: total_volume + leaked_l + purged_l сохраняется.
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

// --- параметры M6-FLUIDS-02 ------------------------------------------------
inline constexpr float kMaxPumpHead = 2.0f;          // потолок напора (в единицах давления)
inline constexpr float kMaxLeakRate = 1.0f;          // доля объёма узла за тик (0..1)
inline constexpr std::uint8_t kFluidPriorityMin = 1; // 1 — высший
inline constexpr std::uint8_t kFluidPriorityMax = 5; // 5 — низший
inline constexpr std::uint8_t kFluidPriorityDefault = 3;

enum class FluidNodeKind : std::uint8_t {
  Pipe = 0,
  Pump = 1,
  Valve = 2,
  Tank = 3,
};

// Один узел сети. `links` — индексы соседей в `PipeNetwork::Impl::nodes`;
// связи симметричны, список соседей отсортирован по приоритету соседа
// (стабильно: равные приоритеты сохраняют порядок добавления). Один узел
// держит только один FluidId.
struct FluidNode {
  Vec3i pos{};
  FluidNodeKind kind = FluidNodeKind::Pipe;
  DefId fluid = kInvalidDef;
  float volume_l = 0.0f;
  float capacity_l = kDefaultPipeCapacityL;
  float throughput_l = kDefaultPipeThroughputL; // л за тик 10 Гц
  float pump_boost = 0.0f; // насос: множитель (1 + boost) к пропускной способности
  float pump_head = 0.0f;  // насос: добавка к давлению при выталкивании, 0..kMaxPumpHead
  float leak_rate = 0.0f;  // доля объёма узла за тик (разрыв/утечка), 0 = герметичен
  bool valve_open = true;  // клапан
  std::uint8_t priority = kFluidPriorityDefault; // 1 (высший) .. 5 (низший)
  std::vector<std::uint32_t> links;
};

// Статистика сети. `moved_l`/`max_edge_flow_l` — за последний шаг; счётчики
// `overflow_events`/`leaked_l`/`purged_l` — накопительные. `purged_l` — объём,
// срезанный клампом (перелив сверх ёмкости, остаток ниже kVolumeEps); он не
// является утечкой, но нужен, чтобы масса сходилась до последнего литра.
struct FluidStats {
  std::uint32_t nodes = 0;
  std::uint32_t edges = 0;
  float moved_l = 0.0f;
  float max_edge_flow_l = 0.0f;
  float leaked_l = 0.0f;
  float purged_l = 0.0f;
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
// Для существующего узла обновляются настраиваемые параметры (kind,
// throughput, boost, head, valve_open, priority), объём и ёмкость не трогаются.
// `pump_head` зажимается в [0, kMaxPumpHead], `priority` — в [1, 5].
std::uint32_t add_node(PipeNetwork::Impl& net, Vec3i pos, FluidNodeKind kind, float capacity_l,
                       float throughput_l, float pump_boost, bool valve_open,
                       float pump_head = 0.0f, std::uint8_t priority = kFluidPriorityDefault);

std::uint32_t add_pipe(PipeNetwork::Impl& net, Vec3i pos);
std::uint32_t add_tank(PipeNetwork::Impl& net, Vec3i pos, DefId fluid, float capacity_l,
                       float initial_l);
std::uint32_t add_pump(PipeNetwork::Impl& net, Vec3i pos, float boost, float head = 0.0f);
std::uint32_t add_valve(PipeNetwork::Impl& net, Vec3i pos, bool open);

// Явно соединяет два существующих узла (дополняет авто-связывание по соседству).
bool connect(PipeNetwork::Impl& net, Vec3i a, Vec3i b);

// Настройка насоса: boost >= 0, head в [0, kMaxPumpHead]. false — узла нет или
// это не насос.
bool set_pump(PipeNetwork::Impl& net, Vec3i pos, float boost, float head);

// Открыть/закрыть клапан. Возвращает false, если узла нет или это не клапан.
bool set_valve(PipeNetwork::Impl& net, Vec3i pos, bool open);

// Приоритет узла 1..5 (зажимается). false — узла нет. Меняет порядок раздачи
// жидкости соседям, поэтому пересобирает их списки связей.
bool set_node_priority(PipeNetwork::Impl& net, Vec3i pos, std::uint8_t priority);

// Индивидуальная утечка узла (доля объёма за тик, зажимается в [0, kMaxLeakRate]).
// 0 — узел герметичен. false — узла нет.
bool set_node_leak(PipeNetwork::Impl& net, Vec3i pos, float rate);

// Добавляет жидкость в узел. Возвращает фактически добавленный объём; излишек
// сверх ёмкости отбрасывается и учитывается в overflow_events.
float inject(PipeNetwork::Impl& net, Vec3i pos, DefId fluid, float volume_l);

// Один шаг решателя давления/потока. `dt_seconds` масштабирует перенос.
void solve(PipeNetwork::Impl& net, float dt_seconds);

// Чтение состояния (live: давление всегда пересчитывается из объёма и лежит
// в [0, 1]; для несуществующего узла — 0).
const FluidNode* find_node(const PipeNetwork::Impl& net, Vec3i pos) noexcept;
float volume_at(const PipeNetwork::Impl& net, Vec3i pos) noexcept;
float pressure_at(const PipeNetwork::Impl& net, Vec3i pos) noexcept;
DefId fluid_at(const PipeNetwork::Impl& net, Vec3i pos) noexcept;
float pump_head_at(const PipeNetwork::Impl& net, Vec3i pos) noexcept;
float node_leak_at(const PipeNetwork::Impl& net, Vec3i pos) noexcept;
std::uint8_t priority_at(const PipeNetwork::Impl& net, Vec3i pos) noexcept;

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
  std::uint32_t add_pump(Vec3i pos, float boost, float head = 0.0f) {
    return fluids::add_pump(impl_, pos, boost, head);
  }
  std::uint32_t add_valve(Vec3i pos, bool open = true) {
    return fluids::add_valve(impl_, pos, open);
  }

  bool set_pump(Vec3i pos, float boost, float head) {
    return fluids::set_pump(impl_, pos, boost, head);
  }
  bool set_valve(Vec3i pos, bool open) {
    return fluids::set_valve(impl_, pos, open);
  }
  bool set_node_priority(Vec3i pos, std::uint8_t priority) {
    return fluids::set_node_priority(impl_, pos, priority);
  }
  bool set_node_leak(Vec3i pos, float rate) {
    return fluids::set_node_leak(impl_, pos, rate);
  }
  float inject(Vec3i pos, DefId fluid, float volume_l) {
    return fluids::inject(impl_, pos, fluid, volume_l);
  }
  void set_leak_rate(float rate) {
    fluids::set_leak_rate(impl_, rate);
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
  float total_volume() const noexcept {
    return fluids::total_volume(impl_);
  }
  float pressure_at(Vec3i pos) const noexcept {
    return fluids::pressure_at(impl_, pos);
  }

private:
  PipeNetwork::Impl impl_;
  PipeNetwork net_{&impl_}; // borrowed view над impl_
  float accumulator_ = 0.0f;
  std::uint32_t steps_ = 0;
};

} // namespace nd
