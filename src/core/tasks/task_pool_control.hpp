#pragma once

// ---------------------------------------------------------------------------
// src/core/tasks/task_pool_control.hpp — внутренние операции над TaskPool.
//
// Контракт include/contracts/core.hpp намеренно не содержит отмены: сигнатуры
// TaskPool заморожены (M1-TASKS-02: «work-stealing, приоритеты и отмена без
// изменения сигнатур»). Поэтому отмена живёт во внутреннем заголовке зоны и
// используется тестами/планировщиком, которому нужен сброс очереди между
// тиками. Публичный API TaskPool не меняется.
//
// Семантика отмены:
//   * отменяются только задачи, которые ещё лежат в очередях и не были
//     захвачены воркером; уже выполняющиеся задачи доводятся до конца;
//   * каждая задача либо выполняется ровно один раз, либо отменяется ровно
//     один раз — двойного выполнения/учёта нет;
//   * cancel_pending() безопасен в любой момент, в том числе во время
//     work_all()/wait_all() из другого потока: счётчик pending уменьшается
//     под тем же мьютексом, что и у воркеров.
//
// Зона: src/core/tasks/** (M1-TASKS-02).
// ---------------------------------------------------------------------------

#include <cstddef>

#include "contracts/core.hpp"

namespace nd {
namespace tasks_detail {

// Drops every queued-but-not-yet-started task of `pool` and returns how many
// were dropped. Running tasks are unaffected and complete normally. Tasks
// submitted afterwards run normally. Safe on a default-constructed pool
// (nothing is queued yet); returns 0.
std::size_t cancel_pending(TaskPool& pool);

// Number of submitted tasks that have not completed yet (queued + running).
// Returns 0 for a default-constructed pool.
std::size_t pending(const TaskPool& pool);

} // namespace tasks_detail
} // namespace nd
