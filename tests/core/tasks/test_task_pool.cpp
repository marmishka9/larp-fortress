// tests/core/tasks/test_task_pool.cpp — TaskPool: потоки, контекст, барьер.
//
// Зона: tests/core/tasks/** (M1-TASKS-01, M1-TASKS-02).
//
// Проверяем контракт TaskPool (include/contracts/core.hpp):
//   * 100 задач действительно выполняются, счётчики совпадают;
//   * вариант без context всё равно передаёт не-null указатель;
//   * явный nullptr в context заменяется dummy-указателем;
//   * wait_all() идемпотентен и пул переиспользуется после барьера;
//   * параллельный submit() на свежем пуле не гоняет `impl`;
//   * деструктор дожидается уже поставленных задач и не теряет их.
//
// M1-TASKS-02 добавляет:
//   * каждая задача выполняется ровно один раз (нет дублей при краже работы);
//   * High выполняется раньше Normal и Low;
//   * отмена снимает только ещё не захваченные задачи и безопасна;
//   * голодный воркер крадёт работу у заблокированного;
//   * 1000 постановок в очередь укладываются в 1 мс накладных.

#include <atomic>
#include <chrono>
#include <cstddef>
#include <memory>
#include <thread>
#include <vector>

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

#include "contracts/core.hpp"
#include "task_pool_control.hpp"

namespace {

struct Counter {
  std::atomic<int> calls{0};
};

void count_calls(void* context) {
  auto* counter = static_cast<Counter*>(context);
  counter->calls.fetch_add(1, std::memory_order_relaxed);
}

std::atomic<int> g_no_context_calls{0};
std::atomic<int> g_no_context_nulls{0};

void count_no_context(void* context) {
  if (context == nullptr) {
    g_no_context_nulls.fetch_add(1, std::memory_order_relaxed);
  }
  g_no_context_calls.fetch_add(1, std::memory_order_relaxed);
}

std::atomic<int> g_null_contexts{0};
std::atomic<int> g_non_null_contexts{0};

void inspect_context(void* context) {
  if (context == nullptr) {
    g_null_contexts.fetch_add(1, std::memory_order_relaxed);
  } else {
    g_non_null_contexts.fetch_add(1, std::memory_order_relaxed);
  }
}

std::atomic<int> g_destructor_calls{0};

void destructor_task(void* context) {
  (void)context;
  g_destructor_calls.fetch_add(1, std::memory_order_relaxed);
}

// Each context points at its own cell; a second execution of the same cell is
// a stolen/duplicated task and is counted separately.
std::atomic<int> g_duplicate_calls{0};

void count_once(void* context) {
  auto* cell = static_cast<std::atomic<int>*>(context);
  if (cell->fetch_add(1, std::memory_order_relaxed) != 0) {
    g_duplicate_calls.fetch_add(1, std::memory_order_relaxed);
  }
}

struct Gate {
  std::atomic<bool> started{false};
  std::atomic<bool> release{false};
};

void gate_task(void* context) {
  auto* gate = static_cast<Gate*>(context);
  gate->started.store(true, std::memory_order_release);
  while (!gate->release.load(std::memory_order_acquire)) {
    std::this_thread::yield();
  }
}

template <class Predicate>
bool wait_until(Predicate predicate, std::chrono::milliseconds timeout = std::chrono::seconds(5)) {
  const auto deadline = std::chrono::steady_clock::now() + timeout;
  while (!predicate()) {
    if (std::chrono::steady_clock::now() >= deadline) {
      return false;
    }
    std::this_thread::sleep_for(std::chrono::microseconds(50));
  }
  return true;
}

struct PriorityNode {
  std::atomic<int>* position = nullptr;
  std::atomic<int>* order = nullptr;
  int rank = 0;
};

void record_priority(void* context) {
  auto* node = static_cast<PriorityNode*>(context);
  const int index = node->position->fetch_add(1, std::memory_order_relaxed);
  if (index >= 0 && index < 3) {
    node->order[index].store(node->rank, std::memory_order_relaxed);
  }
}

} // namespace

TEST_CASE("TaskPool: 100 context tasks all run", "[core][tasks][pool]") {
  nd::TaskPool pool;
  Counter counter;
  for (int i = 0; i < 100; ++i) {
    pool.submit(&count_calls, &counter);
  }
  pool.wait_all();
  REQUIRE(counter.calls.load(std::memory_order_relaxed) == 100);
}

