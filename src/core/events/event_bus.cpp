#include "contracts/core.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <vector>

namespace nd {
namespace {

// Payloads are guaranteed to satisfy std::max_align_t, the strongest
// fundamental alignment. Blocks come from operator new[], which returns
// max_align_t-aligned storage, and every record starts at a multiple of
// kMaxAlignment inside its block.
constexpr std::size_t kMaxAlignment = alignof(std::max_align_t);

// One arena block. Large payloads get a dedicated block of exactly their
// aligned size; ordinary payloads share blocks of kBlockCapacity bytes.
constexpr std::size_t kBlockCapacity = 64u * 1024u;

// EventId is uint16_t; the subscription table is indexed directly by id so
// dispatch never has to look up a hash map on the hot path.
constexpr std::size_t kEventIdCount = 1u << 16u;

// Small per-thread cache of (bus tag -> arena) entries. A simulation thread
// publishes into one bus, so the hit rate is effectively 100%; the array also
// covers alternating between a handful of buses without allocating.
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
  const void* payload = nullptr;
  std::size_t size = 0;
};

// A per-thread arena. Only the owning thread appends records; the dispatching
// thread swaps the two buffers at the barrier, so payloads stay alive until the
// end of dispatch() and publishing from a handler only affects the next tick.
struct Arena {
  Arena() {
    blocks_.push_back(std::make_unique<Block>(kBlockCapacity));
  }

  Arena(const Arena&) = delete;
  Arena& operator=(const Arena&) = delete;

  void push(EventId id, const void* payload, std::size_t size) {
    void* destination = allocate(size);
    if (size != 0) {
      std::memcpy(destination, payload, size);
    }
    records_.push_back(Record{id, destination, size});
  }

  // Barrier start: detach the records/blocks of the tick being dispatched.
  void begin_dispatch() {
    records_.swap(dispatching_records_);
    blocks_.swap(dispatching_blocks_);
  }

  // Barrier end: all handlers have run, so payloads may be recycled. Keep one
  // empty block as the write cursor and return the rest to the spare pool so a
  // steady-state tick does not allocate.
  void end_dispatch() {
    dispatching_records_.clear();

    std::unique_ptr<Block> write_block;
    for (std::unique_ptr<Block>& block : dispatching_blocks_) {
      block->used = 0;
      if (!write_block && block->capacity >= kBlockCapacity) {
        write_block = std::move(block);
      } else {
        spare_.push_back(std::move(block));
      }
    }
    dispatching_blocks_.clear();

    if (write_block) {
      blocks_.push_back(std::move(write_block));
    } else if (blocks_.empty()) {
      std::unique_ptr<Block> block = take_spare(kBlockCapacity);
      if (!block) {
        block = std::make_unique<Block>(kBlockCapacity);
      }
      blocks_.push_back(std::move(block));
    }
  }

  std::vector<Record> records_;
  std::vector<Record> dispatching_records_;
  std::vector<std::unique_ptr<Block>> blocks_;
  std::vector<std::unique_ptr<Block>> dispatching_blocks_;

private:
  // Returns max_align_t-aligned storage for `size` bytes. Fast path is the
  // current cursor block; the spare pool is consulted only when it is full.
  void* allocate(std::size_t size) {
    const std::size_t needed = align_up(size, kMaxAlignment);
    if (!blocks_.empty()) {
      Block& block = *blocks_.back();
      const std::size_t offset = align_up(block.used, kMaxAlignment);
      if (needed <= block.capacity - offset) {
        void* result = block.data.get() + offset;
        block.used = offset + needed;
        return result;
      }
    }

    const std::size_t capacity = needed > kBlockCapacity ? needed : kBlockCapacity;
    std::unique_ptr<Block> block = take_spare(capacity);
    if (!block) {
      block = std::make_unique<Block>(capacity);
    }
    blocks_.push_back(std::move(block));

    Block& fresh = *blocks_.back();
    fresh.used = needed;
    return fresh.data.get();
  }

  std::unique_ptr<Block> take_spare(std::size_t min_capacity) {
    for (std::size_t index = spare_.size(); index-- > 0;) {
      if (spare_[index]->capacity >= min_capacity) {
        std::unique_ptr<Block> block = std::move(spare_[index]);
        spare_.erase(spare_.begin() + static_cast<std::ptrdiff_t>(index));
        block->used = 0;
        return block;
      }
    }
    return nullptr;
  }

  // Recycled blocks available for reuse. Owned here so an arena never grows
  // past the peak block count of a steady-state tick.
  std::vector<std::unique_ptr<Block>> spare_;
};

struct Subscription {
  void* owner = nullptr;
  EventBus::Handler fn = nullptr;
};

} // namespace

// Owned state behind the contract handle. `arenas_mutex` guards the arena
// list and the barrier swap; `subscriptions_mutex` guards subscribe() and
// unsubscribe(). publish() never takes either lock on the arena fast path:
// the thread-local cache already points at the caller's arena.
struct EventBus::Impl {
  std::uint64_t tag = 0;
  std::mutex arenas_mutex;
  std::vector<std::unique_ptr<Arena>> arenas;
  // Stable snapshot of the arenas being dispatched. Reused every tick so the
  // barrier does not allocate; handlers that register a new publisher only
  // affect the next dispatch.
  std::vector<Arena*> dispatching;
  std::mutex subscriptions_mutex;
  std::unique_ptr<std::vector<Subscription>[]> subscribers;
};

