#include "sim.hpp"

namespace nd {

// T0.9 stub, переписан под контракт v0.1. Доска работ переехала в
// src/sim/jobs/** (M4-JOBS-01); здесь остаются планировщик и регистрация.

struct Scheduler::Impl {};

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
  // TODO(M4): планировщик, потребности и настроение. Доска работ — M4-JOBS-01.
}

} // namespace nd
