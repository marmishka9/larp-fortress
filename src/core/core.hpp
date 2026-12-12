#pragma once

// Заглушка модуля core (T0.9).
//
// Реализует объявления include/contracts/core.hpp; функции-заглушки
// возвращают пустые значения и не падают. Регистрация в умбрелле —
// src/registry/register_all.cpp.
//
// Зона: src/core/** (AGENTS.md §2).

#include "contracts/core.hpp"

namespace nd {

// Регистрирует модуль в умбрелле. Вызывается из register_all().
void register_core();

} // namespace nd
