#pragma once

// ---------------------------------------------------------------------------
// contracts/core.hpp
// Stability: FROZEN (see docs/CONTRACTS.md §1.1). Changes require an
// architect task and a restart of all dependent tasks with a new baseline.
//
// Conventions used by every contract header:
//   * units are SI: metres, kilograms, seconds, kelvin, watts, joules, pascals;
//   * tile/item temperature storage is deci-kelvin (see temperature_dk);
//   * strings appear only at boundaries (def loading, UI, save/load);
//   * hot paths use DefId/TagId (stable uint16 ids from the registry);
//   * no exceptions in the tick; failures are returned as values;
//   * shared state is owned by the caller, contracts borrow pointers.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// EntityId is entt::entity (EnTT is header-only). EnTT is header-only and is vendored by the
// build (T0.6). While it is absent the contract falls back to uint32_t so the
// headers still compile standalone; every translation unit in one build must
// use the same variant.
#if defined(__has_include)
#if __has_include(<entt/entt.hpp>)
#include <entt/entt.hpp>
#define ND_CONTRACTS_HAVE_ENTT 1
#endif
#endif

#ifndef ND_CONTRACTS_HAVE_ENTT
#define ND_CONTRACTS_HAVE_ENTT 0
#endif

namespace nd {

#if ND_CONTRACTS_HAVE_ENTT
using EntityId = entt::entity;
#else
// EnTT приходит через FetchContent (cmake/NeonDepthsDependencies.cmake) и цель
// neon_deps. Fallback нужен только для standalone-проверки заголовков
// (clang++ -fsyntax-only без EnTT). В реальной сборке включайте
// -DND_CONTRACTS_STRICT, чтобы поймать рассинхрон EntityId между TU.
#if defined(ND_CONTRACTS_STRICT) && !defined(ND_CONTRACTS_HAVE_ENTT)
#error "EnTT required: include <entt/entt.hpp> or link neon_deps"
#endif
// a plain uint32_t, the same representation as entt::entity.
using EntityId = std::uint32_t;
#endif

using DefId = std::uint16_t; // stable def id inside the loaded def set
using Tick = std::uint64_t;  // simulation tick counter (20 Hz base)
using JobId = std::uint32_t;
using TagId = std::uint16_t;
using BodyPlanId = std::uint16_t;
using BodyPartId = std::uint16_t;
using FactionId = std::uint16_t;
using SkillId = std::uint16_t;
using SignalId = std::uint16_t;

// Base simulation frequency. All SystemRate intervals are expressed in ticks
// of this clock (docs/SPEC.md §3).
inline constexpr std::uint32_t kBaseTickHz = 20;

// Registry id 0 is reserved "none". Def keys are strings only at the boundary.
inline constexpr DefId kInvalidDef = 0;

// Sentinel entity; never dereference. For entt::entity this is entt::null.
inline constexpr EntityId kNoEntity = static_cast<EntityId>(0xFFFFFFFFu);

// Integer tile coordinates (tile units). Right-handed, +z is up.
struct Vec3i {
  std::int16_t x = 0;
  std::int16_t y = 0;
  std::int16_t z = 0;
};

// Sub-tile / screen-space offset in tiles (not pixels). 1.0 == one tile.
struct Vec2f {
  float x = 0.0f;
  float y = 0.0f;
};

// Continuous world-space offset in tiles (projectiles, effects).
struct Vec3f {
  float x = 0.0f;
  float y = 0.0f;
  float z = 0.0f;
};

// ---------------------------------------------------------------------------
// Archive — the only serialization primitive.
//
// Ownership:
//   * writing == true: the archive OWNS `storage` and appends to it. Modules
//     call field()/string() and then hand `storage` to save::SaveWriter.
//   * writing == false: the archive OWNS the already-read byte buffer (moved in
//     from save::FrozenSnapshot) and reads from it sequentially.
//   * `position` is the cursor; in write mode it equals storage.size().
// The format is native-endian, versioned by SaveHeader::version; modules write
// and read their fields symmetrically. `Archive` must not be shared between
// threads.
struct Archive {
  bool writing = false;
  std::vector<std::byte> storage;
  std::size_t position = 0;

