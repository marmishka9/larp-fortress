#pragma once

// Заглушка модуля sim (T0.9).
//
// Реализует объявления include/contracts/sim.hpp; функции-заглушки
// возвращают пустые значения и не падают. Регистрация в умбрелле —
// src/registry/register_all.cpp.
//
// Зона: src/sim/** (AGENTS.md §2).

#include "contracts/sim.hpp"

namespace nd {

// Регистрирует модуль в умбрелле. Вызывается из register_all().
void register_sim();

} // namespace nd
