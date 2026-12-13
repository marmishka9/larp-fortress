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
// M4-PATH-02 adds the result cache and the region tier behind the same API:
//   * `create()` first consults a bounded LRU cache keyed by the request
//     geometry (from/to/max_cost/traffic_class). A hit returns a search that
//     already holds the finished path, so the first step() is final — no
//     contract signature changes. A hit is still subject to deadline and
//     cancellation, and entries are dropped as soon as the chunk versions or
//     dirty bits inside their bounding box change (path_cache.hpp);
//   * a finished, non-cancelled search stores its result, so repeated requests
//     cost a hash-free lookup instead of a full A*;
//   * the macro corridor may now start at a region tier (64^3 tiles per region)
//     before the chunk tier; `set_hierarchy_enabled(false)` restores the flat
//     M4-PATH-01 behaviour for A/B measurement.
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

  // --- path cache (M4-PATH-02) ---------------------------------------------
  // Capacity in entries; 0 disables the cache. Shrinking keeps the most
  // recently used entries. Default: path::kDefaultPathCacheCapacity (64).
  void set_path_cache_capacity(std::size_t entries);
  std::size_t path_cache_capacity() const;
  std::size_t path_cache_size() const;
  std::size_t path_cache_hits() const;
  std::size_t path_cache_misses() const;
  std::size_t path_cache_evictions() const;
  // Drops every entry; counters keep accumulating. Call this after mutating
  // tiles without World::mark_dirty() or Chunk::version bumps.
  void clear_path_cache();

  // --- region tier (M4-PATH-02) --------------------------------------------
  // Region-first macro corridor (on by default). Disabling it keeps the
  // M4-PATH-01 chunk corridor and is intended for A/B measurement.
  void set_hierarchy_enabled(bool enabled);
  bool hierarchy_enabled() const;
  // Cumulative diagnostics: macro corridors produced by the region tier and by
  // the flat chunk tier.
  std::size_t region_routes() const;
  std::size_t chunk_routes() const;

private:
  struct Impl;
  Impl* impl_ = nullptr;
};

} // namespace nd
