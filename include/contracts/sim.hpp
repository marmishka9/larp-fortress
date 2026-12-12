#pragma once

// ---------------------------------------------------------------------------
// contracts/sim.hpp
// Stability: FROZEN (docs/CONTRACTS.md §1.1).
//
// Scheduler, needs, mood and the job board. sim does not reach into industry
// internals: it uses industry.hpp contracts and events.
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
  std::int16_t stress = 0;  // 0..100
  std::int16_t mood = 0;    // -100..100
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
  EntityId about = kNoEntity;  // subject of the thought, may be kNoEntity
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
  Count = 17,
};

// `work_total`/`work_done` are abstract work units (one unit is one second of
// unskilled work). `priority` is 1 (highest) .. 5 (lowest).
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

struct JobBoard {
  JobId create(JobKind kind, Vec3i target);
  bool claim(JobId id, EntityId who);
  void complete(JobId id);
  void cancel(JobId id);
  const Job* get(JobId id) const;
};

// A registered system. `budget_ms` is wall-time per invocation and
// `max_cpu_ms` its total CPU share per tick (docs/PERFORMANCE.md §2).
// `read`/`write` are used for race checking and parallel scheduling.
// `fn` is invoked with a scheduler-owned context pointer and must not block.
struct SystemDesc {
  const char* name = nullptr;
  SystemRate rate = SystemRate::Hz20;
  float budget_ms = 0.0f;
  float max_cpu_ms = 0.0f;
  AccessSet read;
  AccessSet write;
  TaskFn fn = nullptr;
};

struct Scheduler {
  void register_system(SystemDesc desc);
  void tick(World& world, const Clock& clock);
};

}  // namespace nd