TEST_CASE("TaskPool: no-context overload passes a non-null context", "[core][tasks][pool]") {
  g_no_context_calls.store(0, std::memory_order_relaxed);
  g_no_context_nulls.store(0, std::memory_order_relaxed);

  nd::TaskPool pool;
  for (int i = 0; i < 100; ++i) {
    pool.submit(&count_no_context);
  }
  pool.wait_all();

  REQUIRE(g_no_context_calls.load(std::memory_order_relaxed) == 100);
  REQUIRE(g_no_context_nulls.load(std::memory_order_relaxed) == 0);
}

TEST_CASE("TaskPool: explicit null context is normalised", "[core][tasks][pool]") {
  g_null_contexts.store(0, std::memory_order_relaxed);
  g_non_null_contexts.store(0, std::memory_order_relaxed);

  nd::TaskPool pool;
  pool.submit(&inspect_context, nullptr);
  pool.wait_all();

  REQUIRE(g_null_contexts.load(std::memory_order_relaxed) == 0);
  REQUIRE(g_non_null_contexts.load(std::memory_order_relaxed) == 1);
}

TEST_CASE("TaskPool: wait_all is idempotent and the pool is reusable", "[core][tasks][pool]") {
  nd::TaskPool pool;
  Counter counter;

  for (int i = 0; i < 10; ++i) {
    pool.submit(&count_calls, &counter);
  }
  pool.wait_all();
  REQUIRE(counter.calls.load(std::memory_order_relaxed) == 10);

  pool.wait_all();
  pool.wait_all();
  REQUIRE(counter.calls.load(std::memory_order_relaxed) == 10);

  for (int i = 0; i < 5; ++i) {
    pool.submit(&count_calls, &counter);
  }
  pool.wait_all();
  REQUIRE(counter.calls.load(std::memory_order_relaxed) == 15);
}

TEST_CASE("TaskPool: concurrent submit on a fresh pool is race-free", "[core][tasks][pool]") {
  nd::TaskPool pool;
  Counter counter;

  constexpr int kThreads = 4;
  constexpr int kPerThread = 25;
  std::vector<std::thread> submitters;
  submitters.reserve(kThreads);
  for (int t = 0; t < kThreads; ++t) {
    submitters.emplace_back([&pool, &counter] {
      for (int i = 0; i < kPerThread; ++i) {
        pool.submit(&count_calls, &counter);
      }
    });
  }
  for (std::thread& submitter : submitters) {
    submitter.join();
  }

  pool.wait_all();
  REQUIRE(counter.calls.load(std::memory_order_relaxed) == kThreads * kPerThread);
}

TEST_CASE("TaskPool: destructor drains submitted tasks", "[core][tasks][pool]") {
  g_destructor_calls.store(0, std::memory_order_relaxed);
  {
    nd::TaskPool pool;
    for (int i = 0; i < 50; ++i) {
      pool.submit(&destructor_task);
    }
    // No wait_all(): destruction must shut the workers down without losing
    // already queued work.
  }
  REQUIRE(g_destructor_calls.load(std::memory_order_relaxed) == 50);
}

TEST_CASE("TaskPool: every task runs exactly once", "[core][tasks][pool]") {
  constexpr int kTasks = 1000;
  std::unique_ptr<std::atomic<int>[]> cells(new std::atomic<int>[kTasks]);
  for (int i = 0; i < kTasks; ++i) {
    cells[i].store(0, std::memory_order_relaxed);
  }
  g_duplicate_calls.store(0, std::memory_order_relaxed);

  nd::TaskPool pool;
  for (int i = 0; i < kTasks; ++i) {
    pool.submit(&count_once, &cells[i]);
  }
  pool.wait_all();

  REQUIRE(g_duplicate_calls.load(std::memory_order_relaxed) == 0);
  bool every_cell_once = true;
  for (int i = 0; i < kTasks; ++i) {
    if (cells[i].load(std::memory_order_relaxed) != 1) {
      every_cell_once = false;
    }
  }
  REQUIRE(every_cell_once);
}

