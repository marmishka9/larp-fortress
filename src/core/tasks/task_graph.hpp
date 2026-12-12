#pragma once

// ---------------------------------------------------------------------------
// src/core/tasks/task_graph.hpp — внутренний граф задач (не контракт).
//
// Назначение: описать DAG систем тика и выполнить независимые узлы через
// TaskPool, не добавляя ничего в include/contracts/core.hpp.
//
// Модель:
//   * add() регистрирует узел (TaskFn + borrowed context + priority) и
//     возвращает NodeId;
//   * depends_on(node, dependency) объявляет ребро "node после dependency";
//   * validate() проверяет DAG (нет циклов, нет дуг на себя и дублей);
//     run() делает ту же проверку и отказывает пустому графу/циклу;
//   * run() планирует готовые узлы через TaskPool; завершившийся узел
//     отправляет своих потомков, когда обнуляется их счётчик зависимостей;
//   * wait() блокируется, пока все узлы текущего запуска не завершатся;
//     повторный вызов идемпотентен.
//
// Владение: TaskGraph владеет описаниями узлов; context — borrowed, как в
// контракте TaskFn. TaskGraph не потокобезопасен для add()/depends_on();
// run()/wait() можно вызывать из одного потока-владельца.
// ---------------------------------------------------------------------------

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

#include "contracts/core.hpp"

namespace nd {

class TaskGraph {
public:
  using NodeId = std::uint32_t;
  static constexpr NodeId kInvalidNode = 0xFFFFFFFFu;

  TaskGraph() = default;
  TaskGraph(const TaskGraph&) = delete;
  TaskGraph& operator=(const TaskGraph&) = delete;
  TaskGraph(TaskGraph&&) = delete;
  TaskGraph& operator=(TaskGraph&&) = delete;

  // Registers a node. Returns kInvalidNode while the graph is running or if
  // the id space is exhausted. A null context is replaced by a non-null dummy
  // address, so TaskFn always receives a usable pointer.
  NodeId add(TaskFn fn, void* context = nullptr, TaskPriority prio = TaskPriority::Normal);

  // Declares that `node` runs after `dependency`. Rejects invalid ids,
  // self-edges and duplicate edges; cycles are reported by validate()/run().
  bool depends_on(NodeId node, NodeId dependency);

  // True if the graph is a valid DAG. An empty graph is a valid DAG.
  bool validate() const;

  // Validates and schedules the graph through `pool`. Returns false for an
  // empty graph, a cycle, or a graph that is already running. Does not block;
  // pair it with wait().
  bool run(TaskPool& pool);

  // Waits until every node of the current run has completed. Idempotent; a
  // graph that was never run returns immediately.
  void wait();

  std::size_t size() const;

  // Drops all nodes. A no-op while the graph is running.
  void clear();

private:
  struct Node {
    TaskGraph* graph = nullptr;
    TaskFn fn = nullptr;
    void* context = nullptr;
    TaskPriority prio = TaskPriority::Normal;
    std::vector<NodeId> dependencies;
    std::vector<NodeId> dependents;
    std::uint32_t remaining = 0;
  };

  static void node_entry(void* context);
  void complete_node(Node& node);
  bool validate_locked() const;

  std::vector<Node> nodes_;
  mutable std::mutex mutex_;
  std::condition_variable completed_cv_;
  TaskPool* active_pool_ = nullptr;
  std::size_t unfinished_ = 0;
  bool busy_ = false;
};

} // namespace nd
