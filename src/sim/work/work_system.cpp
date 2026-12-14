// src/sim/work/work_system.cpp — работы, назначения и стройка (M4-WORK-01).
//
// Устройство:
//   * `designations` — плотный массив; удаление swap-remove последним. Порядок
//     не важен: JobId -> слот ищется через `IdIndex` за O(1) в среднем, а
//     стабильный порядок для UI не требуется.
//   * `workers` — плотный массив жителей; один житель — одна работа.
//     EntityId -> слот ищется так же через `IdIndex`.
//   * `IdIndex` — компактная хеш-таблица открытой адресации (без
//     std::unordered_map: docs/PERFORMANCE.md §4 запрещает std-хеш в горячем
//     пути). Индексы переживают swap-remove: erase_designation/erase_worker
//     переносят слот последнего элемента.
//   * `open_jobs` — переиспользуемый буфер JobBoard::query, чтобы не
//     аллоцировать каждый тик.
//   * Материалы Build списываются при постановке (или при разблокировке) и
//     возвращаются в cancel(); прогресс копится в Designation::work_done.

#include "work_system.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "construction.hpp"
#include "job_board.hpp"

namespace nd {
namespace work {

namespace {

constexpr std::size_t kNoIndex = static_cast<std::size_t>(-1);
constexpr std::uint32_t kNoSlot = 0xFFFFFFFFu;

// Состояние ячейки IdIndex. Ключи 0 и 0xFFFFFFFF — валидные значения JobId и
// EntityId, поэтому пустая/мёртвая ячейка различается отдельным байтом, а не
// sentinel-ключом.
constexpr std::uint8_t kSlotEmpty = 0;
constexpr std::uint8_t kSlotLive = 1;
constexpr std::uint8_t kSlotTombstone = 2;

// splitmix64-финализатор: id выдаются почти подряд, сырой id как хеш дал бы
// кластеризацию.
std::uint32_t mix_key(std::uint32_t key) noexcept {
  std::uint64_t x = static_cast<std::uint64_t>(key) + 0x9E3779B97F4A7C15ull;
  x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
  x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
  return static_cast<std::uint32_t>(x ^ (x >> 31));
}

std::uint32_t worker_key(EntityId id) noexcept {
  return static_cast<std::uint32_t>(id);
}

// uint32 key -> слот в плотном массиве. Открытая адресация с линейным
// пробированием и tombstone-удалением; ёмкость — степень двойки, загрузка
// держится ниже 75%. Поиск не аллоцирует, поэтому пригоден для tick().
class IdIndex {
public:
  std::uint32_t find(std::uint32_t key) const noexcept {
    if (states_.empty()) {
      return kNoSlot;
    }
    const std::size_t mask = states_.size() - 1;
    std::size_t i = static_cast<std::size_t>(mix_key(key)) & mask;
    for (;;) {
      const std::uint8_t state = states_[i];
      if (state == kSlotEmpty) {
        return kNoSlot;
      }
      if (state == kSlotLive && keys_[i] == key) {
        return slots_[i];
      }
      i = (i + 1) & mask;
    }
  }

  // Вставляет ключ или обновляет слот существующего ключа.
  void assign(std::uint32_t key, std::uint32_t slot) {
    if (states_.empty()) {
      rehash(16);
    } else if ((live_ + dead_ + 1) * 4 >= states_.size() * 3) {
      // При большом числе могил пересобираемся в тот же размер: это дешевле
      // удвоения и снимает накопление tombstone.
      rehash(dead_ > live_ ? states_.size() : states_.size() * 2);
    }
    assign_current(key, slot);
  }

  // Обновляет слот заведомо существующего ключа без вставки и реаллокации:
  // нужен swap-remove внутри tick(), где аллокации недопустимы.
  void update(std::uint32_t key, std::uint32_t slot) noexcept {
    if (states_.empty()) {
      return;
    }
    const std::size_t mask = states_.size() - 1;
    std::size_t i = static_cast<std::size_t>(mix_key(key)) & mask;
    for (;;) {
      const std::uint8_t state = states_[i];
      if (state == kSlotEmpty) {
        return;
      }
      if (state == kSlotLive && keys_[i] == key) {
        slots_[i] = slot;
        return;
      }
      i = (i + 1) & mask;
    }
  }

  void erase(std::uint32_t key) noexcept {
    if (states_.empty()) {
      return;
    }
    const std::size_t mask = states_.size() - 1;
    std::size_t i = static_cast<std::size_t>(mix_key(key)) & mask;
    for (;;) {
      const std::uint8_t state = states_[i];
      if (state == kSlotEmpty) {
        return;
      }
      if (state == kSlotLive && keys_[i] == key) {
        states_[i] = kSlotTombstone;
        --live_;
        ++dead_;
        return;
      }
      i = (i + 1) & mask;
    }
  }

private:
  void assign_current(std::uint32_t key, std::uint32_t slot) noexcept {
    const std::size_t mask = states_.size() - 1;
    std::size_t i = static_cast<std::size_t>(mix_key(key)) & mask;
    std::size_t first_tombstone = kNoIndex;
    for (;;) {
      const std::uint8_t state = states_[i];
      if (state == kSlotLive && keys_[i] == key) {
        slots_[i] = slot;
        return;
      }
      if (state == kSlotTombstone) {
        if (first_tombstone == kNoIndex) {
          first_tombstone = i;
        }
      } else if (state == kSlotEmpty) {
        if (first_tombstone != kNoIndex) {
          i = first_tombstone;
          --dead_;
        }
        keys_[i] = key;
        slots_[i] = slot;
        states_[i] = kSlotLive;
        ++live_;
        return;
      }
      i = (i + 1) & mask;
    }
  }

