#pragma once

// ---------------------------------------------------------------------------
// contracts/core.hpp
// Stability: PROVISIONAL until the M2 gate (docs/CONTRACTS.md §1.1).
// After the M2 gate this header is frozen; changing it then requires an
// architect task and a restart of every dependent task with a new baseline.
//
// Conventions used by every contract header:
//   * units are SI: metres, kilograms, seconds, kelvin, watts, joules, pascals;
//   * storage coordinates are integer tiles (Vec3i) and sub-tile offsets in
//     tiles (Vec2f); physics/ballistics use Vec3f in METRES (see
//     world.hpp kTileSizeX/Y/Z for the tile <-> metre conversion);
//   * tile/item temperature storage is deci-kelvin (temperature_dk);
//   * strings appear only at boundaries (def loading, UI, save/load);
//   * hot paths use DefId/TagId (stable uint16 ids from the registry);
//   * no exceptions in the tick; failures are returned as values;
//   * shared state is owned by the caller, contracts borrow pointers;
//   * stateful subsystems expose an opaque Impl handle (pointer to a
//     forward-declared type, never defined in contract headers). The owner
//     allocates it in its own src/<module> zone; the contract only carries a
//     non-owning `Impl* impl = nullptr`.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// EnTT is a hard dependency: it arrives through FetchContent and the neon_deps
// interface target (cmake/NeonDepthsDependencies.cmake). EntityId is always
// entt::entity; there is no uint32_t fallback and no __has_include switch.
#include <entt/entt.hpp>

namespace nd {

// Entity handle with generation/version bits owned by EnTT. Do not persist it
// as-is; long-lived data stores the raw numeric value and re-validates it
// against the registry before use.
using EntityId = entt::entity;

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

// Canonical "no entity" sentinel == entt::null. Never dereference.
inline constexpr EntityId kNoEntity = entt::null;

// ---------------------------------------------------------------------------
// Coordinates and units
//
// Two coordinate spaces exist and MUST NOT be mixed:
//   * STORAGE: Vec3i tile indices + Vec2f sub-tile offsets measured in tiles
//     (1.0f == one tile). Tiles are 2.0 x 2.0 x 2.5 m (world.hpp).
//   * PHYSICS: Vec3f in metres and metres/second (movement, projectiles).
// Systems convert at the boundary with world.hpp kTileSizeX/Y/Z.
// ---------------------------------------------------------------------------

// Integer tile coordinates. Right-handed, +z is up.
struct Vec3i {
  std::int16_t x = 0;
  std::int16_t y = 0;
  std::int16_t z = 0;
};

// Sub-tile / screen-space offset in TILES (not pixels). 1.0 == one tile.
struct Vec2f {
  float x = 0.0f;
  float y = 0.0f;
};

// Continuous PHYSICS-space vector in METRES (positions) or metres/second
// (velocities). Never store this as a tile coordinate.
struct Vec3f {
  float x = 0.0f;
  float y = 0.0f;
  float z = 0.0f;
};

// ---------------------------------------------------------------------------
// Temperature units (single source of truth for the whole engine)
//
// Storage is std::uint16_t deci-kelvin everywhere (Tile, Item, WorldCell).
// Conversion to K / °C happens only at the JSON/UI/debug boundary. The
// `kelvin`/`celsius` floats inside MaterialDef are def-side boundary values and
// are not tile storage.
// ---------------------------------------------------------------------------

inline constexpr double kKelvinPerDeciKelvin = 0.1;

// Sentinel for "temperature not tracked" (e.g. an item that never entered the
// thermal simulation). 0xFFFF is reserved and is NOT a valid reading.
inline constexpr std::uint16_t kInvalidTemperatureDk = 0xFFFF;
// Largest valid stored temperature; kept one below the sentinel so
// "unset" is always distinguishable from "very hot".
inline constexpr std::uint16_t kMaxTemperatureDk = 0xFFFE; // 6553.4 K
// 20.0 °C, the default for freshly created tiles and new items.
inline constexpr std::uint16_t kRoomTemperatureDk = 2932; // 293.2 K

constexpr double dk_to_kelvin(std::uint16_t temperature_dk) noexcept {
  return static_cast<double>(temperature_dk) * kKelvinPerDeciKelvin;
}

constexpr std::uint16_t kelvin_to_dk(double kelvin) noexcept {
  if (!(kelvin > 0.0)) { // also rejects NaN
    return 0;
  }
  const double scaled = kelvin * 10.0 + 0.5;
  return scaled >= static_cast<double>(kMaxTemperatureDk) ? kMaxTemperatureDk
                                                          : static_cast<std::uint16_t>(scaled);
}

// ---------------------------------------------------------------------------
// Archive — the only serialization primitive.
//
// Ownership:
//   * writing == true: the archive OWNS `storage` and appends to it. Modules
//     call field()/string() and then hand `storage` to save::SaveWriter.
//   * writing == false: the archive OWNS the already-read byte buffer (moved in
//     from save::FrozenSnapshot) and reads from it sequentially.
//   * `position` is the cursor; in write mode it equals storage.size().
// Failure handling is by value, not exception: an out-of-bounds read/write
// sets `failed`; callers check ok() after a block and discard the record.
// Endianness: every module payload starts with kArchiveEndianTag written as a
// native uint32. A reader that sees the byte-swapped value rejects the save;
// there is no cross-endian migration in v1.
// `Archive` must not be shared between threads.
// ---------------------------------------------------------------------------

inline constexpr std::uint32_t kArchiveEndianTag = 0x01020304u;

struct Archive {
  bool writing = false;
  bool failed = false; // sticky; set on any out-of-bounds access
  std::vector<std::byte> storage;
  std::size_t position = 0;

