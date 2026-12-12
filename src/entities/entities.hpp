#pragma once

// Заглушка модуля entities (T0.9).
//
// Реализует объявления include/contracts/entities.hpp; функции-заглушки
// возвращают пустые значения и не падают. Регистрация в умбрелле —
// src/registry/register_all.cpp.
//
// Зона: src/entities/** (AGENTS.md §2).

#include "contracts/entities.hpp"

namespace nd {

// Регистрирует модуль в умбрелле. Вызывается из register_all().
void register_entities();

} // namespace nd
