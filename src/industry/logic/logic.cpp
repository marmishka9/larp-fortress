// ---------------------------------------------------------------------------
// src/industry/logic/logic.cpp — сеть сигналов, комбинаторы и автоматы
// (M6-LOGIC-01/02).
//
// Зона: src/industry/logic/** (AGENTS.md §2). Здесь живут:
//   * реализация nd::SignalNetwork::Impl из logic.hpp;
//   * методы контрактного nd::SignalNetwork (intern/set/get/update).
//
// Внимание интегратору: src/industry/industry.cpp всё ещё содержит заглушки
// SignalNetwork::intern/set_signal/get_signal/update. Пока obj-файл с
// register_industry() и этот решатель не попадают в один линк как два
// определения, дублирования символов нет (так же, как в M6-FLUIDS-01).
// Заглушки нужно убрать из industry.cpp при интеграции.
//
// Сборка: cmake --build build/tasks/M6-LOGIC-01 --target industry_logic
// ---------------------------------------------------------------------------

#include "logic.hpp"

#include <cstdint>
#include <limits>
#include <utility>

namespace nd {
namespace {

std::int32_t saturate(std::int64_t value) noexcept {
  if (value > static_cast<std::int64_t>(std::numeric_limits<std::int32_t>::max())) {
    return std::numeric_limits<std::int32_t>::max();
  }
  if (value < static_cast<std::int64_t>(std::numeric_limits<std::int32_t>::min())) {
    return std::numeric_limits<std::int32_t>::min();
  }
  return static_cast<std::int32_t>(value);
}

std::int32_t shift_amount(std::int32_t value) noexcept {
  if (value < 0) {
    return 0;
  }
  if (value > 31) {
    return 31;
  }
  return value;
}

} // namespace

// --- сигналы ---------------------------------------------------------------

SignalId SignalNetwork::Impl::intern(std::string_view name) {
  if (name.empty()) {
    return kNoSignal;
  }

  const auto found = name_to_id_.find(std::string(name));
  if (found != name_to_id_.end()) {
    return found->second;
  }

  // SignalId — uint16, id 0 зарезервирован.
  if (signal_names_.size() > static_cast<std::size_t>(std::numeric_limits<SignalId>::max())) {
    return kNoSignal;
  }

  const SignalId id = static_cast<SignalId>(signal_names_.size());
  signal_names_.emplace_back(name);
  name_to_id_.emplace(signal_names_.back(), id);
  signals_.push_back(0);
  stats_.signals = static_cast<std::uint32_t>(signal_count());
  return id;
}

SignalId SignalNetwork::Impl::signal_id(std::string_view name) const {
  if (name.empty()) {
    return kNoSignal;
  }
  const auto found = name_to_id_.find(std::string(name));
  return found != name_to_id_.end() ? found->second : kNoSignal;
}

std::string_view SignalNetwork::Impl::signal_name(SignalId id) const {
  if (id == kNoSignal || static_cast<std::size_t>(id) >= signal_names_.size()) {
    return {};
  }
  return signal_names_[id];
}

std::size_t SignalNetwork::Impl::signal_count() const noexcept {
  return signal_names_.empty() ? 0 : signal_names_.size() - 1;
}

void SignalNetwork::Impl::set_signal(SignalId id, std::int32_t value) {
  if (id == kNoSignal || static_cast<std::size_t>(id) >= signals_.size()) {
    return;
  }
  signals_[id] = value;
}

std::int32_t SignalNetwork::Impl::get_signal(SignalId id) const {
  return read_signal(id);
}

std::int32_t SignalNetwork::Impl::read_signal(SignalId id) const noexcept {
  if (id == kNoSignal || static_cast<std::size_t>(id) >= signals_.size()) {
    return 0;
  }
  return signals_[id];
}

void SignalNetwork::Impl::write_signal(SignalId id, std::int32_t value) noexcept {
  if (id == kNoSignal || static_cast<std::size_t>(id) >= signals_.size()) {
    return;
  }
  signals_[id] = value;
}

// --- узлы ------------------------------------------------------------------

LogicNodeId SignalNetwork::Impl::add_node(LogicNode node) {
  node.active = false;
  const LogicNodeId id = static_cast<LogicNodeId>(nodes_.size());
  nodes_.push_back(std::move(node));

  if (nodes_.back().enabled) {
    ++stats_.nodes;
    switch (nodes_.back().kind) {
    case LogicNodeKind::Constant:
    case LogicNodeKind::Arithmetic:
    case LogicNodeKind::Decider:
    case LogicNodeKind::Selector:
      ++stats_.combinators;
      break;
    case LogicNodeKind::Sensor:
      ++stats_.sensors;
      break;
    case LogicNodeKind::Actuator:
      ++stats_.actuators;
      break;
    case LogicNodeKind::Timer:
      ++stats_.timers;
      break;
    case LogicNodeKind::Counter:
      ++stats_.counters;
      break;
    case LogicNodeKind::Edge:
      ++stats_.edges;
      break;
    }
  }

  order_dirty_ = true;
  return id;
}

LogicNodeId SignalNetwork::Impl::add_constant(SignalId out, std::int32_t value) {
  LogicNode node;
  node.kind = LogicNodeKind::Constant;
  node.out = out;
  node.constant = value;
  return add_node(node);
}

LogicNodeId SignalNetwork::Impl::add_arithmetic(SignalId out, SignalId input, SignalId second,
                                                ArithmeticOp op, std::int32_t constant) {
  LogicNode node;
  node.kind = LogicNodeKind::Arithmetic;
  node.out = out;
  node.in_a = input;
  node.in_b = second;
  node.arith_op = op;
  node.constant = constant;
  return add_node(node);
}

LogicNodeId SignalNetwork::Impl::add_decider(SignalId out, SignalId input, SignalId second,
                                             DeciderOp op, std::int32_t constant) {
  LogicNode node;
  node.kind = LogicNodeKind::Decider;
  node.out = out;
  node.in_a = input;
  node.in_b = second;
  node.decider_op = op;
  node.constant = constant;
  return add_node(node);
}

LogicNodeId SignalNetwork::Impl::add_selector(SignalId out, const std::vector<SignalId>& inputs,
                                              SelectorMode mode) {
  LogicNode node;
  node.kind = LogicNodeKind::Selector;
  node.out = out;
  node.selector_inputs = inputs;
  node.selector_mode = mode;
  return add_node(node);
}

LogicNodeId SignalNetwork::Impl::add_sensor(SignalId out, SensorKind kind, SensorSource source) {
  LogicNode node;
  node.kind = LogicNodeKind::Sensor;
  node.out = out;
  node.sensor_kind = kind;
  node.source = source;
  return add_node(node);
}

LogicNodeId SignalNetwork::Impl::add_actuator(ActuatorKind kind, SignalId input,
                                              std::int32_t threshold) {
  LogicNode node;
  node.kind = LogicNodeKind::Actuator;
  node.actuator_kind = kind;
  node.in_a = input;
  node.threshold = threshold;
  return add_node(node);
}

LogicNodeId SignalNetwork::Impl::add_timer(SignalId out, std::int32_t period_ticks, TimerMode mode,
                                           SignalId enable) {
  LogicNode node;
  node.kind = LogicNodeKind::Timer;
  node.out = out;
  node.in_a = enable;
  node.timer_period = period_ticks > 0 ? period_ticks : 1;
  node.timer_mode = mode;
  return add_node(node);
}

LogicNodeId SignalNetwork::Impl::add_counter(SignalId out, SignalId input, CounterMode mode,
                                             std::int32_t step, SignalId second) {
  LogicNode node;
  node.kind = LogicNodeKind::Counter;
  node.out = out;
  node.in_a = input;
  node.in_b = second;
  node.counter_mode = mode;
  node.counter_step = step;
  return add_node(node);
}

LogicNodeId SignalNetwork::Impl::add_edge(SignalId out, SignalId input, EdgeKind kind) {
  LogicNode node;
  node.kind = LogicNodeKind::Edge;
  node.out = out;
  node.in_a = input;
  node.edge_kind = kind;
  return add_node(node);
}

bool SignalNetwork::Impl::remove_node(LogicNodeId id) {
  LogicNode* target = node(id);
  if (target == nullptr || !target->enabled) {
    return false;
  }

  target->enabled = false;
  --stats_.nodes;
  switch (target->kind) {
  case LogicNodeKind::Constant:
  case LogicNodeKind::Arithmetic:
  case LogicNodeKind::Decider:
  case LogicNodeKind::Selector:
    --stats_.combinators;
    break;
  case LogicNodeKind::Sensor:
    --stats_.sensors;
    break;
  case LogicNodeKind::Actuator:
    --stats_.actuators;
    break;
  case LogicNodeKind::Timer:
    --stats_.timers;
    break;
  case LogicNodeKind::Counter:
    --stats_.counters;
    break;
  case LogicNodeKind::Edge:
    --stats_.edges;
    break;
  }

  order_dirty_ = true;
  return true;
}

LogicNode* SignalNetwork::Impl::node(LogicNodeId id) {
  if (id == kInvalidLogicNode || static_cast<std::size_t>(id) >= nodes_.size()) {
    return nullptr;
  }
  return &nodes_[id];
}

const LogicNode* SignalNetwork::Impl::node(LogicNodeId id) const {
  if (id == kInvalidLogicNode || static_cast<std::size_t>(id) >= nodes_.size()) {
    return nullptr;
  }
  return &nodes_[id];
}

bool SignalNetwork::Impl::set_sensor_value(LogicNodeId id, std::int32_t value) {
  LogicNode* target = node(id);
  if (target == nullptr || target->kind != LogicNodeKind::Sensor) {
    return false;
  }
  target->value = value;
  return true;
}

bool SignalNetwork::Impl::set_sensor_source(LogicNodeId id, SensorSource source) {
  LogicNode* target = node(id);
  if (target == nullptr || target->kind != LogicNodeKind::Sensor) {
    return false;
  }
  target->source = source;
  return true;
}

bool SignalNetwork::Impl::reset_timer(LogicNodeId id) {
  LogicNode* target = node(id);
  if (target == nullptr || target->kind != LogicNodeKind::Timer) {
    return false;
  }
  target->timer_elapsed = 0;
  target->timer_done = false;
  target->value = 0;
  target->active = false;
  return true;
}

bool SignalNetwork::Impl::reset_counter(LogicNodeId id) {
  LogicNode* target = node(id);
  if (target == nullptr || target->kind != LogicNodeKind::Counter) {
    return false;
  }
  target->counter_state = 0;
  target->value = 0;
  target->active = false;
  return true;
}

void SignalNetwork::Impl::set_world_time(std::int32_t seconds) noexcept {
  world_time_ = seconds;
}

// --- провода ---------------------------------------------------------------

bool SignalNetwork::Impl::add_wire(LogicNodeId from, LogicNodeId to) {
  if (from == kInvalidLogicNode || to == kInvalidLogicNode ||
      static_cast<std::size_t>(from) >= nodes_.size() ||
      static_cast<std::size_t>(to) >= nodes_.size()) {
    return false;
  }
  if (!nodes_[from].enabled || !nodes_[to].enabled) {
    return false;
  }
  for (const LogicWire& wire : wires_) {
    if (wire.from == from && wire.to == to) {
      return false;
    }
  }

  wires_.push_back(LogicWire{from, to});
  ++stats_.wires;
  order_dirty_ = true;
  return true;
}

void SignalNetwork::Impl::clear_wires() {
  wires_.clear();
  stats_.wires = 0;
  order_dirty_ = true;
}

// --- топологический порядок ------------------------------------------------

void SignalNetwork::Impl::rebuild_order() {
  const std::size_t count = nodes_.size();

  order_.clear();
  order_.reserve(count);
  queue_.clear();
  queue_.reserve(count);
  in_degree_.assign(count, 0);
  adjacency_.resize(count);
  for (std::vector<LogicNodeId>& edges : adjacency_) {
    edges.clear();
  }

  for (const LogicWire& wire : wires_) {
    if (wire.from >= count || wire.to >= count) {
      continue;
    }
    if (!nodes_[wire.from].enabled || !nodes_[wire.to].enabled) {
      continue;
    }
    adjacency_[wire.from].push_back(wire.to);
    ++in_degree_[wire.to];
  }

  for (std::size_t i = 0; i < count; ++i) {
    if (nodes_[i].enabled && in_degree_[i] == 0) {
      queue_.push_back(static_cast<LogicNodeId>(i));
    }
  }

  for (std::size_t head = 0; head < queue_.size(); ++head) {
    const LogicNodeId id = queue_[head];
    order_.push_back(id);
    for (LogicNodeId next : adjacency_[id]) {
      if (in_degree_[next] > 0) {
        --in_degree_[next];
        if (in_degree_[next] == 0) {
          queue_.push_back(next);
        }
      }
    }
  }

  // Всё, что осталось, — циклы и узлы за ними. Оцениваем их ровно один раз
  // в порядке регистрации: сеть не зависает и не считает узел дважды.
  std::uint32_t cycle_nodes = 0;
  for (std::size_t i = 0; i < count; ++i) {
    if (nodes_[i].enabled && in_degree_[i] > 0) {
      order_.push_back(static_cast<LogicNodeId>(i));
      ++cycle_nodes;
    }
  }

  stats_.cycle_nodes = cycle_nodes;
  order_dirty_ = false;
}

// --- оценка 4 Гц -----------------------------------------------------------

std::int32_t SignalNetwork::Impl::arithmetic(ArithmeticOp op, std::int32_t a,
                                             std::int32_t b) noexcept {
  switch (op) {
  case ArithmeticOp::Add:
    return saturate(static_cast<std::int64_t>(a) + b);
  case ArithmeticOp::Sub:
    return saturate(static_cast<std::int64_t>(a) - b);
  case ArithmeticOp::Mul:
    return saturate(static_cast<std::int64_t>(a) * b);
  case ArithmeticOp::Div:
    return b == 0 ? 0 : saturate(static_cast<std::int64_t>(a) / b);
  case ArithmeticOp::Mod:
    return b == 0 ? 0 : saturate(static_cast<std::int64_t>(a) % b);
  case ArithmeticOp::Min:
    return a < b ? a : b;
  case ArithmeticOp::Max:
    return a > b ? a : b;
  case ArithmeticOp::And:
    return a & b;
  case ArithmeticOp::Or:
    return a | b;
  case ArithmeticOp::Xor:
    return a ^ b;
  case ArithmeticOp::ShiftLeft:
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(a) << shift_amount(b));
  case ArithmeticOp::ShiftRight:
    return a >> shift_amount(b);
  }
  return 0;
}

