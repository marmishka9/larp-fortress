#pragma once

// ---------------------------------------------------------------------------
// src/industry/logic/logic.hpp — логические схемы (задача M6-LOGIC-01).
//
// Зона: src/industry/logic/** (AGENTS.md §2). Контракт не меняется:
//   * nd::SignalNetwork / nd::SignalId — из include/contracts/industry.hpp и
//     include/contracts/core.hpp;
//   * здесь определён непрозрачный nd::SignalNetwork::Impl.
//
// Модель (docs/SPEC.md §10.6):
//   * сеть сигналов = один SignalNetwork::Impl. Имена сигналов
//     интернируются только на границе (загрузка/UI/отладка); внутри сети
//     используются SignalId (uint16) и значения int32;
//   * узел сети — комбинатор (constant/arithmetic/decider/selector), датчик
//     (склад/бак/энергия/время/враг) или исполнитель
//     (дверь/насос/лента/станок/лампа/сирена);
//   * провода задают направленные зависимости узлов. Перед оценкой сеть
//     строит топологический порядок (Kahn), чтобы источник сигнала
//     вычислялся раньше потребителя. Узлы, не вошедшие в порядок из-за
//     цикла, всё равно вычисляются ровно один раз за тик в порядке
//     регистрации — обратная связь не вешает сеть;
//   * отсутствующий/неизвестный сигнал читается как 0;
//   * шаг оценки — 4 Гц (kLogicTickSeconds = 0.25 с). В горячем пути нет
//     std::string и нет поиска сигналов по имени.
//
// Владение: состояние живёт в SignalNetwork::Impl; контрактный handle хранит
// только заимствованный указатель. LogicSystem владеет одним Impl и
// аккумулирует dt до шага 4 Гц.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "contracts/core.hpp"
#include "contracts/industry.hpp"

namespace nd {

// SignalId 0 зарезервирован под «нет сигнала»: чтение всегда даёт 0.
inline constexpr SignalId kNoSignal = 0;

// 4 Гц — частота оценки логики (docs/SPEC.md §3, SystemRate::Hz4).
inline constexpr float kLogicTickSeconds = 0.25f;

using LogicNodeId = std::uint32_t;
inline constexpr LogicNodeId kInvalidLogicNode = 0xFFFFFFFFu;

enum class LogicNodeKind : std::uint8_t {
  Constant = 0,
  Arithmetic = 1,
  Decider = 2,
  Selector = 3,
  Sensor = 4,
  Actuator = 5,
};

enum class ArithmeticOp : std::uint8_t {
  Add = 0,
  Sub = 1,
  Mul = 2,
  Div = 3,
  Mod = 4,
  Min = 5,
  Max = 6,
  And = 7,
  Or = 8,
  Xor = 9,
  ShiftLeft = 10,
  ShiftRight = 11,
};

// Условие возвращает 1 (истина) или 0 (ложь).
enum class DeciderOp : std::uint8_t {
  Equal = 0,
  NotEqual = 1,
  Less = 2,
  LessEqual = 3,
  Greater = 4,
  GreaterEqual = 5,
};

enum class SelectorMode : std::uint8_t {
  First = 0, // первое ненулевое значение, иначе 0
  Last = 1,  // последнее ненулевое значение, иначе 0
  Max = 2,
  Min = 3,
  Sum = 4,   // насыщающая сумма
  Count = 5, // количество ненулевых входов
};

enum class SensorKind : std::uint8_t {
  Storage = 0, // содержимое склада
  Tank = 1,    // уровень бака
  Energy = 2,  // заряд энергосети
  Time = 3,    // игровое время (секунды)
  Enemy = 4,   // присутствие врагов (0/1)
};

enum class ActuatorKind : std::uint8_t {
  Door = 0,
  Pump = 1,
  Belt = 2,
  Machine = 3,
  Lamp = 4,
  Siren = 5,
};

// Внешний источник показаний датчика. Вызывается на шаге 4 Гц; не должен
// блокироваться и не должен бросать исключений.
using SensorFn = std::int32_t (*)(void* context);

struct SensorSource {
  SensorFn read = nullptr;
  void* context = nullptr;
};

// Один узел сети. Поля конфигурации задаются при создании, `value`/`active` —
// результат последней оценки.
struct LogicNode {
  LogicNodeKind kind = LogicNodeKind::Constant;
  bool enabled = true;

  SignalId out = kNoSignal;  // сигнал записи результата (0 = не писать)
  SignalId in_a = kNoSignal; // первый входной сигнал
  SignalId in_b = kNoSignal; // второй входной сигнал (0 = взять constant)
  std::int32_t constant = 0; // константа/резервный операнд/порог условия

  ArithmeticOp arith_op = ArithmeticOp::Add;
  DeciderOp decider_op = DeciderOp::Greater;
  SelectorMode selector_mode = SelectorMode::First;
  SensorKind sensor_kind = SensorKind::Storage;
  ActuatorKind actuator_kind = ActuatorKind::Door;

  // Селектор читает либо явный список сигналов, либо пару in_a/in_b.
  std::vector<SignalId> selector_inputs;

  SensorSource source{};

  // Исполнитель активен, когда входное значение строго больше порога.
  std::int32_t threshold = 0;

