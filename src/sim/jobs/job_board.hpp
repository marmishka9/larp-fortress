#pragma once

// ---------------------------------------------------------------------------
// src/sim/jobs/job_board.hpp — внутренний интерфейс доски работ (M4-JOBS-01).
//
// Зона: src/sim/jobs/** (AGENTS.md §2). Контракт: include/contracts/sim.hpp.
//
// Здесь нет определения `JobBoard::Impl`: оно живёт только в job_board.cpp,
// поэтому контракт остаётся непрозрачным. Этот заголовок объявляет служебные
// функции модуля (НЕ часть замороженного контракта), которыми пользуются
// системы sim и тесты зоны.
//
// Зачем они нужны: контрактный `create(kind, target)` не принимает priority и
// filter, а доске работ нужны приоритеты 1..5 и маска filter. Пока контракт не
// расширен (см. contract_request в отчёте задачи), эти функции правят уже
// созданную работу. Когда `create` получит параметры, обёртки исчезнут без
// изменения публичного API контракта.
// ---------------------------------------------------------------------------

#include <cstdint>

#include "contracts/sim.hpp"

namespace nd {
namespace jobs_detail {

// Приоритет 1 (высший) .. 5 (низший); значения вне диапазона зажимаются.
// false — работа с таким id не найдена.
bool set_priority(JobBoard& board, JobId id, std::uint8_t priority);

// Маска filter работы (0 = «принимаю любую»). false — работа не найдена.
bool set_filter(JobBoard& board, JobId id, std::uint16_t filter);

} // namespace jobs_detail
} // namespace nd
