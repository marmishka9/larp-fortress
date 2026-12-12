#pragma once

// Заглушка модуля save (T0.9).
//
// Реализует объявления include/contracts/save.hpp; функции-заглушки
// возвращают пустые значения и не падают. Регистрация в умбрелле —
// src/registry/register_all.cpp.
//
// Зона: src/save/** (AGENTS.md §2).

#include "contracts/save.hpp"

namespace nd {

// Регистрирует модуль в умбрелле. Вызывается из register_all().
void register_save();

} // namespace nd