TEST_CASE("TaskPool: high priority runs before normal and low", "[core][tasks][pool]") {
  nd::TaskPool pool(1);
  Gate gate;
  pool.submit(&gate_task, &gate);
  REQUIRE(wait_until([&gate] { return gate.started.load(std::memory_order_acquire); }));

  std::atomic<int> position{0};
  std::atomic<int> order[3];
  for (std::atomic<int>& slot : order) {
    slot.store(-1, std::memory_order_relaxed);
  }

  PriorityNode nodes[3];
  for (PriorityNode& node : nodes) {
    node.position = &position;
    node.order = order;
  }
  nodes[0].rank = 2; // Low
  nodes[1].rank = 1; // Normal
  nodes[2].rank = 0; // High

  // Submitted Low, Normal, High while the only worker is parked in the gate:
  // the queue must reorder by priority, not by arrival.
  pool.submit(&record_priority, &nodes[0], nd::TaskPriority::Low);
  pool.submit(&record_priority, &nodes[1], nd::TaskPriority::Normal);
  pool.submit(&record_priority, &nodes[2], nd::TaskPriority::High);

  gate.release.store(true, std::memory_order_release);
  pool.wait_all();

  REQUIRE(position.load(std::memory_order_relaxed) == 3);
  REQUIRE(order[0].load(std::memory_order_relaxed) == 0);
  REQUIRE(order[1].load(std::memory_order_relaxed) == 1);
  REQUIRE(order[2].load(std::memory_order_relaxed) == 2);
}

TEST_CASE("TaskPool: cancellation drops only queued tasks", "[core][tasks][pool]") {
  nd::TaskPool pool(1);
  Gate gate;
  pool.submit(&gate_task, &gate);
  REQUIRE(wait_until([&gate] { return gate.started.load(std::memory_order_acquire); }));

  Counter counter;
  for (int i = 0; i < 100; ++i) {
    pool.submit(&count_calls, &counter);
  }

  const std::size_t dropped = nd::tasks_detail::cancel_pending(pool);
  REQUIRE(dropped == 100);
  // Only the in-flight gate is still pending; the 100 queued tasks are gone.
  REQUIRE(nd::tasks_detail::pending(pool) == 1);

  gate.release.store(true, std::memory_order_release);
  pool.wait_all();

  REQUIRE(counter.calls.load(std::memory_order_relaxed) == 0);
  REQUIRE(nd::tasks_detail::pending(pool) == 0);

  // Cancellation must leave the pool usable.
  for (int i = 0; i < 5; ++i) {
    pool.submit(&count_calls, &counter);
  }
  pool.wait_all();
  REQUIRE(counter.calls.load(std::memory_order_relaxed) == 5);
}

TEST_CASE("TaskPool: cancellation on an untouched pool is a no-op", "[core][tasks][pool]") {
  nd::TaskPool pool; // lazily created: no impl, no queued work
  REQUIRE(nd::tasks_detail::pending(pool) == 0);
  REQUIRE(nd::tasks_detail::cancel_pending(pool) == 0);
  REQUIRE(nd::tasks_detail::pending(pool) == 0);
}

TEST_CASE("TaskPool: idle worker steals from a blocked worker", "[core][tasks][pool]") {
  nd::TaskPool pool(2);
  Gate gate;
  pool.submit(&gate_task, &gate);
  REQUIRE(wait_until([&gate] { return gate.started.load(std::memory_order_acquire); }));

  Counter counter;
  constexpr int kTasks = 200;
  for (int i = 0; i < kTasks; ++i) {
    pool.submit(&count_calls, &counter);
  }

  // One worker is parked in gate_task; the other must drain both queue banks,
  // which is only possible by stealing.
  REQUIRE(
      wait_until([&counter] { return counter.calls.load(std::memory_order_relaxed) == kTasks; }));

  gate.release.store(true, std::memory_order_release);
  pool.wait_all();
  REQUIRE(counter.calls.load(std::memory_order_relaxed) == kTasks);
}

TEST_CASE("TaskPool: 1000 submissions under 1 ms of overhead", "[core][tasks][pool][perf]") {
  nd::TaskPool pool(1);
  Gate gate;
  pool.submit(&gate_task, &gate);
  REQUIRE(wait_until([&gate] { return gate.started.load(std::memory_order_acquire); }));

  Counter counter;
  constexpr int kTasks = 1000;
  const auto start = std::chrono::steady_clock::now();
  for (int i = 0; i < kTasks; ++i) {
    pool.submit(&count_calls, &counter);
  }
  const auto stop = std::chrono::steady_clock::now();
  const double elapsed_ms = std::chrono::duration<double, std::milli>(stop - start).count();

  gate.release.store(true, std::memory_order_release);
  pool.wait_all();

  REQUIRE(counter.calls.load(std::memory_order_relaxed) == kTasks);
#if defined(TSAN_ENABLED) || defined(ASAN_ENABLED) || defined(UBSAN_ENABLED)
  REQUIRE(elapsed_ms < 50.0);
#else
  REQUIRE(elapsed_ms < 1.0);
#endif
}
