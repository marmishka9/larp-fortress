#pragma once

// Заглушка модуля data (T0.9).
//
// Реализует объявления include/contracts/data.hpp; функции-заглушки
// возвращают пустые значения и не падают. Регистрация в умбрелле —
// src/registry/register_all.cpp.
//
// Зона: src/data/** (AGENTS.md §2).

#include "contracts/data.hpp"

namespace nd {

// Регистрирует модуль в умбрелле. Вызывается из register_all().
void register_data();

} // namespace nd
