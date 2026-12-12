// tests/core/tasks/test_task_graph.cpp — внутренний TaskGraph (DAG тика).
//
// Зона: tests/core/tasks/** (M1-TASKS-01).
//
// Проверяем:
//   * зависимости соблюдаются (цепочка и ромб);
//   * граф из 100 задач выполняется строго в топологическом порядке;
//   * пустой граф и цикл дают false, ничего не запуская;
//   * неверные/дублирующиеся/само-рёбра отклоняются depends_on().

#include <atomic>
#include <cstddef>
#include <vector>

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

#include "contracts/core.hpp"
#include "task_graph.hpp"

namespace {

std::atomic<int> g_noop_calls{0};

void noop(void* context) {
  (void)context;
  g_noop_calls.fetch_add(1, std::memory_order_relaxed);
}

struct ChainState {
  std::atomic<int> a{0};
  std::atomic<int> b{0};
  std::atomic<int> c{0};
  std::atomic<int> executed{0};
  std::atomic<int> violations{0};
};

void chain_a(void* context) {
  auto* state = static_cast<ChainState*>(context);
  state->a.store(1, std::memory_order_release);
  state->executed.fetch_add(1, std::memory_order_relaxed);
}

void chain_b(void* context) {
  auto* state = static_cast<ChainState*>(context);
  if (state->a.load(std::memory_order_acquire) == 0) {
    state->violations.fetch_add(1, std::memory_order_relaxed);
  }
  state->b.store(1, std::memory_order_release);
  state->executed.fetch_add(1, std::memory_order_relaxed);
}

void chain_c(void* context) {
  auto* state = static_cast<ChainState*>(context);
  if (state->b.load(std::memory_order_acquire) == 0) {
    state->violations.fetch_add(1, std::memory_order_relaxed);
  }
  state->c.store(1, std::memory_order_release);
  state->executed.fetch_add(1, std::memory_order_relaxed);
}

struct DiamondState {
  std::atomic<int> a{0};
  std::atomic<int> b{0};
  std::atomic<int> c{0};
  std::atomic<int> d{0};
  std::atomic<int> executed{0};
  std::atomic<int> violations{0};
};

void diamond_a(void* context) {
  auto* state = static_cast<DiamondState*>(context);
  state->a.store(1, std::memory_order_release);
  state->executed.fetch_add(1, std::memory_order_relaxed);
}

void diamond_b(void* context) {
  auto* state = static_cast<DiamondState*>(context);
  if (state->a.load(std::memory_order_acquire) == 0) {
    state->violations.fetch_add(1, std::memory_order_relaxed);
  }
  state->b.store(1, std::memory_order_release);
  state->executed.fetch_add(1, std::memory_order_relaxed);
}

void diamond_c(void* context) {
  auto* state = static_cast<DiamondState*>(context);
  if (state->a.load(std::memory_order_acquire) == 0) {
    state->violations.fetch_add(1, std::memory_order_relaxed);
  }
  state->c.store(1, std::memory_order_release);
  state->executed.fetch_add(1, std::memory_order_relaxed);
}

void diamond_d(void* context) {
  auto* state = static_cast<DiamondState*>(context);
  if (state->b.load(std::memory_order_acquire) == 0 ||
      state->c.load(std::memory_order_acquire) == 0) {
    state->violations.fetch_add(1, std::memory_order_relaxed);
  }
  state->d.store(1, std::memory_order_release);
  state->executed.fetch_add(1, std::memory_order_relaxed);
}

struct SequenceNode {
  std::atomic<int>* executed = nullptr;
  std::atomic<int>* violations = nullptr;
  int expected = 0;
};

void sequence_step(void* context) {
  auto* node = static_cast<SequenceNode*>(context);
  const int position = node->executed->fetch_add(1, std::memory_order_acq_rel);
  if (position != node->expected) {
    node->violations->fetch_add(1, std::memory_order_relaxed);
  }
}

} // namespace

TEST_CASE("TaskGraph: empty graph is rejected", "[core][tasks][graph]") {
  g_noop_calls.store(0, std::memory_order_relaxed);

  nd::TaskPool pool;
  nd::TaskGraph graph;

  REQUIRE(graph.size() == 0);
  REQUIRE(graph.validate());
  REQUIRE_FALSE(graph.run(pool));
  graph.wait(); // idempotent: nothing was scheduled
  pool.wait_all();

  REQUIRE(g_noop_calls.load(std::memory_order_relaxed) == 0);
}

