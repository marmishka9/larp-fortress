#include "contracts/core.hpp"

#include <array>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

namespace nd {
namespace {

// Contract TaskPool has no explicit constructor/init() (the default one is
// `= default`), so the worker set is created lazily on the first submit().
// This mutex serialises every read and write of the public `impl` pointer:
// without it two threads submitting to a fresh pool would race on `impl`
// (TSan would flag it). It is only held for the pointer lookup, never while a
// task runs.
std::mutex& pool_registry_mutex() {
  static std::mutex mutex;
  return mutex;
}

// Non-null context handed to TaskFn when the caller does not provide one.
// contracts/core.hpp promises that `context` is never null when invoked.
std::uint8_t g_dummy_context = 0;

unsigned worker_count() {
  const unsigned hardware = std::thread::hardware_concurrency();
  const unsigned count = hardware == 0 ? 1u : hardware;
  // Cap the default fan-out: more workers than this only adds contention for
  // the simulation workloads this pool is built for.
  return count > 32u ? 32u : count;
}

std::size_t priority_index(TaskPriority priority) noexcept {
  const auto raw = static_cast<std::size_t>(priority);
  return raw < 3u ? raw : static_cast<std::size_t>(TaskPriority::Normal);
}

} // namespace

// Worker queues live behind the contract's opaque handle. One FIFO per
// TaskPriority; workers always drain High before Normal before Low.
struct TaskPool::Impl {
  struct Job {
    TaskFn fn = nullptr;
    void* context = nullptr;
  };

  explicit Impl(unsigned workers) {
    workers_.reserve(workers);
    for (unsigned i = 0; i < workers; ++i) {
      workers_.emplace_back([this] { worker_loop(); });
    }
  }

  ~Impl() {
    shutdown();
  }

  Impl(const Impl&) = delete;
  Impl& operator=(const Impl&) = delete;

  void submit(TaskFn fn, void* context, TaskPriority priority) {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      queues_[priority_index(priority)].push_back(Job{fn, context});
      ++pending_;
    }
    work_cv_.notify_one();
  }

  void wait_all() {
    std::unique_lock<std::mutex> lock(mutex_);
    done_cv_.wait(lock, [this] { return pending_ == 0; });
  }

private:
  // Stop new work from being scheduled, let workers drain whatever is already
  // queued (a submitted task is never silently dropped) and join every thread.
  void shutdown() {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      stopping_ = true;
    }
    work_cv_.notify_all();
    for (std::thread& worker : workers_) {
      if (worker.joinable()) {
        worker.join();
      }
    }
    workers_.clear();
  }

  bool has_work() const noexcept {
    for (const std::deque<Job>& queue : queues_) {
      if (!queue.empty()) {
        return true;
      }
    }
    return false;
  }

  Job take_job() noexcept {
    for (std::deque<Job>& queue : queues_) {
      if (!queue.empty()) {
        Job job = queue.front();
        queue.pop_front();
        return job;
      }
    }
    return Job{};
  }

  void worker_loop() {
    for (;;) {
      Job job;
      {
        std::unique_lock<std::mutex> lock(mutex_);
        work_cv_.wait(lock, [this] { return stopping_ || has_work(); });
        if (!has_work()) {
          // stopping_ is set and every queue is drained.
          return;
        }
        job = take_job();
      }

      // TaskFn must not throw; nothing here catches exceptions on purpose.
      if (job.fn) {
        job.fn(job.context);
      }

      {
        std::lock_guard<std::mutex> lock(mutex_);
        if (pending_ > 0) {
          --pending_;
        }
        if (pending_ == 0) {
          done_cv_.notify_all();
        }
      }
    }
  }

  std::mutex mutex_;
  std::condition_variable work_cv_;
  std::condition_variable done_cv_;
  std::array<std::deque<Job>, 3> queues_;
  std::vector<std::thread> workers_;
  std::size_t pending_ = 0;
  bool stopping_ = false;
};

TaskPool::TaskPool(unsigned requested_workers) {
  unsigned count = requested_workers == 0 ? worker_count() : requested_workers;
  if (count == 0) {
    count = 1;
  }
  if (count > 64) {
    count = 64;
  }
  impl = new Impl(count);
}

TaskPool::~TaskPool() {
  Impl* pool = nullptr;
  {
    std::lock_guard<std::mutex> lock(pool_registry_mutex());
    pool = impl;
    impl = nullptr;
  }
  delete pool;
}

TaskPool::TaskPool(TaskPool&& other) noexcept {
  std::lock_guard<std::mutex> lock(pool_registry_mutex());
  impl = other.impl;
  other.impl = nullptr;
}

TaskPool& TaskPool::operator=(TaskPool&& other) noexcept {
  if (this == &other) {
    return *this;
  }

  Impl* previous = nullptr;
  {
    std::lock_guard<std::mutex> lock(pool_registry_mutex());
    previous = impl;
    impl = other.impl;
    other.impl = nullptr;
  }
  delete previous;
  return *this;
}

void TaskPool::submit(TaskFn fn, TaskPriority prio) {
  submit(fn, &g_dummy_context, prio);
}

void TaskPool::submit(TaskFn fn, void* context, TaskPriority prio) {
  if (!fn) {
    return;
  }
  if (!context) {
    context = &g_dummy_context;
  }

  Impl* pool = nullptr;
  {
    std::lock_guard<std::mutex> lock(pool_registry_mutex());
    if (!impl) {
      impl = new Impl(worker_count());
    }
    pool = impl;
  }
  pool->submit(fn, context, prio);
}

void TaskPool::wait_all() {
  Impl* pool = nullptr;
  {
    std::lock_guard<std::mutex> lock(pool_registry_mutex());
    pool = impl;
  }
  if (pool) {
    pool->wait_all();
  }
}

} // namespace nd
