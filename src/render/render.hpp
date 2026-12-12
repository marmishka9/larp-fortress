#pragma once

// Заглушка модуля render (T0.9).
//
// Реализует объявления include/contracts/render.hpp; функции-заглушки
// возвращают пустые значения и не падают. Регистрация в умбрелле —
// src/registry/register_all.cpp.
//
// Зона: src/render/** (AGENTS.md §2).

#include "contracts/render.hpp"

namespace nd {

// Регистрирует модуль в умбрелле. Вызывается из register_all().
void register_render();

} // namespace nd
