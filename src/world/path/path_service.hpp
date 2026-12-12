#pragma once

// ---------------------------------------------------------------------------
// src/world/path/path_service.hpp — admission control + search factory
// (M4-PATH-01).
//
// Zone: src/world/path/** (AGENTS.md §2).
//
// `include/contracts/world.hpp` models a search as an object:
//
//   PathService service;
//   PathRequest request{.from = a, .to = b, .deadline_tick = tick + 40};
//   PathSearch search = service.create(world, request);   // assigns search_id
//   while (!search.done) {
//     PathResult slice = search.step(budget_for_this_tick);
//     if (slice.partial) { /* resume next tick */ }
//   }
//
// The service supplies the stable search_id and owns the admission-control
// clock. `update`/`cancel` and the deadline from the request are observed by
// every slice, so stale requests are dropped without leaking work.
//
// Ownership: the service borrows nothing but the World passed to create();
// searches borrow that World for their lifetime. Both must outlive every
// search created from them. The service is intentionally not thread-safe — one
// scheduler thread owns it (docs/ARCHITECTURE.md §2).
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>

#include "contracts/world.hpp"

namespace nd {

class PathService {
public:
  PathService();
  ~PathService();

  PathService(const PathService&) = delete;
  PathService& operator=(const PathService&) = delete;
  PathService(PathService&& other) noexcept;
  PathService& operator=(PathService&& other) noexcept;

  // Creates a resumable search over `world`. The request's `search_id` is
  // overridden with a fresh id; `priority`, `deadline_tick`, `max_cost`,
  // `agent` and `traffic_class` are stored as-is.
  PathSearch create(World& world, const PathRequest& request);

  // Advances the scheduler clock. Searches whose deadline_tick is nonzero and
  // strictly less than `now` fail on their next step().
  void begin_tick(Tick now);
  Tick tick() const;

  // Marks one search (or every expired one) as cancelled. The next step() of a
  // cancelled search returns a final not-found result (partial == false).
  void cancel(PathSearchId id);
  void cancel_expired();
  bool cancelled(PathSearchId id) const;

  // Admission-control metadata of a live search. Defaults (0) for unknown ids.
  std::uint8_t priority(PathSearchId id) const;
  std::uint32_t deadline(PathSearchId id) const;

  std::size_t active_searches() const;
  PathSearchId last_assigned() const;

private:
  struct Impl;
  Impl* impl_ = nullptr;
};

} // namespace nd
