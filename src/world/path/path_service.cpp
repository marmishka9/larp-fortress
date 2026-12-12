// src/world/path/path_service.cpp — admission control and search factory
// (M4-PATH-01).
//
// Zone: src/world/path/** (AGENTS.md §2).

#include "path_service.hpp"

#include <memory>

#include "path_internal.hpp"

namespace nd {

struct PathService::Impl {
  std::shared_ptr<path::ScheduleState> state = std::make_shared<path::ScheduleState>();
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

} // namespace nd
