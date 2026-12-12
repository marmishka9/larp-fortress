#pragma once

// Заглушка модуля industry (T0.9).
//
// Реализует объявления include/contracts/industry.hpp; функции-заглушки
// возвращают пустые значения и не падают. Регистрация в умбрелле —
// src/registry/register_all.cpp.
//
// Зона: src/industry/** (AGENTS.md §2).

#include "contracts/industry.hpp"

namespace nd {

// Регистрирует модуль в умбрелле. Вызывается из register_all().
void register_industry();

} // namespace nd
