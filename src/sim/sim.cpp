#include "sim.hpp"

namespace nd {

// T0.9 stub, переписан под контракт v0.1. Доска и планировщик появятся в M1/M4.
struct JobBoard::Impl {};
struct Scheduler::Impl {};

JobBoard::~JobBoard() {
  delete impl;
}

JobBoard::JobBoard(JobBoard&& other) noexcept : impl(other.impl) {
  other.impl = nullptr;
}

JobBoard& JobBoard::operator=(JobBoard&& other) noexcept {
  if (this != &other) {
    delete impl;
    impl = other.impl;
    other.impl = nullptr;
  }
  return *this;
}

JobId JobBoard::create(JobKind kind, Vec3i target) {
  (void)kind;
  (void)target;
  return 0;
}

bool JobBoard::claim(JobId id, EntityId who) {
  (void)id;
  (void)who;
  return false;
}

void JobBoard::complete(JobId id) {
  (void)id;
}

void JobBoard::release(JobId id) {
  (void)id;
}

void JobBoard::cancel(JobId id) {
  (void)id;
}

const Job* JobBoard::get(JobId id) const {
  (void)id;
  return nullptr;
}

void JobBoard::query(JobKind kind, std::uint16_t filter, JobRegion region,
                     std::vector<JobId>& out) const {
  (void)kind;
  (void)filter;
  (void)region;
  out.clear();
}

Scheduler::~Scheduler() {
  delete impl;
}

Scheduler::Scheduler(Scheduler&& other) noexcept : impl(other.impl) {
  other.impl = nullptr;
}

Scheduler& Scheduler::operator=(Scheduler&& other) noexcept {
  if (this != &other) {
    delete impl;
    impl = other.impl;
    other.impl = nullptr;
  }
  return *this;
}

void Scheduler::register_system(SystemDesc desc) {
  (void)desc;
}

void Scheduler::tick(SystemContext& ctx) {
  (void)ctx;
}

void register_sim() {
  // TODO(M4): планировщик, потребности, настроение и доска работ.
}

} // namespace nd
