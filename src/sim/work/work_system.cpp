// src/sim/work/work_system.cpp — работы, назначения и стройка
// (M4-WORK-01, M46-WORK-01).
//
// Устройство:
//   * `designations` — плотный массив; удаление swap-remove последним. Порядок
//     не важен: JobId -> слот ищется через `detail::IdIndex` за O(1) в среднем,
//     а стабильный порядок для UI не требуется.
//   * `targets` — индекс `(kind, target) -> JobId` (detail::TargetIndex) для
//     O(1)-проверки дубликата на пути add_*: повторная разметка возвращает
//     существующий JobId. Значение — стабильный JobId, поэтому swap-remove
//     плотного массива индекс не ломает.
//   * `workers` — плотный массив жителей; один житель — одна работа.
//     EntityId -> слот ищется так же через `detail::IdIndex`.
//   * `detail::IdIndex` (id_index.hpp) — компактная хеш-таблица открытой
//     адресации (без std::unordered_map: docs/PERFORMANCE.md §4 запрещает
//     std-хеш в горячем пути). Индексы переживают swap-remove:
//     erase_designation/erase_worker переносят слот последнего элемента.
//   * `open_jobs` — переиспользуемый буфер JobBoard::query, чтобы не
//     аллоцировать каждый тик.
//   * Материалы Build списываются при постановке (или при разблокировке) и
//     возвращаются в cancel(); прогресс копится в Designation::work_done.
//
// M46-WORK-01 (улучшения зоны):
//   * одна работа на пару (kind, target) через O(1)-индекс: повторный add_*
//     возвращает JobId уже существующего назначения, дубликат не плодит
//     второе завершение и не портит статистику;
//   * `set_priority` — приоритет 1..5 меняется у уже созданной работы;
//   * `retry` — Blocked-назначение возвращается в очередь без пересоздания;
//   * stuck-timeout: рабочий, стоящий на месте `stuck_timeout` тиков,
//     отпускает работу (Blocked/Unreachable); назначение возвращается в
//     очередь по backoff-таймеру kUnreachableRetryTicks, чтобы прокопанный
//     проход подхватывался без ручного retry() и работа не была тупиком;
//   * `cancel` освобождает исполнителя за O(1) через Designation::assignee,
//     а не сканируя всех рабочих.
//
// Farm в эту систему не входит: по M27-INT-01 грядки — разметка/система
// src/sim/food, а не Job.

#include "work_system.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "construction.hpp"
#include "id_index.hpp"
#include "job_board.hpp"

namespace nd {
namespace work {

namespace {

constexpr std::size_t kNoIndex = static_cast<std::size_t>(-1);

static_assert(kMaxCompletions > 0, "completion ring buffer must have capacity");

} // namespace

struct WorkSystem::Impl {
  World* world = nullptr;
  JobBoard* board = nullptr;
  ConstructionSystem* construction = nullptr;
  std::vector<Designation> designations;
  std::vector<WorkerState> workers;
  detail::IdIndex designation_slots; // JobId -> индекс в designations
  detail::IdIndex worker_slots;      // EntityId (uint32) -> индекс в workers
  detail::TargetIndex target_slots;  // (kind, target) -> JobId
  std::vector<JobId> open_jobs;
  std::size_t completed = 0;
  DefId chop_item = kInvalidDef;
  std::uint32_t stuck_timeout = kDefaultStuckTicks;

  // Кольцевой буфер завершений: O(1) push/pop, старые вытесняются при
  // переполнении. Аллокаций в горячем пути нет.
  std::array<WorkCompletion, kMaxCompletions> completions{};
  std::size_t completion_head = 0;
  std::size_t completion_size = 0;

  void push_completion(const WorkCompletion& completion) noexcept {
    if (completion_size < kMaxCompletions) {
      completions[(completion_head + completion_size) % kMaxCompletions] = completion;
      ++completion_size;
      return;
    }
    completions[completion_head] = completion;
    completion_head = (completion_head + 1) % kMaxCompletions;
  }

  bool pop_completion(WorkCompletion& out) noexcept {
    if (completion_size == 0) {
      return false;
    }
    out = completions[completion_head];
    completion_head = (completion_head + 1) % kMaxCompletions;
    --completion_size;
    return true;
  }

