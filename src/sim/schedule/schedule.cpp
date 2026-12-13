// src/sim/schedule/schedule.cpp — суточные расписания и смены (M5-SCHEDULE-01).
//
// Зона: src/sim/schedule/** (AGENTS.md §2). Модель и контракт — в
// schedule_types.hpp.
//
// Формулы:
//   hour(minute) = normalize(minute) / 60, normalize — по модулю 1440;
//   duration(block) = (end - start + 1440) % 1440, где 0 — пустой блок;
//   кэш часа h = активность последнего по индексу слота блока, покрывающего h;
//   покрытие суток = число часов, покрытых хотя бы одним блоком, × 60.
//
// Никаких аллокаций в запросах и глобального состояния: кэш из 24 значений
// пересобирается только при изменении блоков (set_block/remove/clear/apply).

#include "schedule_types.hpp"

#include <cstring>

namespace nd {
namespace schedule {

namespace {

constexpr ScheduleBlock kEmptyBlock{};

// Часы смен по docs/SPEC.md §7.3. Дневная и вечерняя смены различаются окном
// работы; ночная ещё и повышает приоритет сна.
constexpr std::uint8_t kDayWorkStart = 8;
constexpr std::uint8_t kDayWorkEnd = 17;
constexpr std::uint8_t kEveningWorkStart = 16;
constexpr std::uint8_t kEveningWorkEnd = 24;
constexpr std::uint8_t kNightWorkStart = 22;
constexpr std::uint8_t kNightWorkEnd = 6;

int wrap_hour(int hour) noexcept {
  int wrapped = hour % kHoursPerDay;
  if (wrapped < 0) {
    wrapped += kHoursPerDay;
  }
  return wrapped;
}

int wrap_minute(int day_minute) noexcept {
  int minute = day_minute % kMinutesPerDay;
  if (minute < 0) {
    minute += kMinutesPerDay;
  }
  return minute;
}

// Сколько блоков покрывают начало часа h.
int blocks_covering_hour(const std::array<ScheduleBlock, kMaxBlocks>& blocks, int hour) noexcept {
  const int minute = hour * kMinutesPerHour;
  int covering = 0;
  for (const ScheduleBlock& block : blocks) {
    if (!block.empty() && block.contains_minute(minute)) {
      ++covering;
    }
  }
  return covering;
}

void set_day_priorities(ActivityPriorities& priorities) noexcept {
  priorities.set_priority(ScheduleActivity::Work, 1);
  priorities.set_priority(ScheduleActivity::Eat, 2);
  priorities.set_priority(ScheduleActivity::Leisure, 3);
  priorities.set_priority(ScheduleActivity::Sleep, 4);
  priorities.set_priority(ScheduleActivity::Idle, 5);
}

void set_night_priorities(ActivityPriorities& priorities) noexcept {
  priorities.set_priority(ScheduleActivity::Work, 1);
  priorities.set_priority(ScheduleActivity::Eat, 2);
  priorities.set_priority(ScheduleActivity::Sleep, 3);
  priorities.set_priority(ScheduleActivity::Leisure, 4);
  priorities.set_priority(ScheduleActivity::Idle, 5);
}

} // namespace

ShiftProfile shift_profile(Shift shift) noexcept {
  if (!is_valid_shift(shift)) {
    shift = Shift::Day;
  }

  ShiftProfile profile;
  profile.shift = shift;
  switch (shift) {
  case Shift::Day:
    profile.work_start_hour = kDayWorkStart;
    profile.work_end_hour = kDayWorkEnd;
    set_day_priorities(profile.priorities);
    break;
  case Shift::Evening:
    profile.work_start_hour = kEveningWorkStart;
    profile.work_end_hour = kEveningWorkEnd;
    // Вечерняя смена отличается окном, а не порядком активностей: вечером те
    // же сон/работа/еда/отдых, что и днём.
    set_day_priorities(profile.priorities);
    break;
  case Shift::Night:
    profile.work_start_hour = kNightWorkStart;
    profile.work_end_hour = kNightWorkEnd;
    // Ночная смена: сон важнее отдыха (он выпадает на светлое время), но
    // работа в окне смены по-прежнему задаётся блоком расписания.
    set_night_priorities(profile.priorities);
    break;
  case Shift::Count:
    break;
  }
  return profile;
}

int season_work_offset_hours(SeasonMask season) noexcept {
  constexpr SeasonMask kSummer = static_cast<SeasonMask>(SeasonFlag::Summer);
  constexpr SeasonMask kWinter = static_cast<SeasonMask>(SeasonFlag::Winter);
  // Комбинация сезонов (или пустая маска) не даёт однозначной поправки.
  if (season == kSummer) {
    return -1;
  }
  if (season == kWinter) {
    return 1;
  }
  return 0;
}

ShiftWindow shift_window(Shift shift, SeasonMask season) noexcept {
  const ShiftProfile profile = shift_profile(shift);
  const int duration = (static_cast<int>(profile.work_end_hour) -
                        static_cast<int>(profile.work_start_hour) + kHoursPerDay) %
                       kHoursPerDay;
  const int start =
      wrap_hour(static_cast<int>(profile.work_start_hour) + season_work_offset_hours(season));
  const int end = wrap_hour(start + duration);
  return ShiftWindow{static_cast<std::uint8_t>(start), static_cast<std::uint8_t>(end)};
}

std::size_t Schedule::count() const noexcept {
  std::size_t occupied = 0;
  for (const ScheduleBlock& block : blocks_) {
    if (!block.empty()) {
      ++occupied;
    }
  }
  return occupied;
}

const ScheduleBlock& Schedule::block(std::size_t index) const noexcept {
  return index < kCapacity ? blocks_[index] : kEmptyBlock;
}

bool Schedule::has_block(std::size_t index) const noexcept {
  return index < kCapacity && !blocks_[index].empty();
}

bool Schedule::set_block(std::size_t index, ScheduleBlock block_value) noexcept {
  if (index >= kCapacity || !block_value.valid()) {
    return false;
  }
  blocks_[index] = block_value;
  rebuild_cache();
  return true;
}

bool Schedule::remove_block(std::size_t index) noexcept {
  if (index >= kCapacity) {
    return false;
  }
  blocks_[index] = kEmptyBlock;
  rebuild_cache();
  return true;
}

void Schedule::clear() noexcept {
  blocks_.fill(kEmptyBlock);
  hour_activity_.fill(ScheduleActivity::Idle);
}

void Schedule::rebuild_cache() noexcept {
  hour_activity_.fill(ScheduleActivity::Idle);
  for (const ScheduleBlock& block : blocks_) {
    if (block.empty()) {
      continue;
    }
    for (int hour = 0; hour < kHoursPerDay; ++hour) {
      if (block.contains_minute(hour * kMinutesPerHour)) {
        // Блоки идут по возрастанию индекса слота: последний покрывающий
        // побеждает. Это и есть правило разрешения пересечений.
        hour_activity_[static_cast<std::size_t>(hour)] = block.activity;
      }
    }
  }
}

ScheduleActivity Schedule::activity_at(int day_minute) const noexcept {
  const int minute = wrap_minute(day_minute);
  return hour_activity_[static_cast<std::size_t>(minute / kMinutesPerHour)];
}

ScheduleActivity Schedule::activity_at_hour(int hour) const noexcept {
  return hour_activity_[static_cast<std::size_t>(wrap_hour(hour))];
}

int Schedule::covered_minutes() const noexcept {
  int covered_hours = 0;
  for (int hour = 0; hour < kHoursPerDay; ++hour) {
    if (blocks_covering_hour(blocks_, hour) > 0) {
      ++covered_hours;
    }
  }
  return covered_hours * kMinutesPerHour;
}

ScheduleIssue Schedule::validate() const noexcept {
  ScheduleIssue issues = ScheduleIssue::None;
  if (count() == 0) {
    issues = issues | ScheduleIssue::NoBlocks;
  }
  for (int hour = 0; hour < kHoursPerDay; ++hour) {
    const int covering = blocks_covering_hour(blocks_, hour);
    if (covering == 0) {
      issues = issues | ScheduleIssue::Gap;
    } else if (covering > 1) {
      issues = issues | ScheduleIssue::Overlap;
    }
  }
  return issues;
}

void Schedule::fill_day(ScheduleActivity* out) const noexcept {
  // Блоки часовые, поэтому сутки — 24 отрезка по 60 одинаковых значений.
  // memset дешевле 1440 присваиваний и держит пакетный путь в бюджете Debug.
  for (int hour = 0; hour < kHoursPerDay; ++hour) {
    std::memset(out + static_cast<std::size_t>(hour) * kMinutesPerHour,
                static_cast<int>(hour_activity_[static_cast<std::size_t>(hour)]),
                static_cast<std::size_t>(kMinutesPerHour));
  }
}

Schedule Schedule::from_shift(Shift shift, SeasonMask season) noexcept {
  Schedule schedule;
  const ShiftWindow window = shift_window(shift, season);
  schedule.set_block(0, ScheduleBlock{window.start_hour, window.end_hour, ScheduleActivity::Work});
  schedule.set_block(1, ScheduleBlock{window.end_hour, window.start_hour, ScheduleActivity::Sleep});
  return schedule;
}

void Schedule::apply_shift(Shift shift, SeasonMask season) noexcept {
  *this = from_shift(shift, season);
}

Schedule Schedule::standard_day() noexcept {
  Schedule schedule;
  // 23..7 сон (переход через полночь), 7..8 еда, 8..17 работа, 17..18 еда,
  // 18..23 отдых. Покрытие ровно 24 часа, без пересечений.
  schedule.set_block(0, ScheduleBlock{23, 7, ScheduleActivity::Sleep});
  schedule.set_block(1, ScheduleBlock{7, 8, ScheduleActivity::Eat});
  schedule.set_block(2, ScheduleBlock{8, 17, ScheduleActivity::Work});
  schedule.set_block(3, ScheduleBlock{17, 18, ScheduleActivity::Eat});
  schedule.set_block(4, ScheduleBlock{18, 23, ScheduleActivity::Leisure});
  return schedule;
}

} // namespace schedule
} // namespace nd
