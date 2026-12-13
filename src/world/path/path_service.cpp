// src/world/path/path_service.cpp — admission control, search factory, path
// cache and region-tier switches (M4-PATH-01, cache/hierarchy from M4-PATH-02).
//
// Zone: src/world/path/** (AGENTS.md §2).

#include "path_service.hpp"

#include <memory>

#include "path_cache.hpp"
#include "path_internal.hpp"

namespace nd {

struct PathService::Impl {
  std::shared_ptr<path::ScheduleState> state = std::make_shared<path::ScheduleState>();
  // Shared with every search created here, so a search that outlives the
  // service can still store its result.
  std::shared_ptr<path::PathCache> cache =
      std::make_shared<path::PathCache>(path::kDefaultPathCacheCapacity);
  bool hierarchical = true;
};

PathService::PathService() : impl_(new Impl()) {}

PathService::~PathService() {
  delete impl_;
}

PathService::PathService(PathService&& other) noexcept : impl_(other.impl_) {
  other.impl_ = nullptr;
}

PathService& PathService::operator=(PathService&& other) noexcept {
  if (this != &other) {
    delete impl_;
    impl_ = other.impl_;
    other.impl_ = nullptr;
  }
  return *this;
}

PathSearch PathService::create(World& world, const PathRequest& request) {
  if (impl_ == nullptr) {
    impl_ = new Impl();
  }
  const std::shared_ptr<path::ScheduleState> state = impl_->state;

  PathSearch search;
  auto* impl = new PathSearch::Impl(world);
  impl->request = request;
  impl->request.search_id = state->allocate(request.priority, request.deadline_tick);
  impl->schedule = state;
  impl->cache = impl_->cache;
  impl->hierarchical = impl_->hierarchical;
  impl->cache_key =
      path::CacheKey{request.from, request.to, request.max_cost, request.traffic_class};

  if (impl->cache != nullptr) {
    const PathResult* hit = impl->cache->find(world, impl->cache_key);
    if (hit != nullptr) {
      // Pre-fill: the first step() releases this path unless the request has
      // expired or was cancelled in the meantime.
      impl->prepopulated = true;
      impl->cached = *hit;
      impl->cache_stored = true;
    }
  }

  search.impl = impl;
  search.search_id = impl->request.search_id;
  return search;
}

void PathService::begin_tick(Tick now) {
  if (impl_ != nullptr) {
    impl_->state->now = now;
  }
}

Tick PathService::tick() const {
  return impl_ != nullptr ? impl_->state->now : 0;
}

void PathService::cancel(PathSearchId id) {
  if (impl_ != nullptr) {
    impl_->state->cancel(id);
  }
}

bool PathService::cancelled(PathSearchId id) const {
  return impl_ != nullptr && impl_->state->is_cancelled(id);
}

void PathService::cancel_expired() {
  if (impl_ == nullptr) {
    return;
  }
  const path::ScheduleState& state = *impl_->state;
  // Copy ids first: cancel() mutates the cancelled list but not records.
  std::vector<PathSearchId> expired;
  for (const path::SearchRecord& record : state.records) {
    if (record.deadline_tick != 0 && state.now > static_cast<Tick>(record.deadline_tick)) {
      expired.push_back(record.id);
    }
  }
  for (PathSearchId id : expired) {
    impl_->state->cancel(id);
  }
}

std::uint8_t PathService::priority(PathSearchId id) const {
  if (impl_ == nullptr) {
    return 0;
  }
  const path::SearchRecord* record = impl_->state->find(id);
  return record != nullptr ? record->priority : 0;
}

std::uint32_t PathService::deadline(PathSearchId id) const {
  if (impl_ == nullptr) {
    return 0;
  }
  const path::SearchRecord* record = impl_->state->find(id);
  return record != nullptr ? record->deadline_tick : 0;
}

std::size_t PathService::active_searches() const {
  return impl_ != nullptr ? impl_->state->records.size() : 0;
}

PathSearchId PathService::last_assigned() const {
  return impl_ != nullptr ? impl_->state->last_id : kInvalidPathSearch;
}

void PathService::set_path_cache_capacity(std::size_t entries) {
  if (impl_ == nullptr) {
    impl_ = new Impl();
  }
  impl_->cache->set_capacity(entries);
}

std::size_t PathService::path_cache_capacity() const {
  return impl_ != nullptr ? impl_->cache->capacity() : 0;
}

std::size_t PathService::path_cache_size() const {
  return impl_ != nullptr ? impl_->cache->size() : 0;
}

std::size_t PathService::path_cache_hits() const {
  return impl_ != nullptr ? impl_->cache->hits() : 0;
}

std::size_t PathService::path_cache_misses() const {
  return impl_ != nullptr ? impl_->cache->misses() : 0;
}

std::size_t PathService::path_cache_evictions() const {
  return impl_ != nullptr ? impl_->cache->evictions() : 0;
}

void PathService::clear_path_cache() {
  if (impl_ != nullptr) {
    impl_->cache->clear();
  }
}

void PathService::set_hierarchy_enabled(bool enabled) {
  if (impl_ == nullptr) {
    impl_ = new Impl();
  }
  impl_->hierarchical = enabled;
}

bool PathService::hierarchy_enabled() const {
  return impl_ == nullptr || impl_->hierarchical;
}

std::size_t PathService::region_routes() const {
  return impl_ != nullptr ? impl_->state->region_routes : 0;
}

std::size_t PathService::chunk_routes() const {
  return impl_ != nullptr ? impl_->state->chunk_routes : 0;
}

} // namespace nd