  Designation* find(JobId id) noexcept {
    const std::size_t index = index_of(id);
    return index == kNoIndex ? nullptr : &designations[index];
  }

  const Designation* find(JobId id) const noexcept {
    const std::size_t index = index_of(id);
    return index == kNoIndex ? nullptr : &designations[index];
  }

  std::size_t index_of(JobId id) const noexcept {
    const std::uint32_t slot = designation_slots.find(id);
    return slot == detail::kNoSlot ? kNoIndex : static_cast<std::size_t>(slot);
  }

  std::size_t worker_index(EntityId id) const noexcept {
    const std::uint32_t slot = worker_slots.find(detail::worker_key(id));
    return slot == detail::kNoSlot ? kNoIndex : static_cast<std::size_t>(slot);
  }

  WorkerState* worker(EntityId id) noexcept {
    const std::size_t index = worker_index(id);
    return index == kNoIndex ? nullptr : &workers[index];
  }

  // swap-remove должен перенести слот последнего элемента в индекс удалённого,
  // иначе JobId/EntityId последнего указывал бы на stale позицию.
  void erase_designation(std::size_t index) noexcept {
    const std::size_t last = designations.size() - 1;
    target_slots.erase(designation_key(designations[index].kind, designations[index].target));
    designation_slots.erase(designations[index].job);
    if (index != last) {
      designations[index] = designations[last];
      designation_slots.update(designations[index].job, static_cast<std::uint32_t>(index));
    }
    designations.pop_back();
  }

  void erase_worker(std::size_t index) noexcept {
    const std::size_t last = workers.size() - 1;
    worker_slots.erase(detail::worker_key(workers[index].id));
    if (index != last) {
      workers[index] = workers[last];
      worker_slots.update(detail::worker_key(workers[index].id), static_cast<std::uint32_t>(index));
    }
    workers.pop_back();
  }

  // Идемпотентно: если материалы уже списаны (reserved), повторный вызов
  // ничего не берёт со склада. Это защищает retry()/tick() от двойного
  // списания, когда Build заблокировался уже после резерва.
  bool reserve_materials(Designation& designation) {
    if (designation.kind != DesignationKind::Build) {
      return true;
    }
    if (designation.reserved) {
      return true;
    }
    if (designation.build.item_count == 0) {
      return true;
    }
    if (construction == nullptr || !construction->affordable(designation.build)) {
      return false;
    }
    if (!construction->consume(designation.build)) {
      return false;
    }
    designation.reserved = true;
    return true;
  }

  // Применяет результат работы к миру. false — сейчас применить нельзя
  // (например, пропали материалы); назначение уходит в Blocked.
  //
  // Материал/предмет результата фиксируются в Designation ДО изменения тайла:
  // clear_tile() обнуляет Tile::material, а ConstructionSystem::remove()
  // возвращает материалы по BuildSpec. Иначе вызывающий не узнает, что именно
  // было добыто.
  bool finish_designation(Designation& designation) {
    switch (designation.kind) {
    case DesignationKind::Dig:
    case DesignationKind::Chop:
      if (!world->in_bounds(designation.target)) {
        return false;
      }
      designation.material = world->at(designation.target).material;
      designation.item = designation.kind == DesignationKind::Chop ? chop_item : kInvalidDef;
      return clear_tile(*world, designation.target);
    case DesignationKind::Build:
      designation.material = designation.build.material;
      designation.item = designation.build.item;
      if (construction != nullptr && !designation.reserved) {
        if (!reserve_materials(designation)) {
          return false;
        }
      }
      return place_tile(*world, designation.target, designation.build);
    case DesignationKind::Remove:
      if (world->in_bounds(designation.target)) {
        designation.material = world->at(designation.target).material;
      }
      designation.item = designation.build.item;
      if (construction != nullptr) {
        return construction->remove(*world, designation.target, designation.build);
      }
      return clear_tile(*world, designation.target);
    }
    return false;
  }

