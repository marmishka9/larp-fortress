// ---------------------------------------------------------------------------
// src/industry/logic/logic_system.cpp — система логики 4 Гц (M6-LOGIC-01).
//
// Зона: src/industry/logic/** (AGENTS.md §2). LogicSystem владеет одной
// сетью сигналов (SignalNetwork::Impl) и вызывает её оценку ровно раз в
// kLogicTickSeconds (0.25 с), накапливая входной dt. Контрактный handle
// отдаётся через network().
// ---------------------------------------------------------------------------

#include "logic.hpp"

namespace nd {

void LogicSystem::step() {
  impl_.update(kLogicTickSeconds);
  ++steps_;
}

bool LogicSystem::tick(float dt_seconds) {
  if (!(dt_seconds > 0.0f)) {
    return false;
  }

  accumulator_ += dt_seconds;
  bool ran = false;
  while (accumulator_ + 1e-6f >= kLogicTickSeconds) {
    accumulator_ -= kLogicTickSeconds;
    step();
    ran = true;
  }
  return ran;
}

} // namespace nd
