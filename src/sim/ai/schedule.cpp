// src/sim/ai/schedule.cpp — личное расписание жителя (M5-AI-01).
//
// Зона: src/sim/ai/** (AGENTS.md §2). Модель и контракт — в schedule.hpp.
//
// Формулы:
//   hour(now) = (now % 1200) / 50
//   effective_block(now) = alarm ? Alarm : blocks_[hour(now)]
//   fallback: Sleep -> Sleep, Work -> Social, Rest -> Social, Alarm -> Work
//
// Никаких аллокаций и глобального состояния: blocks_ — std::array из 24
// значений, все операции — O(1).

#include "schedule.hpp"

namespace nd {

Schedule::Schedule() noexcept {
  // 22, 23, 0..5 — сон (8 часов); 8..16 — работа (9 часов); остальное отдых.
  set_all(ScheduleBlock::Rest);
  set_block(22, ScheduleBlock::Sleep);
  set_block(23, ScheduleBlock::Sleep);
  for (std::uint32_t hour = 0; hour <= 5; ++hour) {
    set_block(hour, ScheduleBlock::Sleep);
  }
  for (std::uint32_t hour = 8; hour <= 16; ++hour) {
    set_block(hour, ScheduleBlock::Work);
  }
}

Schedule::Schedule(ScheduleBlock block) noexcept {
  set_all(block);
}

void Schedule::set_block(std::uint32_t hour, ScheduleBlock block) noexcept {
  if (hour < kHoursPerDay) {
    blocks_[hour] = block;
  }
}

void Schedule::set_all(ScheduleBlock block) noexcept {
  blocks_.fill(block);
}

ScheduleBlock Schedule::block_at_hour(std::uint32_t hour) const noexcept {
  // Некорректный час (>= 24) заворачивается, чтобы block_at был определён на
  // любом тике, включая отрицательные/переполненные значения.
  return blocks_[hour % kHoursPerDay];
}

ScheduleBlock Schedule::block_at(Tick now) const noexcept {
  const std::uint32_t tick_in_day = static_cast<std::uint32_t>(now % kTicksPerDay);
  return block_at_hour(tick_in_day / kTicksPerHour);
}

ScheduleBlock Schedule::effective_block(Tick now) const noexcept {
  return alarm_ ? ScheduleBlock::Alarm : block_at(now);
}

void Schedule::set_alarm(bool active) noexcept {
  alarm_ = active;
}

void Schedule::set_work_priority(std::uint8_t priority) noexcept {
  if (priority < kMinWorkPriority) {
    work_priority_ = kMinWorkPriority;
  } else if (priority > kMaxWorkPriority) {
    work_priority_ = kMaxWorkPriority;
  } else {
    work_priority_ = priority;
  }
}

bool Schedule::is_work_time(Tick now) const noexcept {
  return effective_block(now) == ScheduleBlock::Work;
}

ActionKind Schedule::fallback_action(Tick now) const noexcept {
  switch (effective_block(now)) {
  case ScheduleBlock::Sleep:
    return ActionKind::Sleep;
  case ScheduleBlock::Work:
    // Работы нет — идти помогать/учиться/отдыхать (docs/SPEC.md §7.3).
    return ActionKind::Social;
  case ScheduleBlock::Rest:
    return ActionKind::Social;
  case ScheduleBlock::Alarm:
    // Тревога: намерение — работа/охрана; UtilityAI проверит наличие работы.
    return ActionKind::Work;
  case ScheduleBlock::Count:
    break;
  }
  return ActionKind::Idle;
}

} // namespace nd
