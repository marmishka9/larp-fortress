// ---------------------------------------------------------------------------
// src/industry/fluids/fluid_system.cpp — 10 Гц-тик жидкостной сети (M6-FLUIDS-01).
//
// Зона: src/industry/fluids/** (AGENTS.md §2). `FluidSystem` аккумулирует
// реальный dt и запускает шаги строго по 0.1 с (10 Гц), вызывая контрактный
// `PipeNetwork::update`. Это единственное место, где система сама решает,
// когда тикать; sim может дергать `tick()` напрямую при фиксированном шаге.
//
// Сборка: cmake --build build/tasks/M6-FLUIDS-01 --target industry_fluids
// ---------------------------------------------------------------------------

#include "fluids.hpp"

namespace nd {

void FluidSystem::update(float dt_seconds) {
  if (dt_seconds <= 0.0f) {
    return;
  }
  accumulator_ += dt_seconds;
  // Допуск, чтобы накопленные float-ошибки (0.1f) не съедали лишний шаг.
  while (accumulator_ + 1e-5f >= kFluidTickSeconds) {
    net_.update(kFluidTickSeconds);
    accumulator_ -= kFluidTickSeconds;
    ++steps_;
  }
}

void FluidSystem::tick() {
  net_.update(kFluidTickSeconds);
  ++steps_;
}

} // namespace nd