  void bytes(void* data, std::size_t size);
  template <class T> void field(T& value) {
    bytes(&value, sizeof(T));
  }
  void string(std::string& value);

  bool ok() const noexcept {
    return !failed;
  }

  // True if `count` more bytes can be read/written without crossing the end of
  // the current buffer. Call before a bulk read to keep parsing safe.
  bool bounds(std::size_t count) const noexcept {
    const std::size_t pos = position <= storage.size() ? position : storage.size();
    return count <= storage.size() - pos;
  }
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

// Tick-scoped event bus with per-thread arenas and a barrier dispatch.
//
// Model (docs/ARCHITECTURE.md §2):
//   * publish() copies the payload into the CALLING THREAD's arena; payloads
//     live until the end of the current tick and are never stored across ticks;
//   * subscribe()/unsubscribe() are registration-time operations performed
//     before the tick starts (or at a barrier), not from inside handlers;
//   * dispatch() is called once per tick at the barrier: it merges every
//     thread arena into tick order and invokes handlers on the dispatching
//     (scheduler) thread, never on the publisher's thread;
//   * handlers must not publish into the same EventId they are handling and
//     must copy data they intend to keep past the dispatch.
// `owner` is borrowed and must outlive the subscription (or be removed with
// unsubscribe()). The bus owns its state through `impl`.
struct EventBus {
  struct Impl;
  Impl* impl = nullptr;

  EventBus() noexcept = default;
  ~EventBus();
  EventBus(const EventBus&) = delete;
  EventBus& operator=(const EventBus&) = delete;
  EventBus(EventBus&& other) noexcept;
  EventBus& operator=(EventBus&& other) noexcept;

  using Handler = void (*)(void* owner, const void* payload, std::size_t size);

  void publish(EventId id, const void* payload, std::size_t size);
  void subscribe(EventId id, void* owner, Handler fn);
  void unsubscribe(EventId id, void* owner);
  void dispatch(); // barrier: merge thread arenas and run handlers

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

// Worker pool. Owns threads/queues behind `impl`.
struct TaskPool {
  struct Impl;
  Impl* impl = nullptr;

  TaskPool() noexcept = default;
  explicit TaskPool(unsigned worker_count); // 0 = hardware default, clamped
  ~TaskPool();
  TaskPool(const TaskPool&) = delete;
  TaskPool& operator=(const TaskPool&) = delete;
  TaskPool(TaskPool&& other) noexcept;
  TaskPool& operator=(TaskPool&& other) noexcept;

  // Fire-and-forget submission; the context variant is the one used by
  // Scheduler. wait_all() waits for every submitted task of the pool.
  void submit(TaskFn fn, TaskPriority prio = TaskPriority::Normal);
  void submit(TaskFn fn, void* context, TaskPriority prio = TaskPriority::Normal);
  void wait_all();
};

// System frequency, expressed relative to kBaseTickHz (20 Hz). Values are part
// of any serialized descriptor; append before the end, never renumber.
enum class SystemRate : std::uint8_t {
  Hz20 = 0,   // every tick (movement, combat, projectiles, items, belts)
  Hz10 = 1,   // every 2 ticks (fluids, pressure)
  Hz4 = 2,    // every 5 ticks (power grid, logic)
  Hz1 = 3,    // every 20 ticks (temperature, gas, light, needs)
  HzHalf = 4, // every 40 ticks (emotions, relationships, AI planning)
  Hz2 = 5,    // every 10 ticks (work, hauling, construction — docs/SPEC.md §3)
  HzTenth = 6 // every 200 ticks (plants and animals — docs/SPEC.md §3)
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
  case SystemRate::Hz2:
    return 10;
  case SystemRate::HzTenth:
    return 200;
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
  case SystemRate::Hz2:
    return 2.0f;
  case SystemRate::HzTenth:
    return 0.1f;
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
