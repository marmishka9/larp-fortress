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

// --- Захват работ (M30-JOBS-02) -------------------------------------------
//
// Владение хранится в непрозрачном Impl доски. `claim` эксклюзивен: занятую
// другим или уже удалённую работу получить нельзя. `release` снимает владельца
// и возвращает работу в открытый пул. `tick_claims` истекает захваты, которые
// держатся дольше `timeout` тиков после захвата (claim tick пишется текущим
// `now`, который обновляет `tick_claims`). `next_for` выбирает лучшую открытую
// работу по паре (priority, id) среди подходящих под `filter_mask`; 0 — нет.

// false — работа не найдена, уже занята или `who == kNoEntity`.
bool claim(JobBoard& board, JobId id, EntityId who);

// true — захват снят; false — работа не найдена или не была занята.
bool release(JobBoard& board, JobId id);

// Владелец работы; kNoEntity, если работа свободна или не найдена.
EntityId claimant(const JobBoard& board, JobId id);

// Обновляет текущий tick и освобождает захваты, прожившие >= timeout тиков.
// timeout == 0 освобождает все захваты немедленно.
void tick_claims(JobBoard& board, Tick now, Tick timeout);

// Лучшая открытая работа по (priority, id) с учётом `filter_mask`
// (0 = любая маска); 0, если подходящих работ нет. Захват не выполняет.
JobId next_for(JobBoard& board, EntityId who, std::uint16_t filter_mask);

} // namespace jobs_detail
} // namespace nd
