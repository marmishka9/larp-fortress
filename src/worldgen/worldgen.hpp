#pragma once

// Заглушка модуля worldgen (T0.9).
//
// Реализует объявления include/contracts/worldgen.hpp; функции-заглушки
// возвращают пустые значения и не падают. Регистрация в умбрелле —
// src/registry/register_all.cpp.
//
// Зона: src/worldgen/** (AGENTS.md §2).

#include "contracts/worldgen.hpp"

namespace nd {

// Регистрирует модуль в умбрелле. Вызывается из register_all().
void register_worldgen();

} // namespace nd