namespace {

std::mutex& bus_init_mutex() {
  static std::mutex mutex;
  return mutex;
}

// Each Impl gets a process-wide unique tag. A thread caches (tag, arena) and
// ignores stale entries left behind by a destroyed bus, whose address may be
// reused for a new one.
std::uint64_t next_bus_tag() {
  static std::atomic<std::uint64_t> counter{0};
  return counter.fetch_add(1, std::memory_order_relaxed) + 1u;
}

EventBus::Impl* load_impl(EventBus& bus) {
  return std::atomic_ref<EventBus::Impl*>(bus.impl).load(std::memory_order_acquire);
}

void store_impl(EventBus& bus, EventBus::Impl* impl) {
  std::atomic_ref<EventBus::Impl*>(bus.impl).store(impl, std::memory_order_release);
}

EventBus::Impl* ensure_impl(EventBus& bus) {
  EventBus::Impl* impl = load_impl(bus);
  if (impl) {
    return impl;
  }

  std::lock_guard<std::mutex> lock(bus_init_mutex());
  impl = load_impl(bus);
  if (!impl) {
    impl = new EventBus::Impl();
    impl->tag = next_bus_tag();
    store_impl(bus, impl);
  }
  return impl;
}

struct ThreadCacheEntry {
  std::uint64_t tag = 0;
  Arena* arena = nullptr;
};

thread_local ThreadCacheEntry g_thread_cache[kThreadCacheSize];
thread_local std::size_t g_thread_cache_next = 0;

Arena* acquire_arena(EventBus::Impl* impl) {
  for (const ThreadCacheEntry& entry : g_thread_cache) {
    if (entry.arena != nullptr && entry.tag == impl->tag) {
      return entry.arena;
    }
  }

  std::lock_guard<std::mutex> lock(impl->arenas_mutex);
  impl->arenas.push_back(std::make_unique<Arena>());
  Arena* arena = impl->arenas.back().get();

  ThreadCacheEntry& slot = g_thread_cache[g_thread_cache_next];
  g_thread_cache_next = (g_thread_cache_next + 1u) % kThreadCacheSize;
  slot.tag = impl->tag;
  slot.arena = arena;
  return arena;
}

} // namespace

EventBus::~EventBus() {
  Impl* impl = load_impl(*this);
  store_impl(*this, nullptr);
  delete impl;
}

EventBus::EventBus(EventBus&& other) noexcept {
  Impl* impl = load_impl(other);
  store_impl(other, nullptr);
  store_impl(*this, impl);
}

EventBus& EventBus::operator=(EventBus&& other) noexcept {
  if (this != &other) {
    Impl* impl = load_impl(other);
    store_impl(other, nullptr);
    Impl* previous = load_impl(*this);
    store_impl(*this, impl);
    delete previous;
  }
  return *this;
}

void EventBus::publish(EventId id, const void* payload, std::size_t size) {
  // A null payload with a non-zero size is a caller bug; dropping it keeps the
  // tick free of crashes without inventing data.
  if (size != 0 && payload == nullptr) {
    return;
  }

  Impl* impl = load_impl(*this);
  if (!impl) {
    impl = ensure_impl(*this);
  }
  acquire_arena(impl)->push(id, payload, size);
}

void EventBus::subscribe(EventId id, void* owner, Handler fn) {
  if (!fn) {
    return;
  }

  Impl* impl = ensure_impl(*this);
  std::lock_guard<std::mutex> lock(impl->subscriptions_mutex);
  if (!impl->subscribers) {
    impl->subscribers = std::make_unique<std::vector<Subscription>[]>(kEventIdCount);
  }
  impl->subscribers[static_cast<std::size_t>(id)].push_back(Subscription{owner, fn});
}

void EventBus::unsubscribe(EventId id, void* owner) {
  Impl* impl = load_impl(*this);
  if (!impl) {
    return;
  }

  std::lock_guard<std::mutex> lock(impl->subscriptions_mutex);
  if (!impl->subscribers) {
    return;
  }
  std::vector<Subscription>& subscriptions = impl->subscribers[static_cast<std::size_t>(id)];
  std::size_t kept = 0;
  for (std::size_t index = 0; index < subscriptions.size(); ++index) {
    if (subscriptions[index].owner != owner) {
      if (kept != index) {
        subscriptions[kept] = subscriptions[index];
      }
      ++kept;
    }
  }
  subscriptions.resize(kept);
}

void EventBus::dispatch() {
  Impl* impl = load_impl(*this);
  if (!impl) {
    return;
  }

  // Barrier start: detach every arena's tick under the arena lock and snapshot
  // the Arena pointers. Publishing during dispatch appends to the now-empty
  // active buffers and therefore targets the next dispatch, never the records
  // being iterated.
  {
    std::lock_guard<std::mutex> lock(impl->arenas_mutex);
    impl->dispatching.clear();
    impl->dispatching.reserve(impl->arenas.size());
    for (const std::unique_ptr<Arena>& arena : impl->arenas) {
      arena->begin_dispatch();
      impl->dispatching.push_back(arena.get());
    }
  }

  // Merge order: arenas in registration order, records in publication order
  // inside each arena. There is no global total order across threads; this is
  // the documented tick-level merge.
  const std::vector<Subscription>* table = impl->subscribers.get();
  if (table != nullptr) {
    for (Arena* arena : impl->dispatching) {
      for (const Record& record : arena->dispatching_records_) {
        const std::size_t index = static_cast<std::size_t>(record.id);
        if (index >= kEventIdCount) {
          continue;
        }
        for (const Subscription& subscription : table[index]) {
          subscription.fn(subscription.owner, record.payload, record.size);
        }
      }
    }
  }

  // Handlers are done, so every detached payload is dead. Recycle the blocks
  // and drop the records; a steady-state tick keeps its capacity.
  for (Arena* arena : impl->dispatching) {
    arena->end_dispatch();
  }
}

} // namespace nd
