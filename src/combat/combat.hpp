#pragma once

// Заглушка модуля combat (T0.9).
//
// Реализует объявления include/contracts/combat.hpp; функции-заглушки
// возвращают пустые значения и не падают. Регистрация в умбрелле —
// src/registry/register_all.cpp.
//
// Зона: src/combat/** (AGENTS.md §2).

#include "contracts/combat.hpp"

namespace nd {

// Регистрирует модуль в умбрелле. Вызывается из register_all().
void register_combat();

} // namespace nd