  void bytes(void* data, std::size_t size);
  template <class T> void field(T& value) {
    bytes(&value, sizeof(T));
  }
  void string(std::string& value);
};

// Deterministic PRNG. One instance per system; not thread-safe.
struct Rng {
  std::uint64_t state = 0;

  std::uint32_t next_u32();
  float next_float();        // [0.0, 1.0)
  int range(int lo, int hi); // inclusive on both ends
};

// Event ids. Core owns 1..999; each module gets a documented range from 1000
// upwards so ids stay stable between save/replay tooling and mocks.
enum class EventId : std::uint16_t {
  None = 0,
  TickBegin = 1,
  TickEnd = 2,
  SaveRequested = 3,
  LoadCompleted = 4,
};

// Synchronous, tick-scoped event bus.
//
// Ordering/lifetime contract:
//   * publish() copies payload into the tick arena; the pointer is valid until
//     the tick barrier ends, never across ticks;
//   * handlers run on the publisher's thread; handlers must not publish into
//     the same EventId recursively;
//   * `owner` is borrowed and must outlive the subscription (or be removed with
//     unsubscribe()).
struct EventBus {
  using Handler = void (*)(void* owner, const void* payload, std::size_t size);

  void publish(EventId id, const void* payload, std::size_t size);
  void subscribe(EventId id, void* owner, Handler fn);
  void unsubscribe(EventId id, void* owner);

  template <class T> void publish(EventId id, const T& payload) {
    publish(id, &payload, sizeof(T));
  }
};

// Scheduler priority; High runs first at a barrier.
enum class TaskPriority : std::uint8_t {
  High = 0,
  Normal = 1,
  Low = 2,
};

// A schedulable unit of work. `context` is owned by the scheduler/task pool
// and is never null when invoked. The function must not block or throw.
using TaskFn = void (*)(void* context);

struct TaskPool {
  // Fire-and-forget submission; the context variant is the one used by
  // Scheduler. wait_all() waits for every submitted task of the pool.
  void submit(TaskFn fn, TaskPriority prio = TaskPriority::Normal);
  void submit(TaskFn fn, void* context, TaskPriority prio = TaskPriority::Normal);
  void wait_all();
};

// System frequency, expressed relative to kBaseTickHz (20 Hz).
enum class SystemRate : std::uint8_t {
  Hz20 = 0,  // every tick
  Hz10 = 1,  // every 2 ticks
  Hz4 = 2,   // every 5 ticks
  Hz1 = 3,   // every 20 ticks
  HzHalf = 4 // every 40 ticks
};

constexpr std::uint32_t system_rate_interval_ticks(SystemRate rate) noexcept {
  switch (rate) {
  case SystemRate::Hz20:
    return 1;
  case SystemRate::Hz10:
    return 2;
  case SystemRate::Hz4:
    return 5;
  case SystemRate::Hz1:
    return 20;
  case SystemRate::HzHalf:
    return 40;
  }
  return kBaseTickHz;
}

constexpr float system_rate_hz(SystemRate rate) noexcept {
  switch (rate) {
  case SystemRate::Hz20:
    return 20.0f;
  case SystemRate::Hz10:
    return 10.0f;
  case SystemRate::Hz4:
    return 4.0f;
  case SystemRate::Hz1:
    return 1.0f;
  case SystemRate::HzHalf:
    return 0.5f;
  }
  return 20.0f;
}

// Declared data access of a system, used for race checking and for scheduling.
// `components` holds sorted, unique component type ids assigned by the ECS
// adapter. The set itself owns its storage.
struct AccessSet {
  std::vector<std::uint32_t> components;

  bool contains(std::uint32_t component) const noexcept;
};

// Game clock. 1 day = 1200 ticks at 20 Hz (~60 s at x1), 28 days per month,
// 12 months per year (docs/SPEC.md §3).
struct Clock {
  Tick tick = 0;
  std::uint32_t tick_in_day = 0; // 0..1199
  std::uint32_t day = 1;         // 1..28
  std::uint32_t month = 1;       // 1..12
  std::uint32_t year = 1;
};

} // namespace nd