  // Результат последней оценки.
  std::int32_t value = 0;
  bool active = false;
};

struct LogicWire {
  LogicNodeId from = kInvalidLogicNode;
  LogicNodeId to = kInvalidLogicNode;
};

struct LogicNetworkStats {
  std::uint32_t nodes = 0;       // включённые узлы
  std::uint32_t wires = 0;       // провода (в том числе к выключенным узлам)
  std::uint32_t signals = 0;     // интернированные имена
  std::uint32_t cycle_nodes = 0; // узлы вне топологического порядка
  std::uint32_t combinators = 0;
  std::uint32_t sensors = 0;
  std::uint32_t actuators = 0;
  std::uint64_t ticks = 0;
  std::uint32_t last_evaluated = 0;
};

// Определение непрозрачного состояния контракта. Живёт в зоне industry/logic.
struct SignalNetwork::Impl {
  Impl() noexcept = default;

  // --- сигналы (граница: имена, загрузка, отладка) -------------------------
  SignalId intern(std::string_view name);
  SignalId signal_id(std::string_view name) const;
  std::string_view signal_name(SignalId id) const;
  std::size_t signal_count() const noexcept;

  void set_signal(SignalId id, std::int32_t value);
  std::int32_t get_signal(SignalId id) const;

  // --- узлы ----------------------------------------------------------------
  LogicNodeId add_node(LogicNode node);
  LogicNodeId add_constant(SignalId out, std::int32_t value);
  LogicNodeId add_arithmetic(SignalId out, SignalId input, SignalId second, ArithmeticOp op,
                             std::int32_t constant = 0);
  LogicNodeId add_decider(SignalId out, SignalId input, SignalId second, DeciderOp op,
                          std::int32_t constant = 0);
  LogicNodeId add_selector(SignalId out, const std::vector<SignalId>& inputs,
                           SelectorMode mode = SelectorMode::First);
  LogicNodeId add_sensor(SignalId out, SensorKind kind, SensorSource source = {});
  LogicNodeId add_actuator(ActuatorKind kind, SignalId input, std::int32_t threshold = 0);

  // Выключает узел, не сдвигая id остальных (id остаётся валидным для чтения).
  bool remove_node(LogicNodeId id);
  LogicNode* node(LogicNodeId id);
  const LogicNode* node(LogicNodeId id) const;

  bool set_sensor_value(LogicNodeId id, std::int32_t value);
  bool set_sensor_source(LogicNodeId id, SensorSource source);
  void set_world_time(std::int32_t seconds) noexcept;
  std::int32_t world_time() const noexcept {
    return world_time_;
  }

  // --- провода -------------------------------------------------------------
  bool add_wire(LogicNodeId from, LogicNodeId to);
  void clear_wires();
  std::size_t wire_count() const noexcept {
    return wires_.size();
  }

  // --- оценка --------------------------------------------------------------
  void rebuild_order();
  void update(float dt_seconds);

  const LogicNetworkStats& stats() const noexcept {
    return stats_;
  }
  const std::vector<LogicNode>& nodes() const noexcept {
    return nodes_;
  }
  const std::vector<LogicWire>& wires() const noexcept {
    return wires_;
  }
  bool actuator_active(LogicNodeId id) const;
  std::int32_t node_value(LogicNodeId id) const;
  bool topology_dirty() const noexcept {
    return order_dirty_;
  }

private:
  std::int32_t read_signal(SignalId id) const noexcept;
  void write_signal(SignalId id, std::int32_t value) noexcept;
  void evaluate(LogicNode& node);
  std::int32_t selector_value(const LogicNode& node) const;

  static std::int32_t arithmetic(ArithmeticOp op, std::int32_t a, std::int32_t b) noexcept;

  // Имена и значения сигналов. signals_[id] соответствует signal_names_[id].
  std::vector<std::string> signal_names_ = {std::string{}}; // индекс 0 — пустая строка
  std::vector<std::int32_t> signals_ = {0};                 // индекс 0 — «нет сигнала», всегда 0
  std::unordered_map<std::string, SignalId> name_to_id_;

  std::vector<LogicNode> nodes_;
  std::vector<LogicWire> wires_;

  // Рабочие буферы топологического порядка; переиспользуются без аллокаций
  // между шагами 4 Гц.
  std::vector<LogicNodeId> order_;
  std::vector<std::uint32_t> in_degree_;
  std::vector<std::vector<LogicNodeId>> adjacency_;
  std::vector<LogicNodeId> queue_;

  std::int32_t world_time_ = 0;
  LogicNetworkStats stats_{};
  bool order_dirty_ = true;
};

// Система логики: владеет одной сетью и выполняет шаги 4 Гц, накапливая dt.
// Несколько сетей = несколько LogicSystem/SignalNetwork::Impl.
class LogicSystem {
public:
  LogicSystem() noexcept = default;

  SignalNetwork network() noexcept {
    return SignalNetwork(&impl_);
  }
  SignalNetwork::Impl& impl() noexcept {
    return impl_;
  }
  const SignalNetwork::Impl& impl() const noexcept {
    return impl_;
  }

  // Накопительный тик: выполняет шаги 4 Гц, пока не исчерпан dt. Возвращает
  // true, если выполнен хотя бы один шаг.
  bool tick(float dt_seconds);
  // Один шаг 4 Гц немедленно (нормально вызывается планировщиком Hz4).
  void step();

  const LogicNetworkStats& stats() const noexcept {
    return impl_.stats();
  }
  std::uint64_t steps() const noexcept {
    return steps_;
  }

private:
  SignalNetwork::Impl impl_;
  float accumulator_ = 0.0f;
  std::uint64_t steps_ = 0;
};

} // namespace nd