std::int32_t SignalNetwork::Impl::selector_value(const LogicNode& node) const {
  const bool explicit_inputs = !node.selector_inputs.empty();
  std::size_t count = 0;
  if (explicit_inputs) {
    count = node.selector_inputs.size();
  } else if (node.in_a != kNoSignal) {
    count = node.in_b != kNoSignal ? 2 : 1;
  }
  if (count == 0) {
    return 0;
  }

  const auto at = [this, &node, explicit_inputs](std::size_t index) {
    const SignalId id =
        explicit_inputs ? node.selector_inputs[index] : (index == 0 ? node.in_a : node.in_b);
    return read_signal(id);
  };

  switch (node.selector_mode) {
  case SelectorMode::First:
    for (std::size_t i = 0; i < count; ++i) {
      const std::int32_t value = at(i);
      if (value != 0) {
        return value;
      }
    }
    return 0;
  case SelectorMode::Last: {
    std::int32_t last = 0;
    for (std::size_t i = 0; i < count; ++i) {
      const std::int32_t value = at(i);
      if (value != 0) {
        last = value;
      }
    }
    return last;
  }
  case SelectorMode::Max: {
    std::int32_t best = at(0);
    for (std::size_t i = 1; i < count; ++i) {
      const std::int32_t value = at(i);
      if (value > best) {
        best = value;
      }
    }
    return best;
  }
  case SelectorMode::Min: {
    std::int32_t best = at(0);
    for (std::size_t i = 1; i < count; ++i) {
      const std::int32_t value = at(i);
      if (value < best) {
        best = value;
      }
    }
    return best;
  }
  case SelectorMode::Sum: {
    std::int64_t sum = 0;
    for (std::size_t i = 0; i < count; ++i) {
      sum += at(i);
    }
    return saturate(sum);
  }
  case SelectorMode::Count: {
    std::int32_t nonzero = 0;
    for (std::size_t i = 0; i < count; ++i) {
      if (at(i) != 0) {
        ++nonzero;
      }
    }
    return nonzero;
  }
  }
  return 0;
}

