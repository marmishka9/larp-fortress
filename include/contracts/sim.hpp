#pragma once

// ---------------------------------------------------------------------------
// contracts/sim.hpp
// Stability: PROVISIONAL until the M2 gate (docs/CONTRACTS.md §1.1).
//
// Scheduler, needs, mood and the job board. sim does not reach into industry
// internals: it uses industry.hpp contracts and events.
//
// Stateful sim subsystems (JobBoard, Scheduler) expose an opaque Impl handle;
// the implementation lives in src/sim and is never visible here.
// ---------------------------------------------------------------------------

#include <array>
#include <cstdint>
#include <vector>

#include "contracts/core.hpp"
#include "contracts/data.hpp"
#include "contracts/world.hpp"

namespace nd {

// Need scale: 0 = empty, 255 = full. Field order MUST match NeedKind.
struct Needs {
  std::uint8_t hunger = 255;
  std::uint8_t thirst = 255;
  std::uint8_t sleep = 255;
  std::uint8_t comfort = 255;
  std::uint8_t hygiene = 255;
  std::uint8_t social = 255;
  std::uint8_t fun = 255;
  std::uint8_t safety = 255;
};
static_assert(sizeof(Needs) == 8, "Needs is one byte per NeedKind slot");

struct Mood {
  std::int16_t stress = 0; // 0..100
  std::int16_t mood = 0;   // -100..100
};

// 50 personality facets and 12 values (docs/SPEC.md §6.2). The order is
// defined by the data registry; values are 0..255.
struct Personality {
  std::array<std::uint8_t, 50> facets{};
  std::array<std::uint8_t, 12> values{};
};

struct Thought {
  DefId id = 0;
  std::int16_t weight = 0;
  Tick expires_tick = 0;
  EntityId about = kNoEntity; // subject of the thought, may be kNoEntity
};

// Stable job kinds; append before Count, never renumber.
enum class JobKind : std::uint16_t {
  Dig = 0,
  Chop = 1,
  Build = 2,
  Deconstruct = 3,
  Smooth = 4,
  Haul = 5,
  Clean = 6,
  Cook = 7,
  Farm = 8,
  Craft = 9,
  Repair = 10,
  Medical = 11,
  Train = 12,
  Patrol = 13,
  Guard = 14,
  Study = 15,
  Rest = 16,
  Count = 17, // also used as "any kind" in queries
};

// Square tile region for job queries. radius == 0 means "unbounded" (whole
// world); callers that want a single tile set radius == 0 and check target.
struct JobRegion {
  Vec3i center{};
  std::uint16_t radius = 0; // tiles; Chebyshev distance from center
};

// `work_total`/`work_done` are abstract work units (one unit is one second of
// unskilled work). `priority` is 1 (highest) .. 5 (lowest). `filter` is a
// module-defined bit/def mask; 0 = accept any.
struct Job {
  JobId id = 0;
  JobKind kind = JobKind::Dig;
  EntityId assignee = kNoEntity;
  Vec3i target{};
  std::uint32_t work_total = 0;
  std::uint32_t work_done = 0;
  std::uint8_t priority = 3;
  std::uint16_t filter = 0;
};

// Job board state lives behind `impl`.
//
// Claim lifecycle: create -> (query) -> claim -> complete | release | cancel.
//   * claim(id, who) assigns an unclaimed job; false if already taken;
//   * release(id) drops the assignee and returns the job to the open pool
//     WITHOUT completing it (e.g. the worker was interrupted);
//   * complete(id) finishes and removes the job;
//   * cancel(id) discards an open/claimed job.
// query() returns matching OPEN (assignee == kNoEntity) jobs sorted by
// (priority, id); `kind == JobKind::Count` matches all kinds.
struct JobBoard {
  struct Impl;
  Impl* impl = nullptr;

  JobBoard() noexcept = default;
  ~JobBoard();
  JobBoard(const JobBoard&) = delete;
  JobBoard& operator=(const JobBoard&) = delete;
  JobBoard(JobBoard&& other) noexcept;
  JobBoard& operator=(JobBoard&& other) noexcept;

  JobId create(JobKind kind, Vec3i target);
  bool claim(JobId id, EntityId who);
  void complete(JobId id);
  void release(JobId id);
  void cancel(JobId id);
  const Job* get(JobId id) const;

  // Appends matching open jobs to `out`; `out` is cleared first.
  void query(JobKind kind, std::uint16_t filter, JobRegion region, std::vector<JobId>& out) const;
};

// Per-invocation context handed to every system. All pointers are borrowed and
// valid only for the duration of the call. `dt` is the wall/game-time step
// since the previous invocation of THIS system (1 / system_rate_hz(rate)), in
// seconds; `speed` is the current simulation speed multiplier (1, 2, 4, 8).
struct SystemContext {
  World* world = nullptr;
  Registry* registry = nullptr; // immutable def registry (read-only use)
  EventBus* events = nullptr;
  TaskPool* tasks = nullptr;
  Rng* rng = nullptr; // per-system deterministic RNG
  Clock clock{};
  float dt = 0.0f; // seconds since the previous call of this system
  int speed = 1;   // 1, 2, 4, 8
};

// A system entry point. `user` is the borrowed pointer from SystemDesc::user,
// passed back unchanged; systems cast it to their own state type (usually the
// module-owned system object). Must not block or throw.
using SystemFn = void (*)(SystemContext& ctx, void* user);

// A registered system. `budget_ms` is wall-time per invocation and
// `max_cpu_ms` its total CPU share per tick (docs/PERFORMANCE.md §2).
// `read`/`write` are used for race checking and parallel scheduling.
struct SystemDesc {
  const char* name = nullptr;
  SystemRate rate = SystemRate::Hz20;
  float budget_ms = 0.0f;
  float max_cpu_ms = 0.0f;
  AccessSet read;
  AccessSet write;
  SystemFn fn = nullptr;
  void* user = nullptr; // borrowed; handed back to fn on every invocation
};

// Tick scheduler. Owns the system table, the task graph and rate phase offsets
// behind `impl`. tick() is called once per base tick (20 Hz) by the sim loop.
struct Scheduler {
  struct Impl;
  Impl* impl = nullptr;

  Scheduler() noexcept = default;
  ~Scheduler();
  Scheduler(const Scheduler&) = delete;
  Scheduler& operator=(const Scheduler&) = delete;
  Scheduler(Scheduler&& other) noexcept;
  Scheduler& operator=(Scheduler&& other) noexcept;

  void register_system(SystemDesc desc);
  void tick(SystemContext& ctx);
};

} // namespace nd
