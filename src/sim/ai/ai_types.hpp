#pragma once

// ---------------------------------------------------------------------------
// src/sim/ai/ai_types.hpp — общие типы utility AI и расписаний (M5-AI-01).
//
// Зона: src/sim/ai/** (AGENTS.md §2). Контракты: include/contracts/sim.hpp,
// include/contracts/core.hpp.
//
// Здесь только чистые данные и constexpr-помощники. Никакого состояния и
// глобальных переменных: всё живёт в объектах UtilityAI/Schedule или
// приходит параметрами.
// ---------------------------------------------------------------------------

#include <array>
#include <cstddef>
#include <cstdint>

#include "contracts/sim.hpp"

namespace nd {

// Действие, которое utility AI выбирает на текущем решении. Порядок значений
// стабилен для replay и одновременно является детерминированным порядком
// перебора, если RNG выключен (jitter == 0) и веса равны.
enum class ActionKind : std::uint8_t {
  Eat = 0,
  Drink = 1,
  Sleep = 2,
  Work = 3,
  Haul = 4,
  Social = 5,
  Idle = 6,
  Count = 7,
};

inline constexpr std::size_t kActionCount = static_cast<std::size_t>(ActionKind::Count);

constexpr const char* action_name(ActionKind action) noexcept {
  switch (action) {
  case ActionKind::Eat:
    return "eat";
  case ActionKind::Drink:
    return "drink";
  case ActionKind::Sleep:
    return "sleep";
  case ActionKind::Work:
    return "work";
  case ActionKind::Haul:
    return "haul";
  case ActionKind::Social:
    return "social";
  case ActionKind::Idle:
    return "idle";
  case ActionKind::Count:
    break;
  }
  return "idle";
}

// Блок личного расписания (docs/SPEC.md §7.3). Alarm — тревога: она
// перекрывает программный блок, не меняя его.
enum class ScheduleBlock : std::uint8_t {
  Sleep = 0,
  Work = 1,
  Rest = 2,
  Alarm = 3,
  Count = 4,
};

inline constexpr std::size_t kScheduleBlockCount = static_cast<std::size_t>(ScheduleBlock::Count);

constexpr const char* schedule_block_name(ScheduleBlock block) noexcept {
  switch (block) {
  case ScheduleBlock::Sleep:
    return "sleep";
  case ScheduleBlock::Work:
    return "work";
  case ScheduleBlock::Rest:
    return "rest";
  case ScheduleBlock::Alarm:
    return "alarm";
  case ScheduleBlock::Count:
    break;
  }
  return "rest";
}

// Навыки жителя в терминах работ. Контракт не фиксирует runtime-компонент
// навыков, поэтому utility AI держит собственное представление: уровень 0..20
// (SkillDef::max_level из data.hpp) на каждый JobKind. 0 = без навыка,
// 20 = максимум. Это значение-представление, а не часть контракта.
struct Skills {
  static constexpr std::uint8_t kMaxLevel = 20;

  std::array<std::uint8_t, static_cast<std::size_t>(JobKind::Count)> levels{};

  std::uint8_t level(JobKind kind) const noexcept {
    const auto index = static_cast<std::size_t>(kind);
    return index < levels.size() ? levels[index] : 0;
  }

  void set_level(JobKind kind, std::uint8_t value) noexcept {
    const auto index = static_cast<std::size_t>(kind);
    if (index < levels.size()) {
      levels[index] = value > kMaxLevel ? kMaxLevel : value;
    }
  }
};

} // namespace nd