void SignalNetwork::Impl::evaluate(LogicNode& node) {
  switch (node.kind) {
  case LogicNodeKind::Constant:
    node.value = node.constant;
    write_signal(node.out, node.value);
    break;
  case LogicNodeKind::Arithmetic: {
    const std::int32_t a = read_signal(node.in_a);
    const std::int32_t b = node.in_b != kNoSignal ? read_signal(node.in_b) : node.constant;
    node.value = arithmetic(node.arith_op, a, b);
    write_signal(node.out, node.value);
    break;
  }
  case LogicNodeKind::Decider: {
    const std::int32_t a = read_signal(node.in_a);
    const std::int32_t b = node.in_b != kNoSignal ? read_signal(node.in_b) : node.constant;
    bool condition = false;
    switch (node.decider_op) {
    case DeciderOp::Equal:
      condition = a == b;
      break;
    case DeciderOp::NotEqual:
      condition = a != b;
      break;
    case DeciderOp::Less:
      condition = a < b;
      break;
    case DeciderOp::LessEqual:
      condition = a <= b;
      break;
    case DeciderOp::Greater:
      condition = a > b;
      break;
    case DeciderOp::GreaterEqual:
      condition = a >= b;
      break;
    }
    node.value = condition ? 1 : 0;
    write_signal(node.out, node.value);
    break;
  }
  case LogicNodeKind::Selector:
    node.value = selector_value(node);
    write_signal(node.out, node.value);
    break;
  case LogicNodeKind::Sensor:
    if (node.source.read != nullptr) {
      node.value = node.source.read(node.source.context);
    } else if (node.sensor_kind == SensorKind::Time) {
      node.value = world_time_;
    }
    write_signal(node.out, node.value);
    break;
  case LogicNodeKind::Actuator:
    node.value = read_signal(node.in_a);
    node.active = node.value > node.threshold;
    write_signal(node.out, node.value);
    break;
  case LogicNodeKind::Timer: {
    // Вход разрешения отсутствует — таймер идёт всегда. 0 сбрасывает его.
    const bool running = node.in_a == kNoSignal || read_signal(node.in_a) != 0;
    if (!running) {
      node.timer_elapsed = 0;
      node.timer_done = false;
      node.value = 0;
      node.active = false;
      write_signal(node.out, 0);
      break;
    }

    if (node.timer_mode == TimerMode::OneShot && node.timer_done) {
      node.value = 0;
      node.active = false;
      write_signal(node.out, 0);
      break;
    }

    const std::int32_t period = node.timer_period > 0 ? node.timer_period : 1;
    ++node.timer_elapsed;
    if (node.timer_elapsed >= period) {
      node.timer_elapsed = 0;
      node.value = 1;
      node.active = true;
      if (node.timer_mode == TimerMode::OneShot) {
        node.timer_done = true;
      }
    } else {
      node.value = 0;
      node.active = false;
    }
    write_signal(node.out, node.value);
    break;
  }
  case LogicNodeKind::Counter: {
    std::int64_t delta = 0;
    switch (node.counter_mode) {
    case CounterMode::Up: {
      const std::int32_t input =
          node.in_a != kNoSignal ? read_signal(node.in_a) : node.counter_step;
      delta = input;
      break;
    }
    case CounterMode::Down: {
      const std::int32_t input =
          node.in_a != kNoSignal ? read_signal(node.in_a) : node.counter_step;
      delta = -static_cast<std::int64_t>(input);
      break;
    }
    case CounterMode::UpDown:
      delta = static_cast<std::int64_t>(read_signal(node.in_a)) - read_signal(node.in_b);
      break;
    }

    node.counter_state = saturate(static_cast<std::int64_t>(node.counter_state) + delta);
    node.value = node.counter_state;
    node.active = node.counter_state > node.threshold;
    write_signal(node.out, node.value);
    break;
  }
  case LogicNodeKind::Edge: {
    const std::int32_t input = read_signal(node.in_a);
    const bool now = input != 0;
    bool pulse = false;
    if (node.edge_primed) {
      const bool before = node.edge_previous != 0;
      switch (node.edge_kind) {
      case EdgeKind::Rising:
        pulse = now && !before;
        break;
      case EdgeKind::Falling:
        pulse = !now && before;
        break;
      case EdgeKind::Both:
        pulse = now != before;
        break;
      }
    }
    node.edge_previous = input;
    node.edge_primed = true;
    node.value = pulse ? 1 : 0;
    node.active = pulse;
    write_signal(node.out, node.value);
    break;
  }
  }
}