  // Дубликаты запрещены: вторая работа на тот же (kind, target) не добавляет
  // ничего, но удваивает завершения и портит статистику. Поиск идёт через
  // target_slots (detail::TargetIndex, 64-битный ключ) за O(1): живых
  // назначений в мире может быть сколько угодно много (прямоугольники
  // разметки по всему миру), линейный скан здесь был бы O(N) на клик.
  JobId queue(DesignationKind kind, Vec3i target, const BuildSpec& spec, std::uint8_t priority,
              std::uint32_t work_total) {
    const std::uint64_t key = designation_key(kind, target);
    const std::uint32_t existing = target_slots.find(key);
    if (existing != detail::kNoSlot) {
      const std::size_t existing_index = index_of(static_cast<JobId>(existing));
      if (existing_index != kNoIndex) {
        const Designation& record = designations[existing_index];
        if (record.kind == kind && same_tile(record.target, target)) {
          return record.job; // повторная разметка того же тайла — тот же приказ
        }
      }
      target_slots.erase(key); // защита от устаревшей записи (не должна возникать)
    }
    Designation designation;
    designation.kind = kind;
    designation.target = target;
    designation.build = spec;
    designation.work_total = work_total != 0 ? work_total : designation_work_total(kind);
    designation.state = DesignationState::Queued;

    if (kind == DesignationKind::Build && !reserve_materials(designation)) {
      designation.state = DesignationState::Blocked;
      designation.blocked = BlockReason::Materials;
    }

    designation.job = board->create(job_kind_of(kind), target);
    if (designation.job == 0) {
      if (designation.reserved && construction != nullptr) {
        construction->refund(designation.build);
      }
      return 0;
    }
    if (priority != 3) {
      jobs_detail::set_priority(*board, designation.job, priority);
    }
    const std::uint32_t slot = static_cast<std::uint32_t>(designations.size());
    designations.push_back(designation);
    designation_slots.assign(designation.job, slot);
    target_slots.assign(key, designation.job);
    return designation.job;
  }
};

WorkSystem::WorkSystem(World& world, JobBoard& board) : impl_(new Impl()) {
  impl_->world = &world;
  impl_->board = &board;
}

WorkSystem::~WorkSystem() {
  delete impl_;
}

WorkSystem::WorkSystem(WorkSystem&& other) noexcept : impl_(other.impl_) {
  other.impl_ = nullptr;
}

WorkSystem& WorkSystem::operator=(WorkSystem&& other) noexcept {
  if (this != &other) {
    delete impl_;
    impl_ = other.impl_;
    other.impl_ = nullptr;
  }
  return *this;
}

void WorkSystem::set_construction(ConstructionSystem* construction) noexcept {
  if (impl_ != nullptr) {
    impl_->construction = construction;
  }
}

ConstructionSystem* WorkSystem::construction() const noexcept {
  return impl_ == nullptr ? nullptr : impl_->construction;
}

JobId WorkSystem::add_dig(Vec3i target, std::uint8_t priority, std::uint32_t work_total) {
  if (impl_ == nullptr || impl_->world == nullptr || impl_->board == nullptr) {
    return 0;
  }
  if (!impl_->world->in_bounds(target) || tile_empty(impl_->world->at(target))) {
    return 0;
  }
  return impl_->queue(DesignationKind::Dig, target, BuildSpec{}, priority, work_total);
}

JobId WorkSystem::add_chop(Vec3i target, std::uint8_t priority, std::uint32_t work_total) {
  if (impl_ == nullptr || impl_->world == nullptr || impl_->board == nullptr) {
    return 0;
  }
  if (!impl_->world->in_bounds(target) || tile_empty(impl_->world->at(target))) {
    return 0;
  }
  return impl_->queue(DesignationKind::Chop, target, BuildSpec{}, priority, work_total);
}

JobId WorkSystem::add_build(Vec3i target, const BuildSpec& spec, std::uint8_t priority,
                            std::uint32_t work_total) {
  if (impl_ == nullptr || impl_->world == nullptr || impl_->board == nullptr) {
    return 0;
  }
  if (!impl_->world->in_bounds(target) || !tile_empty(impl_->world->at(target))) {
    return 0;
  }
  return impl_->queue(DesignationKind::Build, target, spec, priority, work_total);
}

JobId WorkSystem::add_remove(Vec3i target, const BuildSpec& spec, std::uint8_t priority,
                             std::uint32_t work_total) {
  if (impl_ == nullptr || impl_->world == nullptr || impl_->board == nullptr) {
    return 0;
  }
  if (!impl_->world->in_bounds(target) || tile_empty(impl_->world->at(target))) {
    return 0;
  }
  return impl_->queue(DesignationKind::Remove, target, spec, priority, work_total);
}

JobId WorkSystem::designation_at(DesignationKind kind, Vec3i target) const noexcept {
  if (impl_ == nullptr) {
    return 0;
  }
  const std::uint32_t job = impl_->target_slots.find(designation_key(kind, target));
  if (job == detail::kNoSlot) {
    return 0;
  }
  const Designation* record = impl_->find(static_cast<JobId>(job));
  if (record == nullptr || record->kind != kind || !same_tile(record->target, target)) {
    return 0;
  }
  return record->job;
}

bool WorkSystem::cancel(JobId id) {
  if (impl_ == nullptr || impl_->board == nullptr) {
    return false;
  }
  const std::size_t index = impl_->index_of(id);
  if (index == kNoIndex) {
    return false;
  }
  Designation& designation = impl_->designations[index];
  if (designation.reserved && impl_->construction != nullptr) {
    impl_->construction->refund(designation.build);
  }
  // Исполнитель известен из записи, поэтому всех рабочих не сканируем:
  // Designation::assignee обновляется вместе с WorkerState::job.
  if (designation.assignee != kNoEntity) {
    WorkerState* worker = impl_->worker(designation.assignee);
    if (worker != nullptr && worker->job == id) {
      worker->job = 0;
      worker->stuck_ticks = 0;
    }
  }
  impl_->board->cancel(id);
  designation.assignee = kNoEntity;
  designation.state = DesignationState::Cancelled;
  designation.blocked = BlockReason::None;
  designation.unblock_ticks = 0;
  impl_->erase_designation(index);
  return true;
}

bool WorkSystem::set_priority(JobId id, std::uint8_t priority) {
  if (impl_ == nullptr || impl_->board == nullptr) {
    return false;
  }
  if (impl_->find(id) == nullptr) {
    return false;
  }
  if (priority < 1) {
    priority = 1;
  } else if (priority > 5) {
    priority = 5;
  }
  return jobs_detail::set_priority(*impl_->board, id, priority);
}

bool WorkSystem::retry(JobId id) {
  if (impl_ == nullptr || impl_->board == nullptr) {
    return false;
  }
  Designation* designation = impl_->find(id);
  if (designation == nullptr || designation->state != DesignationState::Blocked ||
      designation->assignee != kNoEntity) {
    return false;
  }
  // Работу могли снять с доски в обход системы — тогда очередь не восстановить.
  if (impl_->board->get(id) == nullptr) {
    return false;
  }
  if (designation->blocked == BlockReason::Materials) {
    if (!impl_->reserve_materials(*designation)) {
      return false;
    }
  }
  designation->blocked = BlockReason::None;
  designation->state = DesignationState::Queued;
  designation->unblock_ticks = 0;
  return true;
}

void WorkSystem::set_stuck_timeout(std::uint32_t ticks) noexcept {
  if (impl_ != nullptr) {
    impl_->stuck_timeout = ticks;
  }
}

std::uint32_t WorkSystem::stuck_timeout() const noexcept {
  return impl_ == nullptr ? 0 : impl_->stuck_timeout;
}

const Designation* WorkSystem::designation(JobId id) const {
  return impl_ == nullptr ? nullptr : impl_->find(id);
}

std::size_t WorkSystem::job_count() const noexcept {
  return impl_ == nullptr ? 0 : impl_->designations.size();
}

bool WorkSystem::add_worker(EntityId id, Vec3i pos) {
  if (impl_ == nullptr || id == kNoEntity) {
    return false;
  }
  if (impl_->worker_index(id) != kNoIndex) {
    return false;
  }
  WorkerState worker;
  worker.id = id;
  worker.pos = pos;
  const std::uint32_t slot = static_cast<std::uint32_t>(impl_->workers.size());
  impl_->workers.push_back(worker);
  impl_->worker_slots.assign(detail::worker_key(id), slot);
  return true;
}

bool WorkSystem::remove_worker(EntityId id) {
  if (impl_ == nullptr) {
    return false;
  }
  const std::size_t index = impl_->worker_index(id);
  if (index == kNoIndex) {
    return false;
  }
  WorkerState& worker = impl_->workers[index];
  if (worker.job != 0) {
    Designation* designation = impl_->find(worker.job);
    if (designation != nullptr && designation->assignee == id) {
      impl_->board->release(designation->job);
      designation->assignee = kNoEntity;
      designation->state = DesignationState::Queued;
      designation->blocked = BlockReason::None;
      designation->unblock_ticks = 0;
    }
  }
  impl_->erase_worker(index);
  return true;
}

const WorkerState* WorkSystem::worker(EntityId id) const {
  if (impl_ == nullptr) {
    return nullptr;
  }
  const std::size_t index = impl_->worker_index(id);
  return index == kNoIndex ? nullptr : &impl_->workers[index];
}

std::size_t WorkSystem::worker_count() const noexcept {
  return impl_ == nullptr ? 0 : impl_->workers.size();
}

bool WorkSystem::assign(JobId id, EntityId who) {
  if (impl_ == nullptr || impl_->board == nullptr || who == kNoEntity) {
    return false;
  }
  Designation* designation = impl_->find(id);
  WorkerState* worker = impl_->worker(who);
  if (designation == nullptr || worker == nullptr || worker->job != 0) {
    return false;
  }
  if (designation->state != DesignationState::Queued) {
    return false;
  }
  if (!impl_->board->claim(id, who)) {
    return false;
  }
  designation->state = DesignationState::Active;
  designation->assignee = who;
  designation->blocked = BlockReason::None;
  designation->unblock_ticks = 0;
  worker->job = id;
  worker->stuck_ticks = 0;
  return true;
}

void WorkSystem::tick() {
  if (impl_ == nullptr || impl_->board == nullptr) {
    return;
  }
  Impl& state = *impl_;

  // 1. Разблокировка Blocked:
  //    * Materials — материалы появились на складе (reserve_materials
  //      идемпотентен, уже зарезервированное не списывается второй раз);
  //    * Unreachable — по backoff-таймеру kUnreachableRetryTicks назначение
  //      возвращается в очередь, чтобы прокопанный проход или изменение
  //      проходимости были подхвачены без ручного retry() и без перераздачи
  //      на ту же отрезанную цель каждый тик.
  //    Работа, снятая с доски в обход системы, удаляется из записей.
  for (std::size_t i = 0; i < state.designations.size();) {
    Designation& designation = state.designations[i];
    if (designation.state != DesignationState::Blocked || designation.assignee != kNoEntity) {
      ++i;
      continue;
    }
    if (state.board->get(designation.job) == nullptr) {
      designation.state = DesignationState::Cancelled;
      designation.blocked = BlockReason::None;
      state.erase_designation(i);
      continue;
    }
    if (designation.blocked == BlockReason::Unreachable) {
      if (designation.unblock_ticks > 0) {
        --designation.unblock_ticks;
      }
      if (designation.unblock_ticks == 0) {
        designation.state = DesignationState::Queued;
        designation.blocked = BlockReason::None;
      }
      ++i;
      continue;
    }
    // Уже зарезервированный Build в Blocked/Materials ждёт retry(): повторный
    // вход в ту же цель каждый тик ничего не изменит (мир/тайл не готовы), а
    // материалы при этом не списываются второй раз (reserve_materials
    // идемпотентен).
    if (designation.blocked == BlockReason::Materials && !designation.reserved &&
        state.reserve_materials(designation)) {
      designation.state = DesignationState::Queued;
      designation.blocked = BlockReason::None;
    }
    ++i;
  }

  // 2. Движение и прогресс уже назначенных рабочих.
  for (std::size_t worker_index = 0; worker_index < state.workers.size(); ++worker_index) {
    WorkerState& worker = state.workers[worker_index];
    if (worker.job == 0) {
      continue;
    }
    const std::size_t index = state.index_of(worker.job);
    if (index == kNoIndex) {
      worker.job = 0;
      worker.stuck_ticks = 0;
      continue;
    }
    Designation& designation = state.designations[index];
    const Job* job = state.board->get(designation.job);
    if (job == nullptr) {
      // Работу сняли с доски в обход WorkSystem.
      worker.job = 0;
      worker.stuck_ticks = 0;
      designation.state = DesignationState::Cancelled;
      state.erase_designation(index);
      continue;
    }
    if (designation.state != DesignationState::Active) {
      if (designation.assignee == worker.id) {
        designation.assignee = kNoEntity;
        state.board->release(designation.job);
      }
      worker.job = 0;
      worker.stuck_ticks = 0;
      continue;
    }
    if (!at_work_spot(worker.pos, designation.target)) {
      const Vec3i next = step_towards(*state.world, worker.pos, designation.target);
      if (same_tile(next, worker.pos)) {
        // Шаг невозможен: путь перекрыт. Когда лимит тиков без прогресса
        // исчерпан, работа возвращается в пул, а рабочий освобождается.
        if (state.stuck_timeout != 0 && ++worker.stuck_ticks >= state.stuck_timeout) {
          worker.stuck_ticks = 0;
          worker.job = 0;
          designation.state = DesignationState::Blocked;
          designation.blocked = BlockReason::Unreachable;
          designation.unblock_ticks = kUnreachableRetryTicks;
          designation.assignee = kNoEntity;
          state.board->release(designation.job);
        }
        continue;
      }
      worker.pos = next;
      worker.stuck_ticks = 0;
      continue;
    }
    worker.stuck_ticks = 0;
    if (designation.kind == DesignationKind::Build && designation.build.item_count > 0) {
      if (!state.reserve_materials(designation)) {
        designation.state = DesignationState::Blocked;
        designation.blocked = BlockReason::Materials;
        designation.unblock_ticks = 0;
        designation.assignee = kNoEntity;
        worker.job = 0;
        state.board->release(designation.job);
        continue;
      }
    }

    designation.work_done += kWorkPerTick;
    if (designation.work_done < designation.work_total) {
      continue;
    }

    if (!state.finish_designation(designation)) {
      designation.state = DesignationState::Blocked;
      designation.blocked = BlockReason::Materials;
      designation.unblock_ticks = 0;
      designation.work_done = 0;
      designation.assignee = kNoEntity;
      worker.job = 0;
      state.board->release(designation.job);
      continue;
    }

    WorkCompletion completion;
    completion.job = designation.job;
    completion.kind = designation.kind;
    completion.target = designation.target;
    completion.material = designation.material;
    completion.item = designation.item;
    state.push_completion(completion);

    state.board->complete(designation.job);
    designation.state = DesignationState::Done;
    ++state.completed;
    worker.job = 0;
    state.erase_designation(index);
  }

  // 3. Раздача открытых работ свободным жителям.
  if (state.workers.empty() || state.designations.empty()) {
    return;
  }
  state.open_jobs.clear();
  state.board->query(JobKind::Count, 0, JobRegion{}, state.open_jobs);
  std::size_t next = 0;
  for (WorkerState& worker : state.workers) {
    if (worker.job != 0) {
      continue;
    }
    bool assigned = false;
    while (next < state.open_jobs.size()) {
      const JobId id = state.open_jobs[next];
      ++next;
      const std::size_t index = state.index_of(id);
      if (index == kNoIndex) {
        continue;
      }
      Designation& designation = state.designations[index];
      if (designation.state != DesignationState::Queued || designation.assignee != kNoEntity) {
        continue;
      }
      if (!state.board->claim(id, worker.id)) {
        continue;
      }
      designation.state = DesignationState::Active;
      designation.assignee = worker.id;
      designation.blocked = BlockReason::None;
      designation.unblock_ticks = 0;
      worker.job = id;
      worker.stuck_ticks = 0;
      assigned = true;
      break;
    }
    if (!assigned) {
      return; // открытых работ больше нет
    }
  }
}

std::size_t WorkSystem::completed_count() const noexcept {
  return impl_ == nullptr ? 0 : impl_->completed;
}

bool WorkSystem::take_completion(WorkCompletion& out) {
  return impl_ != nullptr && impl_->pop_completion(out);
}

std::size_t WorkSystem::completion_count() const noexcept {
  return impl_ == nullptr ? 0 : impl_->completion_size;
}

void WorkSystem::set_chop_item(DefId item) noexcept {
  if (impl_ != nullptr) {
    impl_->chop_item = item;
  }
}

DefId WorkSystem::chop_item() const noexcept {
  return impl_ == nullptr ? kInvalidDef : impl_->chop_item;
}

} // namespace work
} // namespace nd
