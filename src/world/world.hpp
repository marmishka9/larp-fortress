#pragma once

// Заглушка модуля world (T0.9).
//
// Реализует объявления include/contracts/world.hpp; функции-заглушки
// возвращают пустые значения и не падают. Регистрация в умбрелле —
// src/registry/register_all.cpp.
//
// Зона: src/world/** (AGENTS.md §2).

#include "contracts/world.hpp"

namespace nd {

// Регистрирует модуль в умбрелле. Вызывается из register_all().
void register_world();

} // namespace nd