void SignalNetwork::Impl::update(float dt_seconds) {
  if (!(dt_seconds > 0.0f)) {
    return;
  }
  if (order_dirty_) {
    rebuild_order();
  }

  std::uint32_t evaluated = 0;
  for (LogicNodeId id : order_) {
    LogicNode& current = nodes_[id];
    if (!current.enabled) {
      continue;
    }
    evaluate(current);
    ++evaluated;
  }

  ++stats_.ticks;
  stats_.last_evaluated = evaluated;
}

bool SignalNetwork::Impl::actuator_active(LogicNodeId id) const {
  const LogicNode* target = node(id);
  return target != nullptr && target->kind == LogicNodeKind::Actuator && target->active;
}

std::int32_t SignalNetwork::Impl::node_value(LogicNodeId id) const {
  const LogicNode* target = node(id);
  return target != nullptr ? target->value : 0;
}

// --- контрактный SignalNetwork ---------------------------------------------

SignalId SignalNetwork::intern(std::string_view name) {
  return impl_ != nullptr ? impl_->intern(name) : kNoSignal;
}

void SignalNetwork::set_signal(SignalId id, std::int32_t value) {
  if (impl_ != nullptr) {
    impl_->set_signal(id, value);
  }
}

std::int32_t SignalNetwork::get_signal(SignalId id) const {
  return impl_ != nullptr ? impl_->get_signal(id) : 0;
}

void SignalNetwork::update(float dt_seconds) {
  if (impl_ != nullptr) {
    impl_->update(dt_seconds);
  }
}

} // namespace nd
