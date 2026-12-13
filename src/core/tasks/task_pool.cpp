#include "contracts/core.hpp"

#include <array>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

#include "task_pool_control.hpp"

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

constexpr std::size_t kPriorityCount = 3u;
constexpr unsigned kNoSlot = 0xFFFFFFFFu;

std::size_t priority_index(TaskPriority priority) noexcept {
  const auto raw = static_cast<std::size_t>(priority);
  return raw < kPriorityCount ? raw : static_cast<std::size_t>(TaskPriority::Normal);
}

// Which pool/slot the calling thread owns, if it is one of that pool's
// workers. A worker pushes nested work into its own bank (locality); any other
// thread round-robins submissions so idle workers can steal from busy banks.
thread_local const void* tls_owner = nullptr;
thread_local unsigned tls_slot = kNoSlot;

} // namespace

// Worker queues live behind the contract's opaque handle. Each worker owns a
// bank of per-priority FIFOs; when it runs dry it steals from the other banks.
// Within a bank, High drains before Normal before Low; across the pool a
// worker always prefers the highest priority available before stealing.
struct TaskPool::Impl {
  struct Job {
    TaskFn fn = nullptr;
    void* context = nullptr;
  };

  struct Slot {
    std::array<std::deque<Job>, kPriorityCount> queues;
  };

  explicit Impl(unsigned workers) : slots_(workers) {
    workers_.reserve(workers);
    for (unsigned i = 0; i < workers; ++i) {
      workers_.emplace_back([this, i] { worker_loop(i); });
    }
  }

  ~Impl() {
    shutdown();
  }

  Impl(const Impl&) = delete;
  Impl& operator=(const Impl&) = delete;

  void submit(TaskFn fn, void* context, TaskPriority priority) {
    const std::size_t prio = priority_index(priority);
    {
      std::lock_guard<std::mutex> lock(mutex_);

      unsigned slot = tls_owner == this ? tls_slot : kNoSlot;
      if (slot >= slots_.size()) {
        // Keep the bank sizes even; `next_slot_` is only touched under mutex_.
        slot = slots_.empty() ? 0u : static_cast<unsigned>(next_slot_++ % slots_.size());
      }
      slots_[slot].queues[prio].push_back(Job{fn, context});
      ++pending_;
    }
    // One wake per submission: a woken worker that finds more work keeps
    // draining without sleeping, so no wake-up is lost.
    work_cv_.notify_one();
  }

  void wait_all() {
    std::unique_lock<std::mutex> lock(mutex_);
    done_cv_.wait(lock, [this] { return pending_ == 0; });
  }

  // Drops queued-but-not-yet-claimed jobs. Jobs already taken by a worker are
  // in flight and are not touched (they decrement pending_ on completion), so
  // every submission is accounted exactly once.
  std::size_t cancel_pending() {
    std::size_t dropped = 0;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      for (Slot& slot : slots_) {
        for (std::deque<Job>& queue : slot.queues) {
          dropped += queue.size();
          queue.clear();
        }
      }
      if (dropped > pending_) {
        dropped = pending_; // defensive: never underflow the counter
      }
      pending_ -= dropped;
      if (pending_ == 0) {
        done_cv_.notify_all();
      }
    }
    return dropped;
  }

  std::size_t pending() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return pending_;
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
    for (const Slot& slot : slots_) {
      for (const std::deque<Job>& queue : slot.queues) {
        if (!queue.empty()) {
          return true;
        }
      }
    }
    return false;
  }

  // Highest priority first across all banks, own bank before stealing. The
  // caller holds mutex_. Returns false when everything is empty.
  bool take_job(unsigned self, Job& out) noexcept {
    const std::size_t count = slots_.size();
    const bool owns_slot = self < count;
    for (std::size_t prio = 0; prio < kPriorityCount; ++prio) {
      if (owns_slot && !slots_[self].queues[prio].empty()) {
        out = slots_[self].queues[prio].front();
        slots_[self].queues[prio].pop_front();
        return true;
      }
      if (count == 0) {
        continue;
      }
      const std::size_t start = owns_slot ? self : 0u;
      for (std::size_t k = 0; k < count; ++k) {
        const std::size_t index = (start + k) % count;
        std::deque<Job>& queue = slots_[index].queues[prio];
        if (!queue.empty()) {
          out = queue.front();
          queue.pop_front();
          return true;
        }
      }
    }
    return false;
  }

  void complete_one() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (pending_ > 0) {
      --pending_;
    }
    if (pending_ == 0) {
      done_cv_.notify_all();
    }
  }

  void worker_loop(unsigned index) {
    tls_owner = this;
    tls_slot = index;
    for (;;) {
      Job job;
      {
        std::unique_lock<std::mutex> lock(mutex_);
        work_cv_.wait(lock, [this] { return stopping_ || has_work(); });
        if (!has_work()) {
          // stopping_ is set and every queue is drained.
          return;
        }
        if (!take_job(index, job)) {
          return;
        }
      }

      // TaskFn must not throw; nothing here catches exceptions on purpose.
      if (job.fn) {
        job.fn(job.context);
      }
      complete_one();
    }
  }

  mutable std::mutex mutex_;
  std::condition_variable work_cv_;
  std::condition_variable done_cv_;
  std::vector<Slot> slots_;
  std::vector<std::thread> workers_;
  std::size_t pending_ = 0;
  std::size_t next_slot_ = 0;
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

namespace tasks_detail {

std::size_t cancel_pending(TaskPool& pool) {
  TaskPool::Impl* impl = nullptr;
  {
    std::lock_guard<std::mutex> lock(pool_registry_mutex());
    impl = pool.impl;
  }
  return impl != nullptr ? impl->cancel_pending() : 0;
}

std::size_t pending(const TaskPool& pool) {
  TaskPool::Impl* impl = nullptr;
  {
    std::lock_guard<std::mutex> lock(pool_registry_mutex());
    impl = pool.impl;
  }
  return impl != nullptr ? impl->pending() : 0;
}

} // namespace tasks_detail

} // namespace nd
