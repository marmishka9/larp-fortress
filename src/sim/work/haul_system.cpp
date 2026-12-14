// src/sim/work/haul_system.cpp — переноска предметов (M4-WORK-01, M46-WORK-01).
//
// Устройство:
//   * `jobs` — плотный массив HaulJob; удаление swap-remove.
//   * `workers` — жители, которых отдаёт AI (M5-AI); один житель — одна работа.
//   * JobId/EntityId ищутся через `detail::IdIndex` (id_index.hpp) за O(1) в
//     среднем. До M46-WORK-01 здесь был линейный поиск: tick() с N работами и
//     M рабочими стоил O(N·M) на вызов, что для 1000×1000 — ~1M сравнений за
//     тик и прямое нарушение docs/PERFORMANCE.md §10. Индекс переживает
//     swap-remove: erase_job/erase_worker переносят слот последнего элемента.
//   * `open_jobs` — переиспользуемый буфер JobBoard::query.
//   * Один рейс несёт ровно один предмет (ItemStack::count == 1). Это делает
//     поток «1 предмет/ход» явным и не даёт телепортировать пачку.
//   * Предмет снимается из источника при взятии и добавляется в цель только
//     после прибытия; при любом пути суммарное количество неизменно.

#include "haul_system.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "id_index.hpp"
#include "job_board.hpp"
#include "stockpile.hpp"

namespace nd {
namespace work {

namespace {

constexpr std::size_t kNoIndex = static_cast<std::size_t>(-1);

} // namespace

struct HaulSystem::Impl {
  World* world = nullptr;
  JobBoard* board = nullptr;
  std::vector<HaulJob> jobs;
  std::vector<WorkerState> workers;
  detail::IdIndex job_slots;    // JobId -> индекс в jobs
  detail::IdIndex worker_slots; // EntityId (uint32) -> индекс в workers
  std::vector<JobId> open_jobs;
  std::size_t completed = 0;

  HaulJob* find(JobId id) noexcept {
    const std::size_t index = index_of(id);
    return index == kNoIndex ? nullptr : &jobs[index];
  }

  const HaulJob* find(JobId id) const noexcept {
    const std::size_t index = index_of(id);
    return index == kNoIndex ? nullptr : &jobs[index];
  }

