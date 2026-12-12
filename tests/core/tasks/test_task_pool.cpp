// tests/core/tasks/test_task_pool.cpp — TaskPool: потоки, контекст, барьер.
//
// Зона: tests/core/tasks/** (M1-TASKS-01).
//
// Проверяем контракт TaskPool (include/contracts/core.hpp):
//   * 100 задач действительно выполняются, счётчики совпадают;
//   * вариант без context всё равно передаёт не-null указатель;
//   * явный nullptr в context заменяется dummy-указателем;
//   * wait_all() идемпотентен и пул переиспользуется после барьера;
//   * параллельный submit() на свежем пуле не гоняет `impl`;
//   * деструктор дожидается уже поставленных задач и не теряет их.

#include <atomic>
#include <thread>
#include <vector>

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

#include "contracts/core.hpp"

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