TEST_CASE("TaskGraph: dependencies are respected", "[core][tasks][graph]") {
  nd::TaskPool pool;
  nd::TaskGraph graph;
  ChainState state;

  const nd::TaskGraph::NodeId a = graph.add(&chain_a, &state);
  const nd::TaskGraph::NodeId b = graph.add(&chain_b, &state);
  const nd::TaskGraph::NodeId c = graph.add(&chain_c, &state);
  REQUIRE(a != nd::TaskGraph::kInvalidNode);
  REQUIRE(graph.depends_on(b, a));
  REQUIRE(graph.depends_on(c, b));

  REQUIRE(graph.validate());
  REQUIRE(graph.run(pool));
  graph.wait();
  pool.wait_all();

  REQUIRE(state.executed.load(std::memory_order_relaxed) == 3);
  REQUIRE(state.violations.load(std::memory_order_relaxed) == 0);
  REQUIRE(state.c.load(std::memory_order_relaxed) == 1);
}

TEST_CASE("TaskGraph: 100-node chain runs in order", "[core][tasks][graph]") {
  nd::TaskPool pool;
  nd::TaskGraph graph;

  std::atomic<int> executed{0};
  std::atomic<int> violations{0};

  constexpr int kNodes = 100;
  std::vector<SequenceNode> nodes(static_cast<std::size_t>(kNodes));
  std::vector<nd::TaskGraph::NodeId> ids(static_cast<std::size_t>(kNodes));

  for (int i = 0; i < kNodes; ++i) {
    nodes[static_cast<std::size_t>(i)].executed = &executed;
    nodes[static_cast<std::size_t>(i)].violations = &violations;
    nodes[static_cast<std::size_t>(i)].expected = i;
    ids[static_cast<std::size_t>(i)] =
        graph.add(&sequence_step, &nodes[static_cast<std::size_t>(i)]);
    REQUIRE(ids[static_cast<std::size_t>(i)] != nd::TaskGraph::kInvalidNode);
  }
  for (int i = 1; i < kNodes; ++i) {
    REQUIRE(
        graph.depends_on(ids[static_cast<std::size_t>(i)], ids[static_cast<std::size_t>(i - 1)]));
  }

  REQUIRE(graph.validate());
  REQUIRE(graph.run(pool));
  graph.wait();
  pool.wait_all();

  REQUIRE(executed.load(std::memory_order_relaxed) == kNodes);
  REQUIRE(violations.load(std::memory_order_relaxed) == 0);
}

TEST_CASE("TaskGraph: diamond dependency waits for both parents", "[core][tasks][graph]") {
  nd::TaskPool pool;
  nd::TaskGraph graph;
  DiamondState state;

  const nd::TaskGraph::NodeId a = graph.add(&diamond_a, &state);
  const nd::TaskGraph::NodeId b = graph.add(&diamond_b, &state);
  const nd::TaskGraph::NodeId c = graph.add(&diamond_c, &state);
  const nd::TaskGraph::NodeId d = graph.add(&diamond_d, &state);

  REQUIRE(graph.depends_on(b, a));
  REQUIRE(graph.depends_on(c, a));
  REQUIRE(graph.depends_on(d, b));
  REQUIRE(graph.depends_on(d, c));

  REQUIRE(graph.run(pool));
  graph.wait();
  pool.wait_all();

  REQUIRE(state.executed.load(std::memory_order_relaxed) == 4);
  REQUIRE(state.violations.load(std::memory_order_relaxed) == 0);
  REQUIRE(state.d.load(std::memory_order_relaxed) == 1);
}

TEST_CASE("TaskGraph: cycle is rejected without running nodes", "[core][tasks][graph]") {
  g_noop_calls.store(0, std::memory_order_relaxed);

  nd::TaskPool pool;
  nd::TaskGraph graph;

  const nd::TaskGraph::NodeId a = graph.add(&noop);
  const nd::TaskGraph::NodeId b = graph.add(&noop);
  const nd::TaskGraph::NodeId c = graph.add(&noop);
  REQUIRE(graph.depends_on(a, c));
  REQUIRE(graph.depends_on(b, a));
  REQUIRE(graph.depends_on(c, b));

  REQUIRE_FALSE(graph.validate());
  REQUIRE_FALSE(graph.run(pool));
  graph.wait();
  pool.wait_all();

  REQUIRE(g_noop_calls.load(std::memory_order_relaxed) == 0);
}

TEST_CASE("TaskGraph: invalid edges are rejected", "[core][tasks][graph]") {
  nd::TaskGraph graph;

  const nd::TaskGraph::NodeId a = graph.add(&noop);
  const nd::TaskGraph::NodeId b = graph.add(&noop);
  REQUIRE(a != nd::TaskGraph::kInvalidNode);
  REQUIRE(b != nd::TaskGraph::kInvalidNode);

  REQUIRE_FALSE(graph.depends_on(a, a));
  REQUIRE_FALSE(graph.depends_on(a, 9999));
  REQUIRE_FALSE(graph.depends_on(9999, a));
  REQUIRE(graph.depends_on(b, a));
  REQUIRE_FALSE(graph.depends_on(b, a)); // duplicate
  REQUIRE(graph.validate());
}
