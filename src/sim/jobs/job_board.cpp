// src/sim/jobs/job_board.cpp — реализация доски работ (M4-JOBS-01).
//
// Зона: src/sim/jobs/** (AGENTS.md §2). Контракт: include/contracts/sim.hpp.
//
// Устройство:
//   * `jobs` — плотный массив работ; удаление — swap-remove последним
//     элементом, поэтому порядок массива не совпадает с порядком id;
//   * `index` — своя хеш-таблица открытой адресацией `JobId -> слот`, поэтому
//     create/claim/release/complete/cancel/get работают за O(1) в среднем без
//     `std::unordered_map` (docs/PERFORMANCE.md §10: std-хеш в горячем пути
//     запрещён);
//   * id монотонно растут от 1 и НЕ переиспользуются: удалённая работа
//     оставляет дыру только в пространстве id, а не в массиве слотов;
//   * query сканирует живые работы за O(n), собирает совпадения и сортирует их
//     по паре (priority, id) упакованным 64-битным ключом за O(k log k).
//
// Владение: единственный owning-указатель — `JobBoard::impl`; всё остальное
// лежит в std::vector внутри Impl. Освобождение — в деструкторе, поэтому
// утечек нет по построению.

#include "job_board.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace nd {

namespace {

// JobId 0 зарезервирован как «нет работы», 0xFFFFFFFF — как могила в
// хеш-таблице. Оба значения create() никогда не выдаёт.
constexpr JobId kEmptyKey = 0;
constexpr JobId kTombstoneKey = 0xFFFFFFFFu;
constexpr std::uint32_t kNoSlot = 0xFFFFFFFFu;
constexpr std::size_t kNoPosition = static_cast<std::size_t>(-1);

// splitmix64-финализатор: id выдаются почти подряд, и сырой id как хеш дал бы
// кластеризацию в таблице.
std::uint64_t hash_id(JobId id) noexcept {
  std::uint64_t x = static_cast<std::uint64_t>(id) + 0x9E3779B97F4A7C15ull;
  x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
  x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
  return x ^ (x >> 31);
}

// JobId -> слот в плотном массиве работ. Открытая адресация с линейным
// пробированием и tombstone-удалением; ёмкость всегда степень двойки, а
// загрузка держится ниже 75%.
class SlotIndex {
public:
  std::uint32_t find(JobId id) const noexcept {
    if (keys_.empty()) {
      return kNoSlot;
    }
    const std::size_t mask = keys_.size() - 1;
    std::size_t i = static_cast<std::size_t>(hash_id(id)) & mask;
    for (;;) {
      const JobId key = keys_[i];
      if (key == id) {
        return slots_[i];
      }
      if (key == kEmptyKey) {
        return kNoSlot;
      }
      i = (i + 1) & mask;
    }
  }

  void insert(JobId id, std::uint32_t slot) {
    if (keys_.empty()) {
      rehash(16);
    } else if ((live_ + dead_ + 1) * 4 >= keys_.size() * 3) {
      // Если мёртвых ключей много, пересобираемся в тот же размер: это дешевле
      // и снимает накопление могил.
      rehash(dead_ > live_ ? keys_.size() : keys_.size() * 2);
    }
    insert_into_current(id, slot);
  }

  void erase(JobId id) noexcept {
    if (keys_.empty()) {
      return;
    }
    const std::size_t mask = keys_.size() - 1;
    std::size_t i = static_cast<std::size_t>(hash_id(id)) & mask;
    for (;;) {
      const JobId key = keys_[i];
      if (key == id) {
        keys_[i] = kTombstoneKey;
        --live_;
        ++dead_;
        return;
      }
      if (key == kEmptyKey) {
        return;
      }
      i = (i + 1) & mask;
    }
  }

private:
  // Вставка/обновление без проверки загрузки. Вызывается и из insert(), и из
  // rehash() (там таблица заведомо свежая, могил нет).
  void insert_into_current(JobId id, std::uint32_t slot) noexcept {
    const std::size_t mask = keys_.size() - 1;
    std::size_t i = static_cast<std::size_t>(hash_id(id)) & mask;
    std::size_t first_tombstone = kNoPosition;
    for (;;) {
      if (keys_[i] == kEmptyKey) {
        if (first_tombstone != kNoPosition) {
          i = first_tombstone;
          --dead_;
        }
        keys_[i] = id;
        slots_[i] = slot;
        ++live_;
        return;
      }
      if (keys_[i] == kTombstoneKey) {
        if (first_tombstone == kNoPosition) {
          first_tombstone = i;
        }
      } else if (keys_[i] == id) {
        slots_[i] = slot; // swap-remove переставил работу, слот изменился
        return;
      }
      i = (i + 1) & mask;
    }
  }

