#include "contracts/core.hpp"

namespace nd {

// T0.9 stub, переписан под контракт v0.1. Пул потоков появится в M1-TASKS-01.
struct TaskPool::Impl {};

TaskPool::~TaskPool() {
  delete impl;
}

TaskPool::TaskPool(TaskPool&& other) noexcept : impl(other.impl) {
  other.impl = nullptr;
}

TaskPool& TaskPool::operator=(TaskPool&& other) noexcept {
  if (this != &other) {
    delete impl;
    impl = other.impl;
    other.impl = nullptr;
  }
  return *this;
}

void TaskPool::submit(TaskFn fn, TaskPriority prio) {
  (void)fn;
  (void)prio;
}

void TaskPool::submit(TaskFn fn, void* context, TaskPriority prio) {
  (void)fn;
  (void)context;
  (void)prio;
}

void TaskPool::wait_all() {}

} // namespace nd
