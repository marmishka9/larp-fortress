#pragma once

// ---------------------------------------------------------------------------
// src/sim/ai/schedule.hpp — личное расписание жителя (M5-AI-01).
//
// Зона: src/sim/ai/** (AGENTS.md §2). Контракт: include/contracts/core.hpp
// (Tick, kBaseTickHz). Модель — docs/SPEC.md §7.3: сон, работа, еда, отдых;
// смены и тревоги; приоритеты работ 1..5 и автозамены.
//
// Сутки — 1200 базовых тиков (20 Гц × 60 с, docs/SPEC.md §3): 24 игровых часа
// по 50 тиков. Расписание хранит один блок на час и одинаково для каждого дня;
// конкретный тик выбирается через block_at/effective_block.
//
// Тревога (alarm) — отдельный флаг: она перекрывает программный блок
// (effective_block возвращает Alarm), но не затирает его, поэтому после
// отмены тревоги расписание восстанавливается без перезаписи.
//
// Глобального состояния нет: Schedule — обычный value-type, копируется и
// перемещается как std::array.
// ---------------------------------------------------------------------------

#include <array>
#include <cstdint>

#include "ai_types.hpp"
#include "contracts/core.hpp"

namespace nd {

class Schedule {
public:
  // 20 Гц × 60 реальных секунд = 1200 тиков в игровых сутках.
  static constexpr std::uint32_t kTicksPerDay = kBaseTickHz * 60u;
  static constexpr std::uint32_t kHoursPerDay = 24;
  static constexpr std::uint32_t kTicksPerHour = kTicksPerDay / kHoursPerDay; // 50

  static constexpr std::uint8_t kMinWorkPriority = 1;
  static constexpr std::uint8_t kMaxWorkPriority = 5;

  // Будничный распорядок: сон 22..05, работа 08..16, отдых в остальные часы
  // (docs/SPEC.md §7.3). Тесты и контент могут заменить любой час.
  Schedule() noexcept;

  // Равномерное расписание: все 24 часа — один блок.
  explicit Schedule(ScheduleBlock block) noexcept;

  // Час 0..23; значения вне диапазона игнорируются (set_block) либо
  // заворачиваются по модулю 24 (block_at_hour).
  void set_block(std::uint32_t hour, ScheduleBlock block) noexcept;
  void set_all(ScheduleBlock block) noexcept;

  ScheduleBlock block_at_hour(std::uint32_t hour) const noexcept;
  ScheduleBlock block_at(Tick now) const noexcept;

  // Программный блок с учётом тревоги: Alarm перекрывает block_at.
  ScheduleBlock effective_block(Tick now) const noexcept;

  void set_alarm(bool active) noexcept;
  bool alarm() const noexcept {
    return alarm_;
  }

  // Приоритет работ, которые житель берётся выполнять: 1 (высший) .. 5
  // (низший). Значения вне диапазона зажимаются. По умолчанию 5 — «беру всё».
  void set_work_priority(std::uint8_t priority) noexcept;
  std::uint8_t work_priority() const noexcept {
    return work_priority_;
  }

  bool is_work_time(Tick now) const noexcept;

  // Автозамена, когда работы нет (docs/SPEC.md §7.3: помогать/учиться/отдыхать).
  //   Sleep -> Sleep; Work -> Social; Rest -> Social; Alarm -> Work.
  // Это намерение, а не приказ: UtilityAI всё равно проверяет потребности и
  // наличие работы.
  ActionKind fallback_action(Tick now) const noexcept;

private:
  std::array<ScheduleBlock, kHoursPerDay> blocks_{};
  std::uint8_t work_priority_ = kMaxWorkPriority;
  bool alarm_ = false;
};

static_assert(Schedule::kTicksPerDay == 1200, "Game day is 1200 base ticks");
static_assert(Schedule::kTicksPerHour == 50, "One game hour is 50 base ticks");

} // namespace nd
