#include "contracts/core.hpp"

namespace nd {

// --- TaskPool --------------------------------------------------------------
// TODO(tasks): пул потоков и приоритеты появятся в M1.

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