  void rehash(std::size_t capacity) {
    std::vector<JobId> old_keys = std::move(keys_);
    std::vector<std::uint32_t> old_slots = std::move(slots_);
    keys_.assign(capacity, kEmptyKey);
    slots_.assign(capacity, kNoSlot);
    live_ = 0;
    dead_ = 0;
    for (std::size_t j = 0; j < old_keys.size(); ++j) {
      const JobId key = old_keys[j];
      if (key != kEmptyKey && key != kTombstoneKey) {
        insert_into_current(key, old_slots[j]);
      }
    }
  }

  std::vector<JobId> keys_;
  std::vector<std::uint32_t> slots_;
  std::size_t live_ = 0;
  std::size_t dead_ = 0;
};

} // namespace

// Единственное место, где видно состояние доски. Наружу (в контракт) уходит
// только `Impl*`.
struct JobBoard::Impl {
  std::vector<Job> jobs;                    // плотно; порядок меняется при удалении
  std::vector<Tick> claim_ticks;            // параллельно jobs: tick захвата (0 = свободна)
  SlotIndex index;                          // JobId -> слот в jobs
  JobId next_id = 1;                        // монотонный, не переиспользуется
  Tick now = 0;                             // текущий tick, обновляется tick_claims
  std::vector<std::uint64_t> query_scratch; // упакованные (priority, id)
};

namespace {

// complete и cancel различаются только смыслом; на доске оба удаляют работу.
void remove_job(JobBoard::Impl& board, JobId id) {
  const std::uint32_t slot = board.index.find(id);
  if (slot == kNoSlot) {
    return;
  }
  board.index.erase(id);
  const std::uint32_t last = static_cast<std::uint32_t>(board.jobs.size() - 1);
  if (slot != last) {
    board.jobs[slot] = board.jobs[last];
    board.claim_ticks[slot] = board.claim_ticks[last];
    board.index.insert(board.jobs[slot].id, slot);
  }
  board.jobs.pop_back();
  board.claim_ticks.pop_back();
}

Job* find_job(JobBoard& board, JobId id) {
  if (board.impl == nullptr || id == 0) {
    return nullptr;
  }
  const std::uint32_t slot = board.impl->index.find(id);
  if (slot == kNoSlot) {
    return nullptr;
  }
  return &board.impl->jobs[slot];
}

// Квадратный регион: Chebyshev-расстояние от центра. radius == 0 по контракту
// означает «вся карта». int32 — чтобы разность int16-координат не переполнилась.
bool in_region(Vec3i target, JobRegion region) noexcept {
  if (region.radius == 0) {
    return true;
  }
  const int radius = static_cast<int>(region.radius);
  const int dx = static_cast<int>(target.x) - static_cast<int>(region.center.x);
  const int dy = static_cast<int>(target.y) - static_cast<int>(region.center.y);
  const int dz = static_cast<int>(target.z) - static_cast<int>(region.center.z);
  return dx >= -radius && dx <= radius && dy >= -radius && dy <= radius && dz >= -radius &&
         dz <= radius;
}

} // namespace

JobBoard::~JobBoard() {
  delete impl;
}

JobBoard::JobBoard(JobBoard&& other) noexcept : impl(other.impl) {
  other.impl = nullptr;
}

JobBoard& JobBoard::operator=(JobBoard&& other) noexcept {
  if (this != &other) {
    delete impl;
    impl = other.impl;
    other.impl = nullptr;
  }
  return *this;
}

JobId JobBoard::create(JobKind kind, Vec3i target) {
  if (impl == nullptr) {
    impl = new Impl();
  }
  // id-пространство uint32: 0 зарезервирован, переполнение практически
  // недостижимо (4.29e9 работ за сессию), но проверяем явно.
  if (impl->next_id == 0) {
    return 0;
  }

  Job job;
  job.id = impl->next_id;
  ++impl->next_id;
  job.kind = kind;
  job.assignee = kNoEntity;
  job.target = target;
  job.work_total = 0;
  job.work_done = 0;
  job.priority = 3; // контрактный default; планировщик уточняет set_priority
  job.filter = 0;

  impl->jobs.push_back(job);
  impl->claim_ticks.push_back(0);
  impl->index.insert(job.id, static_cast<std::uint32_t>(impl->jobs.size() - 1));
  return job.id;
}

bool JobBoard::claim(JobId id, EntityId who) {
  if (who == kNoEntity || impl == nullptr) {
    return false;
  }
  const std::uint32_t slot = impl->index.find(id);
  if (slot == kNoSlot) {
    return false;
  }
  Job& job = impl->jobs[slot];
  if (job.assignee != kNoEntity) {
    return false;
  }
  job.assignee = who;
  impl->claim_ticks[slot] = impl->now;
  return true;
}

