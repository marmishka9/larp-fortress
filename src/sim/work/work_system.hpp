#pragma once

// ---------------------------------------------------------------------------
// src/sim/work/work_system.hpp — работы, назначения и прогресс (M4-WORK-01).
//
// Зона: src/sim/work/**. Контракт: include/contracts/sim.hpp (JobBoard/Job).
//
// WorkSystem — единственный владелец очереди назначений поверх JobBoard:
//   * add_dig/add_chop/add_build/add_remove создают Job и запись Designation;
//   * tick() раздаёт открытые работы свободным жителям, двигает их по тайлам
//     (по одному тайлу за вызов, без телепортации), копит прогресс и
//     применяет результат (пустой тайл / стена/пол/дверь / снос);
//   * cancel() снимает работу и возвращает материалы постройки;
//   * успешное завершение кладёт WorkCompletion (kind/target/material/item,
//     снятые до изменения тайла) в ограниченную FIFO-очередь;
//   * материальная цена Build живёт в ConstructionSystem (borrowed pointer).
//
// M46-WORK-01:
//   * одна работа на пару (kind, target): повторный add_* возвращает JobId уже
//     существующего назначения (не молчаливый 0), поиск дубликата — O(1) через
//     индекс (kind, target) -> JobId;
//   * set_priority() меняет приоритет уже созданной работы (1..5, зажимается);
//   * stuck-timeout: рабочий, который не смог сдвинуться set_stuck_timeout()
//     тиков, отпускает работу; назначение уходит в Blocked/Unreachable и
//     возвращается в очередь по backoff-таймеру (kUnreachableRetryTicks),
//     чтобы прокопанный проход был подхвачен без ручного retry();
//   * cancel() освобождает исполнителя за O(1), не сканируя всех рабочих.
//
// Farm — не Job (M27-INT-01): грядки обрабатывает src/sim/food, а не эта
// система; JobKind::Farm в контракте остаётся зарезервированным.
//
// Почему прогресс не в Job::work_done: контракт отдаёт только `const Job*` и
// не имеет сеттера. Прогресс хранится в Designation, а завершение вызывает
// JobBoard::complete(). См. contract_request в отчёте задачи.
//
// Владение: WorkSystem владеет Designation/WorkerState (через Impl).
// World, JobBoard и ConstructionSystem заимствуются и должны жить дольше.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>

#include "contracts/core.hpp"
#include "contracts/sim.hpp"
#include "contracts/world.hpp"
#include "work_types.hpp"

namespace nd {
namespace work {

class ConstructionSystem;

class WorkSystem {
public:
  WorkSystem(World& world, JobBoard& board);
  ~WorkSystem();

  WorkSystem(const WorkSystem&) = delete;
  WorkSystem& operator=(const WorkSystem&) = delete;
  WorkSystem(WorkSystem&& other) noexcept;
  WorkSystem& operator=(WorkSystem&& other) noexcept;

  // Материальная цена Build/сноса. nullptr — постройка бесплатна, а Remove
  // просто очищает тайл (материалы не возвращаются).
  void set_construction(ConstructionSystem* construction) noexcept;
  ConstructionSystem* construction() const noexcept;

  // Ставит назначение в очередь. Возвращает JobId существующего назначения,
  // если работа на пару (kind, target) уже есть (повторная разметка не
  // создаёт дубль). 0 — команда не создана:
  //   * Dig/Chop/Remove по пустому тайлу — no-op;
  //   * Build по занятому тайлу — no-op;
  //   * вне границ мира или невалидный JobBoard — no-op.
  // work_total == 0 означает значение по умолчанию для вида работы.
  JobId add_dig(Vec3i target, std::uint8_t priority = 3, std::uint32_t work_total = 0);
  JobId add_chop(Vec3i target, std::uint8_t priority = 3, std::uint32_t work_total = 0);
  JobId add_build(Vec3i target, const BuildSpec& spec, std::uint8_t priority = 3,
                  std::uint32_t work_total = 0);
  JobId add_remove(Vec3i target, const BuildSpec& spec, std::uint8_t priority = 3,
                   std::uint32_t work_total = 0);

  // JobId назначения на паре (kind, target); 0 — такого назначения нет.
  JobId designation_at(DesignationKind kind, Vec3i target) const noexcept;

  // Снимает назначение. Если материалы постройки уже списаны — возвращает их.
  // false — назначение не найдено.
  bool cancel(JobId id);

  // Приоритет 1 (высший) .. 5 (низший), значения вне диапазона зажимаются.
  // false — назначение не найдено.
  bool set_priority(JobId id, std::uint8_t priority);

  // Возвращает Blocked-назначение в очередь немедленно (например, после того
  // как игрок открыл путь или привёз материалы). Материалы повторно не
  // списываются, если уже зарезервированы. false — не найдено, не Blocked,
  // работа уже снята с доски или материалы всё ещё недоступны.
  bool retry(JobId id);

  // Тиков без смещения к цели, после которых работа считается недостижимой.
  // 0 — проверка выключена (рабочий держит работу, как раньше).
  void set_stuck_timeout(std::uint32_t ticks) noexcept;
  std::uint32_t stuck_timeout() const noexcept;

  const Designation* designation(JobId id) const;
  std::size_t job_count() const noexcept;

  // Жители, доступные системе. add_worker для нового id; повторный — false.
  bool add_worker(EntityId id, Vec3i pos);
  bool remove_worker(EntityId id);
  const WorkerState* worker(EntityId id) const;
  std::size_t worker_count() const noexcept;

  // Явное назначение конкретной работы конкретному жителю (минуя tick()).
  bool assign(JobId id, EntityId who);

  // Один шаг системы: разблокировка Build, движение/прогресс, раздача работ.
  void tick();

  std::size_t completed_count() const noexcept;

  // Очередь завершений (FIFO). take_completion забирает самую старую запись и
  // возвращает false на пустой очереди. Очередь ограничена kMaxCompletions:
  // при переполнении самая старая запись вытесняется. Завершение содержит
  // material/item, снятые до изменения тайла.
  bool take_completion(WorkCompletion& out);
  std::size_t completion_count() const noexcept;

  // Предмет, который выдаёт рубка (в данных — item:wood_log). 0 — не выдавать.
  // WorkSystem не владеет реестром дефов, поэтому id задаёт вызывающий.
  void set_chop_item(DefId item) noexcept;
  DefId chop_item() const noexcept;

private:
  struct Impl;
  Impl* impl_ = nullptr;
};

} // namespace work
} // namespace nd