  void rehash(std::size_t capacity) {
    std::vector<std::uint32_t> keys(capacity, 0);
    std::vector<std::uint32_t> slots(capacity, kNoSlot);
    std::vector<std::uint8_t> states(capacity, kSlotEmpty);
    const std::size_t mask = capacity - 1;
    for (std::size_t i = 0; i < states_.size(); ++i) {
      if (states_[i] != kSlotLive) {
        continue;
      }
      const std::uint32_t key = keys_[i];
      std::size_t j = static_cast<std::size_t>(mix_key(key)) & mask;
      while (states[j] != kSlotEmpty) {
        j = (j + 1) & mask;
      }
      keys[j] = key;
      slots[j] = slots_[i];
      states[j] = kSlotLive;
    }
    keys_.swap(keys);
    slots_.swap(slots);
    states_.swap(states);
    dead_ = 0;
  }

  std::vector<std::uint32_t> keys_;
  std::vector<std::uint32_t> slots_;
  std::vector<std::uint8_t> states_;
  std::size_t live_ = 0;
  std::size_t dead_ = 0;
};

static_assert(kMaxCompletions > 0, "completion ring buffer must have capacity");

} // namespace

struct WorkSystem::Impl {
  World* world = nullptr;
  JobBoard* board = nullptr;
  ConstructionSystem* construction = nullptr;
  std::vector<Designation> designations;
  std::vector<WorkerState> workers;
  IdIndex designation_slots; // JobId -> индекс в designations
  IdIndex worker_slots;      // EntityId (uint32) -> индекс в workers
  std::vector<JobId> open_jobs;
  std::size_t completed = 0;
  DefId chop_item = kInvalidDef;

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
    return slot == kNoSlot ? kNoIndex : static_cast<std::size_t>(slot);
  }

  std::size_t worker_index(EntityId id) const noexcept {
    const std::uint32_t slot = worker_slots.find(worker_key(id));
    return slot == kNoSlot ? kNoIndex : static_cast<std::size_t>(slot);
  }

  WorkerState* worker(EntityId id) noexcept {
    const std::size_t index = worker_index(id);
    return index == kNoIndex ? nullptr : &workers[index];
  }

  // swap-remove должен перенести слот последнего элемента в индекс удалённого,
  // иначе JobId/EntityId последнего указывал бы на stale позицию.
  void erase_designation(std::size_t index) noexcept {
    const std::size_t last = designations.size() - 1;
    designation_slots.erase(designations[index].job);
    if (index != last) {
      designations[index] = designations[last];
      designation_slots.update(designations[index].job, static_cast<std::uint32_t>(index));
    }
    designations.pop_back();
  }

  void erase_worker(std::size_t index) noexcept {
    const std::size_t last = workers.size() - 1;
    worker_slots.erase(worker_key(workers[index].id));
    if (index != last) {
      workers[index] = workers[last];
      worker_slots.update(worker_key(workers[index].id), static_cast<std::uint32_t>(index));
    }
    workers.pop_back();
  }

  bool reserve_materials(Designation& designation) {
    if (designation.kind != DesignationKind::Build) {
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

  JobId queue(DesignationKind kind, Vec3i target, const BuildSpec& spec, std::uint8_t priority,
              std::uint32_t work_total) {
    Designation designation;
    designation.kind = kind;
    designation.target = target;
    designation.build = spec;
    designation.work_total = work_total != 0 ? work_total : designation_work_total(kind);
    designation.state = DesignationState::Queued;

    if (kind == DesignationKind::Build && !reserve_materials(designation)) {
      designation.state = DesignationState::Blocked;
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
  impl_->board->cancel(id);
  for (WorkerState& worker : impl_->workers) {
    if (worker.job == id) {
      worker.job = 0;
    }
  }
  designation.state = DesignationState::Cancelled;
  impl_->erase_designation(index);
  return true;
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
  impl_->worker_slots.assign(worker_key(id), slot);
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
  worker->job = id;
  return true;
}

void WorkSystem::tick() {
  if (impl_ == nullptr || impl_->board == nullptr) {
    return;
  }
  Impl& state = *impl_;

  // 1. Разблокировка Build: материалы появились на складе.
  for (Designation& designation : state.designations) {
    if (designation.kind != DesignationKind::Build ||
        designation.state != DesignationState::Blocked || designation.build.item_count == 0 ||
        designation.reserved) {
      continue;
    }
    if (state.reserve_materials(designation)) {
      designation.state = DesignationState::Queued;
    }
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
      continue;
    }
    Designation& designation = state.designations[index];
    const Job* job = state.board->get(designation.job);
    if (job == nullptr) {
      // Работу сняли с доски в обход WorkSystem.
      worker.job = 0;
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
      continue;
    }
    if (!at_work_spot(worker.pos, designation.target)) {
      worker.pos = step_towards(*state.world, worker.pos, designation.target);
      continue;
    }
    if (designation.kind == DesignationKind::Build && designation.build.item_count > 0 &&
        !designation.reserved) {
      if (!state.reserve_materials(designation)) {
        designation.state = DesignationState::Blocked;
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
      worker.job = id;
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