void JobBoard::complete(JobId id) {
  if (impl != nullptr) {
    remove_job(*impl, id);
  }
}

void JobBoard::release(JobId id) {
  if (impl == nullptr) {
    return;
  }
  const std::uint32_t slot = impl->index.find(id);
  if (slot == kNoSlot) {
    return;
  }
  impl->jobs[slot].assignee = kNoEntity;
  impl->claim_ticks[slot] = 0;
}

void JobBoard::cancel(JobId id) {
  if (impl != nullptr) {
    remove_job(*impl, id);
  }
}

const Job* JobBoard::get(JobId id) const {
  if (impl == nullptr || id == 0) {
    return nullptr;
  }
  const std::uint32_t slot = impl->index.find(id);
  return slot == kNoSlot ? nullptr : &impl->jobs[slot];
}

void JobBoard::query(JobKind kind, std::uint16_t filter, JobRegion region,
                     std::vector<JobId>& out) const {
  out.clear();
  if (impl == nullptr) {
    return;
  }

  const bool any_kind = kind == JobKind::Count;
  std::vector<std::uint64_t>& scratch = impl->query_scratch;
  scratch.clear();

  for (const Job& job : impl->jobs) {
    if (job.assignee != kNoEntity) {
      continue; // query возвращает только открытые работы
    }
    if (!any_kind && job.kind != kind) {
      continue;
    }
    if (filter != 0 && (job.filter & filter) == 0) {
      continue; // filter == 0 принимает любую работу
    }
    if (!in_region(job.target, region)) {
      continue;
    }
    // Упаковка в uint64 даёт сортировку сразу по (priority, id).
    scratch.push_back((static_cast<std::uint64_t>(job.priority) << 32) |
                      static_cast<std::uint64_t>(job.id));
  }

  std::sort(scratch.begin(), scratch.end());
  out.reserve(scratch.size());
  for (const std::uint64_t key : scratch) {
    out.push_back(static_cast<JobId>(key & 0xFFFFFFFFu));
  }
}

namespace jobs_detail {

bool set_priority(JobBoard& board, JobId id, std::uint8_t priority) {
  Job* job = find_job(board, id);
  if (job == nullptr) {
    return false;
  }
  if (priority < 1) {
    priority = 1;
  } else if (priority > 5) {
    priority = 5;
  }
  job->priority = priority;
  return true;
}

bool set_filter(JobBoard& board, JobId id, std::uint16_t filter) {
  Job* job = find_job(board, id);
  if (job == nullptr) {
    return false;
  }
  job->filter = filter;
  return true;
}

bool claim(JobBoard& board, JobId id, EntityId who) {
  return board.claim(id, who);
}

bool release(JobBoard& board, JobId id) {
  const Job* job = board.get(id);
  if (job == nullptr || job->assignee == kNoEntity) {
    return false;
  }
  board.release(id);
  return true;
}

EntityId claimant(const JobBoard& board, JobId id) {
  const Job* job = board.get(id);
  return job == nullptr ? kNoEntity : job->assignee;
}

void tick_claims(JobBoard& board, Tick now, Tick timeout) {
  if (board.impl == nullptr) {
    return;
  }
  board.impl->now = now;
  std::vector<Job>& jobs = board.impl->jobs;
  std::vector<Tick>& ticks = board.impl->claim_ticks;
  for (std::size_t i = 0; i < jobs.size(); ++i) {
    if (jobs[i].assignee == kNoEntity) {
      continue;
    }
    const Tick claimed_at = ticks[i];
    // now может отставать от claim tick при откате времени — тогда не истекаем.
    if (now >= claimed_at && now - claimed_at >= timeout) {
      jobs[i].assignee = kNoEntity;
      ticks[i] = 0;
    }
  }
}

JobId next_for(JobBoard& board, EntityId who, std::uint16_t filter_mask) {
  (void)who;
  if (board.impl == nullptr) {
    return 0;
  }
  JobId best_id = 0;
  std::uint64_t best_key = 0;
  for (const Job& job : board.impl->jobs) {
    if (job.assignee != kNoEntity) {
      continue; // только открытые работы
    }
    if (filter_mask != 0 && (job.filter & filter_mask) == 0) {
      continue; // 0 принимает любую работу
    }
    const std::uint64_t key =
        (static_cast<std::uint64_t>(job.priority) << 32) | static_cast<std::uint64_t>(job.id);
    if (best_id == 0 || key < best_key) {
      best_key = key;
      best_id = job.id;
    }
  }
  return best_id;
}

} // namespace jobs_detail

} // namespace nd