  std::size_t index_of(JobId id) const noexcept {
    const std::uint32_t slot = job_slots.find(id);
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

  // swap-remove с переносом слота последней записи — иначе её JobId указывал бы
  // на stale позицию и поиск в tick() промахивался.
  void erase_job(std::size_t index) noexcept {
    const std::size_t last = jobs.size() - 1;
    job_slots.erase(jobs[index].job);
    if (index != last) {
      jobs[index] = jobs[last];
      job_slots.update(jobs[index].job, static_cast<std::uint32_t>(index));
    }
    jobs.pop_back();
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

  JobId queue(Stockpile& source, Stockpile* dest_store, Machine* dest_machine, Vec3i target,
              DefId item, std::uint16_t count, std::uint8_t priority) {
    if (count == 0 || item == 0 || source.count_of(item) < count) {
      return 0;
    }
    HaulJob job;
    job.source = &source;
    job.dest_store = dest_store;
    job.dest_machine = dest_machine;
    job.from = source.pos();
    job.to = target;
    job.item = item;
    job.requested = count;
    job.job = board->create(JobKind::Haul, target);
    if (job.job == 0) {
      return 0;
    }
    if (priority != 3) {
      jobs_detail::set_priority(*board, job.job, priority);
    }
    const std::uint32_t slot = static_cast<std::uint32_t>(jobs.size());
    jobs.push_back(job);
    job_slots.assign(job.job, slot);
    return job.job;
  }
};

HaulSystem::HaulSystem(World& world, JobBoard& board) : impl_(new Impl()) {
  impl_->world = &world;
  impl_->board = &board;
}

HaulSystem::~HaulSystem() {
  delete impl_;
}

HaulSystem::HaulSystem(HaulSystem&& other) noexcept : impl_(other.impl_) {
  other.impl_ = nullptr;
}

HaulSystem& HaulSystem::operator=(HaulSystem&& other) noexcept {
  if (this != &other) {
    delete impl_;
    impl_ = other.impl_;
    other.impl_ = nullptr;
  }
  return *this;
}

JobId HaulSystem::queue(Stockpile& source, Stockpile& dest, DefId item, std::uint16_t count,
                        std::uint8_t priority) {
  if (impl_ == nullptr || impl_->board == nullptr) {
    return 0;
  }
  return impl_->queue(source, &dest, nullptr, dest.pos(), item, count, priority);
}

JobId HaulSystem::queue_to_machine(Stockpile& source, Machine& machine, Vec3i target, DefId item,
                                   std::uint16_t count, std::uint8_t priority) {
  if (impl_ == nullptr || impl_->board == nullptr) {
    return 0;
  }
  return impl_->queue(source, nullptr, &machine, target, item, count, priority);
}

std::size_t HaulSystem::queue_machine_demands(const Machine& machine, Stockpile& source,
                                              std::uint8_t priority) {
  if (impl_ == nullptr || impl_->board == nullptr) {
    return 0;
  }
  std::size_t created = 0;
  // pending_inputs() принадлежит industry; здесь только читаем заявки.
  for (const HaulRequest& request : machine.pending_inputs()) {
    if (request.count == 0 || request.item == 0) {
      continue;
    }
    const std::uint8_t request_priority = request.priority == 0 ? priority : request.priority;
    Machine* target_machine = const_cast<Machine*>(&machine);
    if (impl_->queue(source, nullptr, target_machine, request.target, request.item, request.count,
                     request_priority) != 0) {
      ++created;
    }
  }
  return created;
}

bool HaulSystem::cancel(JobId id) {
  if (impl_ == nullptr || impl_->board == nullptr) {
    return false;
  }
  const std::size_t index = impl_->index_of(id);
  if (index == kNoIndex) {
    return false;
  }
  HaulJob& job = impl_->jobs[index];
  // Предмет в пути возвращается в источник, чтобы не потерять его при отмене.
  if (job.carried.count > 0 && job.source != nullptr) {
    job.source->add(job.carried);
    job.carried = ItemStack{};
  }
  // Исполнитель известен из записи: O(1), без скана всех рабочих.
  if (job.assignee != kNoEntity) {
    WorkerState* assigned = impl_->worker(job.assignee);
    if (assigned != nullptr && assigned->job == id) {
      assigned->job = 0;
      assigned->stuck_ticks = 0;
    }
  }
  impl_->board->cancel(id);
  job.assignee = kNoEntity;
  job.phase = HaulJob::Phase::Cancelled;
  impl_->erase_job(index);
  return true;
}

const HaulJob* HaulSystem::job(JobId id) const {
  return impl_ == nullptr ? nullptr : impl_->find(id);
}

std::size_t HaulSystem::job_count() const noexcept {
  return impl_ == nullptr ? 0 : impl_->jobs.size();
}

bool HaulSystem::add_worker(EntityId id, Vec3i pos) {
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

bool HaulSystem::remove_worker(EntityId id) {
  if (impl_ == nullptr) {
    return false;
  }
  const std::size_t index = impl_->worker_index(id);
  if (index == kNoIndex) {
    return false;
  }
  WorkerState& worker = impl_->workers[index];
  if (worker.job != 0) {
    HaulJob* job = impl_->find(worker.job);
    if (job != nullptr && job->assignee == id) {
      impl_->board->release(job->job);
      job->assignee = kNoEntity;
      job->phase = HaulJob::Phase::ToSource;
    }
  }
  impl_->erase_worker(index);
  return true;
}

const WorkerState* HaulSystem::worker(EntityId id) const {
  if (impl_ == nullptr) {
    return nullptr;
  }
  const std::size_t index = impl_->worker_index(id);
  return index == kNoIndex ? nullptr : &impl_->workers[index];
}

std::size_t HaulSystem::worker_count() const noexcept {
  return impl_ == nullptr ? 0 : impl_->workers.size();
}

void HaulSystem::tick() {
  if (impl_ == nullptr || impl_->board == nullptr) {
    return;
  }
  Impl& state = *impl_;

  // 1. Движение и доставка назначенных рабочих.
  for (std::size_t worker_index = 0; worker_index < state.workers.size(); ++worker_index) {
    WorkerState& worker = state.workers[worker_index];
    if (worker.job == 0) {
      continue;
    }
    const std::size_t index = state.index_of(worker.job);
    if (index == kNoIndex) {
      worker.job = 0;
      continue;
    }
    HaulJob& job = state.jobs[index];

    if (job.phase == HaulJob::Phase::Done || job.phase == HaulJob::Phase::Cancelled) {
      worker.job = 0;
      continue;
    }

    if (job.phase == HaulJob::Phase::ToSource) {
      if (!same_tile(worker.pos, job.from)) {
        worker.pos = step_towards(*state.world, worker.pos, job.from);
        continue;
      }
      ItemStack taken;
      if (job.source == nullptr || !job.source->take(job.item, 1, taken)) {
        // Источник опустел/исчез: работа снимается, взятое (если было) не
        // теряется — оно ещё в carried и будет возвращено ниже.
        if (job.carried.count > 0 && job.source != nullptr) {
          job.source->add(job.carried);
          job.carried = ItemStack{};
        }
        state.board->cancel(job.job);
        job.phase = HaulJob::Phase::Cancelled;
        worker.job = 0;
        state.erase_job(index);
        continue;
      }
      job.carried = taken;
      job.phase = HaulJob::Phase::ToDest;
      continue;
    }

    // ToDest
    if (!same_tile(worker.pos, job.to)) {
      worker.pos = step_towards(*state.world, worker.pos, job.to);
      continue;
    }
    bool delivered = false;
    if (job.dest_store != nullptr) {
      delivered = job.dest_store->add(job.carried);
    } else if (job.dest_machine != nullptr) {
      job.dest_machine->input.push_back(job.carried);
      delivered = true;
    }
    if (!delivered) {
      continue; // цель полна; ждём следующего тика, предмет остаётся в руках
    }
    job.delivered = static_cast<std::uint16_t>(job.delivered + job.carried.count);
    job.carried = ItemStack{};

    if (job.delivered >= job.requested) {
      state.board->complete(job.job);
      job.phase = HaulJob::Phase::Done;
      ++state.completed;
      worker.job = 0;
      state.erase_job(index);
    } else {
      job.phase = HaulJob::Phase::ToSource;
    }
  }

  // 2. Раздача открытых Haul-работ свободным рабочим.
  if (state.workers.empty() || state.jobs.empty()) {
    return;
  }
  state.open_jobs.clear();
  state.board->query(JobKind::Haul, 0, JobRegion{}, state.open_jobs);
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
      HaulJob& job = state.jobs[index];
      if (job.assignee != kNoEntity) {
        continue;
      }
      if (!state.board->claim(id, worker.id)) {
        continue;
      }
      job.assignee = worker.id;
      job.phase = HaulJob::Phase::ToSource;
      worker.job = id;
      assigned = true;
      break;
    }
    if (!assigned) {
      return;
    }
  }
}

std::size_t HaulSystem::completed_count() const noexcept {
  return impl_ == nullptr ? 0 : impl_->completed;
}

} // namespace work
} // namespace nd
