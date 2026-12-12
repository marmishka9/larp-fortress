#pragma once

// Заглушка модуля economy (T0.9).
//
// Реализует объявления include/contracts/economy.hpp; функции-заглушки
// возвращают пустые значения и не падают. Регистрация в умбрелле —
// src/registry/register_all.cpp.
//
// Зона: src/economy/** (AGENTS.md §2).

#include "contracts/economy.hpp"

namespace nd {

// Регистрирует модуль в умбрелле. Вызывается из register_all().
void register_economy();

} // namespace nd
