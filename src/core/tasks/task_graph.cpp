#include "task_graph.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace nd {
namespace {

// Non-null context for nodes registered without one. Keeps the TaskFn
// guarantee ("context is never null when invoked") true for the graph too.
std::uint8_t g_graph_dummy_context = 0;

} // namespace

TaskGraph::NodeId TaskGraph::add(TaskFn fn, void* context, TaskPriority prio) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (busy_ || nodes_.size() >= static_cast<std::size_t>(kInvalidNode)) {
    return kInvalidNode;
  }

  const NodeId id = static_cast<NodeId>(nodes_.size());
  nodes_.push_back(Node{});
  Node& node = nodes_.back();
  node.graph = this;
  node.fn = fn;
  node.context = context ? context : &g_graph_dummy_context;
  node.prio = prio;
  return id;
}

bool TaskGraph::depends_on(NodeId node, NodeId dependency) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (busy_) {
    return false;
  }
  if (static_cast<std::size_t>(node) >= nodes_.size() ||
      static_cast<std::size_t>(dependency) >= nodes_.size()) {
    return false;
  }
  if (node == dependency) {
    return false;
  }

  std::vector<NodeId>& dependencies = nodes_[node].dependencies;
  if (std::find(dependencies.begin(), dependencies.end(), dependency) != dependencies.end()) {
    return false;
  }
  dependencies.push_back(dependency);
  return true;
}

bool TaskGraph::validate() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return validate_locked();
}

bool TaskGraph::validate_locked() const {
  const std::size_t count = nodes_.size();
  std::vector<std::uint32_t> indegree(count, 0);
  std::vector<std::vector<NodeId>> dependents(count);

  for (std::size_t i = 0; i < count; ++i) {
    std::vector<NodeId> dependencies = nodes_[i].dependencies;
    std::sort(dependencies.begin(), dependencies.end());
    if (std::adjacent_find(dependencies.begin(), dependencies.end()) != dependencies.end()) {
      return false;
    }
    for (NodeId dependency : dependencies) {
      if (static_cast<std::size_t>(dependency) >= count) {
        return false;
      }
      if (static_cast<std::size_t>(dependency) == i) {
        return false;
      }
      dependents[static_cast<std::size_t>(dependency)].push_back(static_cast<NodeId>(i));
    }
    indegree[i] = static_cast<std::uint32_t>(dependencies.size());
  }

  // Kahn's algorithm: if a topological order covers every node there is no
  // cycle. The stack reuses the indegree vector's order, which is irrelevant
  // for correctness.
  std::vector<NodeId> ready;
  ready.reserve(count);
  for (std::size_t i = 0; i < count; ++i) {
    if (indegree[i] == 0) {
      ready.push_back(static_cast<NodeId>(i));
    }
  }

  std::size_t visited = 0;
  while (!ready.empty()) {
    const NodeId id = ready.back();
    ready.pop_back();
    ++visited;
    for (NodeId dependent : dependents[static_cast<std::size_t>(id)]) {
      if (indegree[dependent] > 0) {
        --indegree[dependent];
      }
      if (indegree[dependent] == 0) {
        ready.push_back(dependent);
      }
    }
  }
  return visited == count;
}

bool TaskGraph::run(TaskPool& pool) {
  std::vector<Node*> ready;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (busy_ || nodes_.empty()) {
      return false;
    }
    if (!validate_locked()) {
      return false;
    }

    unfinished_ = nodes_.size();
    active_pool_ = &pool;
    busy_ = true;

    for (Node& node : nodes_) {
      node.dependents.clear();
      node.remaining = static_cast<std::uint32_t>(node.dependencies.size());
    }
    for (std::size_t i = 0; i < nodes_.size(); ++i) {
      for (NodeId dependency : nodes_[i].dependencies) {
        nodes_[static_cast<std::size_t>(dependency)].dependents.push_back(static_cast<NodeId>(i));
      }
    }
    for (Node& node : nodes_) {
      if (node.remaining == 0) {
        ready.push_back(&node);
      }
    }
  }

  // Node pointers stay valid: add()/depends_on()/clear() are no-ops while
  // busy_, so nodes_ cannot reallocate during the run.
  for (Node* node : ready) {
    pool.submit(&TaskGraph::node_entry, node, node->prio);
  }
  return true;
}

void TaskGraph::wait() {
  std::unique_lock<std::mutex> lock(mutex_);
  completed_cv_.wait(lock, [this] { return unfinished_ == 0; });
}

std::size_t TaskGraph::size() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return nodes_.size();
}

void TaskGraph::clear() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (busy_) {
    return;
  }
  nodes_.clear();
  active_pool_ = nullptr;
  unfinished_ = 0;
}

void TaskGraph::node_entry(void* context) {
  Node* node = static_cast<Node*>(context);
  if (node->fn) {
    node->fn(node->context);
  }
  node->graph->complete_node(*node);
}

void TaskGraph::complete_node(Node& node) {
  TaskPool* pool = nullptr;
  std::vector<Node*> ready;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (unfinished_ > 0) {
      --unfinished_;
    }
    for (NodeId dependent : node.dependents) {
      Node& next = nodes_[static_cast<std::size_t>(dependent)];
      if (next.remaining > 0) {
        --next.remaining;
      }
      if (next.remaining == 0) {
        ready.push_back(&next);
      }
    }
    if (!ready.empty()) {
      pool = active_pool_;
    }
    if (unfinished_ == 0) {
      busy_ = false;
      active_pool_ = nullptr;
      completed_cv_.notify_all();
    }
  }

  if (pool) {
    for (Node* next : ready) {
      pool->submit(&TaskGraph::node_entry, next, next->prio);
    }
  }
}

} // namespace nd
