#include "sim.hpp"

namespace nd {

void register_sim() {
  // TODO(T0.9): планировщик, потребности, настроение и доска работ появятся
  // в M2.
}

// --- JobBoard --------------------------------------------------------------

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

void JobBoard::cancel(JobId id) {
  (void)id;
}

const Job* JobBoard::get(JobId id) const {
  (void)id;
  return nullptr;
}

// --- Scheduler -------------------------------------------------------------

void Scheduler::register_system(SystemDesc desc) {
  (void)desc;
}

void Scheduler::tick(World& world, const Clock& clock) {
  (void)world;
  (void)clock;
}

} // namespace nd
