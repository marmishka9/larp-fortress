#include "event_journal.hpp"

#include <atomic>
#include <cstring>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace nd {
namespace {

// Payloads align to std::max_align_t; blocks come from operator new[], so every
// record start is aligned after align_up().
constexpr std::size_t kMaxAlignment = alignof(std::max_align_t);

// Ordinary payloads share blocks of kBlockCapacity; a larger payload gets a
// dedicated block of exactly its aligned size, like EventBus arenas.
constexpr std::size_t kBlockCapacity = 64u * 1024u;

// Small per-thread cache of (journal tag -> arena). A simulation thread records
// into one journal, so the hit rate is effectively 100%; the array also covers
// alternating between a few journals without locking.
constexpr std::size_t kThreadCacheSize = 8u;

constexpr std::size_t align_up(std::size_t value, std::size_t alignment) noexcept {
  return (value + alignment - 1u) & ~(alignment - 1u);
}

struct Block {
  explicit Block(std::size_t block_capacity)
      : data(new std::byte[block_capacity]), capacity(block_capacity) {}

  Block(const Block&) = delete;
  Block& operator=(const Block&) = delete;

  std::unique_ptr<std::byte[]> data;
  std::size_t capacity;
  std::size_t used = 0;
};

struct Record {
  EventId id = EventId::None;
  std::size_t size = 0;
  const void* payload = nullptr;
};

// One per recording thread. Only the owning thread appends, and the append path
// never allocates once the block list has reached its steady-state size.
struct Arena {
  explicit Arena(EventJournal::ArenaId arena_id) : id(arena_id) {
    blocks_.push_back(std::make_unique<Block>(kBlockCapacity));
  }

  Arena(const Arena&) = delete;
  Arena& operator=(const Arena&) = delete;

  void append(EventId id, const void* payload, std::size_t size) {
    void* destination = allocate(size);
    if (size != 0) {
      std::memcpy(destination, payload, size);
    }
    records_.push_back(Record{id, size, destination});
  }

  // Barrier: drop the records of the finished tick, rewind every block cursor.
  // Blocks, their capacity and the records vector capacity are kept, so the
  // next tick reuses the same storage instead of growing the arena.
  void reset() noexcept {
    records_.clear();
    for (const std::unique_ptr<Block>& block : blocks_) {
      block->used = 0;
    }
    write_index_ = 0;
    used_bytes_ = 0;
  }

  EventJournal::ArenaId id;
  std::vector<Record> records_;
  std::vector<std::unique_ptr<Block>> blocks_;
  std::size_t write_index_ = 0;
  std::size_t used_bytes_ = 0;

private:
  // Returns max_align_t-aligned storage for `size` bytes. Walks existing blocks
  // from the current write cursor; only when every block is exhausted does it
  // append a new one, so capacity tracks the peak tick and never the tick count.
  void* allocate(std::size_t size) {
    const std::size_t needed = align_up(size, kMaxAlignment);
    while (write_index_ < blocks_.size()) {
      Block& block = *blocks_[write_index_];
      const std::size_t offset = align_up(block.used, kMaxAlignment);
      if (needed <= block.capacity - offset) {
        block.used = offset + needed;
        used_bytes_ += needed;
        return block.data.get() + offset;
      }
      ++write_index_;
    }

    const std::size_t capacity = needed > kBlockCapacity ? needed : kBlockCapacity;
    blocks_.push_back(std::make_unique<Block>(capacity));
    write_index_ = blocks_.size() - 1u;

    Block& fresh = *blocks_.back();
    fresh.used = needed;
    used_bytes_ += needed;
    return fresh.data.get();
  }
};

} // namespace

// Owned state behind the handle. `arenas_mutex` guards creation of a thread's
// arena and explicit record_in() growth; record() touches an existing arena
// without locking.
struct EventJournal::Impl {
  std::uint64_t tag = 0;
  std::mutex arenas_mutex;
  std::vector<std::unique_ptr<Arena>> arenas;
};

namespace {

// Each Impl gets a process-wide unique tag. A thread caches (tag, arena) and
// ignores stale entries left behind by a destroyed journal, whose address may
// be reused for a new one.
std::uint64_t next_journal_tag() {
  static std::atomic<std::uint64_t> counter{0};
  return counter.fetch_add(1u, std::memory_order_relaxed) + 1u;
}

struct ThreadCacheEntry {
  std::uint64_t tag = 0;
  Arena* arena = nullptr;
};

thread_local ThreadCacheEntry g_journal_cache[kThreadCacheSize];
thread_local std::size_t g_journal_cache_next = 0;

Arena* acquire_arena(EventJournal::Impl* impl) {
  for (const ThreadCacheEntry& entry : g_journal_cache) {
    if (entry.arena != nullptr && entry.tag == impl->tag) {
      return entry.arena;
    }
  }

  std::lock_guard<std::mutex> lock(impl->arenas_mutex);
  impl->arenas.push_back(
      std::make_unique<Arena>(static_cast<EventJournal::ArenaId>(impl->arenas.size())));
  Arena* arena = impl->arenas.back().get();

  ThreadCacheEntry& slot = g_journal_cache[g_journal_cache_next];
  g_journal_cache_next = (g_journal_cache_next + 1u) % kThreadCacheSize;
  slot.tag = impl->tag;
  slot.arena = arena;
  return arena;
}

} // namespace

EventJournal::EventJournal() : impl_(new Impl()) {
  impl_->tag = next_journal_tag();
}

EventJournal::~EventJournal() {
  delete impl_;
}

EventJournal::EventJournal(EventJournal&& other) noexcept
    : impl_(std::exchange(other.impl_, nullptr)) {}

EventJournal& EventJournal::operator=(EventJournal&& other) noexcept {
  if (this != &other) {
    Impl* previous = impl_;
    impl_ = std::exchange(other.impl_, nullptr);
    delete previous;
  }
  return *this;
}

void EventJournal::record(EventId id, const void* payload, std::size_t size) {
  // A null payload with a non-zero size is a caller bug; dropping it matches
  // EventBus::publish and keeps the tick free of crashes.
  if (size != 0 && payload == nullptr) {
    return;
  }
  // A moved-from journal is inert and records nothing.
  if (impl_ == nullptr) {
    return;
  }
  acquire_arena(impl_)->append(id, payload, size);
}

void EventJournal::record_in(ArenaId arena, EventId id, const void* payload, std::size_t size) {
  if (size != 0 && payload == nullptr) {
    return;
  }
  if (impl_ == nullptr || arena == kNoArena) {
    return;
  }

  std::lock_guard<std::mutex> lock(impl_->arenas_mutex);
  while (impl_->arenas.size() <= static_cast<std::size_t>(arena)) {
    const auto next = static_cast<ArenaId>(impl_->arenas.size());
    impl_->arenas.push_back(std::make_unique<Arena>(next));
  }
  impl_->arenas[static_cast<std::size_t>(arena)]->append(id, payload, size);
}

std::size_t EventJournal::replay(void* owner, ReplayHandler fn) const {
  if (impl_ == nullptr || fn == nullptr) {
    return 0;
  }

  // Arena order is registration order, which is exactly EventBus's tick merge;
  // the per-arena record vector is publication order.
  std::size_t delivered = 0;
  for (const std::unique_ptr<Arena>& arena : impl_->arenas) {
    for (const Record& record : arena->records_) {
      fn(owner, record.id, record.payload, record.size);
      ++delivered;
    }
  }
  return delivered;
}

std::size_t EventJournal::replay_into(EventBus& bus) const {
  if (impl_ == nullptr) {
    return 0;
  }

  // Replaying from one thread puts every event into one bus arena, so the
  // following dispatch() delivers them in exactly the order visited here.
  std::size_t delivered = 0;
  for (const std::unique_ptr<Arena>& arena : impl_->arenas) {
    for (const Record& record : arena->records_) {
      bus.publish(record.id, record.payload, record.size);
      ++delivered;
    }
  }
  return delivered;
}

void EventJournal::clear() noexcept {
  if (impl_ == nullptr) {
    return;
  }
  for (const std::unique_ptr<Arena>& arena : impl_->arenas) {
    arena->reset();
  }
}

std::size_t EventJournal::size() const noexcept {
  if (impl_ == nullptr) {
    return 0;
  }
  std::size_t total = 0;
  for (const std::unique_ptr<Arena>& arena : impl_->arenas) {
    total += arena->records_.size();
  }
  return total;
}

std::size_t EventJournal::arena_count() const noexcept {
  return impl_ == nullptr ? 0 : impl_->arenas.size();
}

std::size_t EventJournal::capacity_bytes() const noexcept {
  if (impl_ == nullptr) {
    return 0;
  }
  std::size_t total = 0;
  for (const std::unique_ptr<Arena>& arena : impl_->arenas) {
    for (const std::unique_ptr<Block>& block : arena->blocks_) {
      total += block->capacity;
    }
  }
  return total;
}

std::size_t EventJournal::used_bytes() const noexcept {
  if (impl_ == nullptr) {
    return 0;
  }
  std::size_t total = 0;
  for (const std::unique_ptr<Arena>& arena : impl_->arenas) {
    total += arena->used_bytes_;
  }
  return total;
}

} // namespace nd
