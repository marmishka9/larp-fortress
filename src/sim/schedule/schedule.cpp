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

constexpr int kSleepHours = 8;

// Час внутри полуинтервала [start, end); окно может идти через полночь.
bool hour_in_window(int hour, int start, int end) noexcept {
  if (start == end) {
    return false;
  }
  if (start < end) {
    return hour >= start && hour < end;
  }
  return hour >= start || hour < end;
}

// Час внутри прогона длины length, начинающегося в start (с переходом через
// полночь). length < 24, поэтому start + length не совпадает с start.
bool hour_in_run(int hour, int start, int length) noexcept {
  const int offset = (hour - start + kHoursPerDay) % kHoursPerDay;
  return offset < length;
}

// Активность часа h для профиля смены. Часы распределяются по одному, поэтому
// раскладка — это разбиение суток: приоритет Work > Eat > Sleep > Leisure.
ScheduleActivity profile_hour_activity(const ShiftProfile& profile, int hour) noexcept {
  if (hour_in_window(hour, static_cast<int>(profile.work_start_hour),
                     static_cast<int>(profile.work_end_hour))) {
    return ScheduleActivity::Work;
  }
  const int before_meal = wrap_hour(static_cast<int>(profile.work_start_hour) - 1);
  const int after_meal = wrap_hour(static_cast<int>(profile.work_end_hour));
  if (hour == before_meal || hour == after_meal) {
    return ScheduleActivity::Eat;
  }
  // Ночная смена спит сразу после работы, дневная и вечерняя — перед утренней
  // едой (сон «в ночь», как в standard_day).
  const int sleep_start = profile.shift == Shift::Night
                              ? wrap_hour(static_cast<int>(profile.work_end_hour) + 1)
                              : wrap_hour(static_cast<int>(profile.work_start_hour) - 9);
  if (hour_in_run(hour, sleep_start, kSleepHours)) {
    return ScheduleActivity::Sleep;
  }
  return ScheduleActivity::Leisure;
}

// Программа профиля по 24 часам с сезонным сдвигом offset_hours: фактический
// час hour берёт активность базового часа hour - offset_hours.
std::array<ScheduleActivity, kHoursPerDay> profile_hours(const ShiftProfile& profile,
                                                         int offset_hours) noexcept {
  std::array<ScheduleActivity, kHoursPerDay> hours{};
  for (int hour = 0; hour < kHoursPerDay; ++hour) {
    hours[static_cast<std::size_t>(hour)] =
        profile_hour_activity(profile, wrap_hour(hour - offset_hours));
  }
  return hours;
}

// Записывает почасовую программу в target, склеивая соседние одинаковые часы.
// Ночной хвост и утреннее начало одной активности сливаются в блок через
// полночь, поэтому полный дневной распорядок — это 5 блоков, а не 6.
void write_hours(Schedule& target,
                 const std::array<ScheduleActivity, kHoursPerDay>& hours) noexcept {
  struct Run {
    std::uint8_t start;
    std::uint8_t end;
    ScheduleActivity activity;
  };

  std::array<Run, kMaxBlocks> runs{};
  std::size_t run_count = 0;
  for (int hour = 0; hour < kHoursPerDay;) {
    const ScheduleActivity activity = hours[static_cast<std::size_t>(hour)];
    int end = hour + 1;
    while (end < kHoursPerDay && hours[static_cast<std::size_t>(end)] == activity) {
      ++end;
    }
    runs[run_count++] =
        Run{static_cast<std::uint8_t>(hour), static_cast<std::uint8_t>(end), activity};
    hour = end;
  }

  if (run_count > 1 && runs[0].activity == runs[run_count - 1].activity) {
    runs[0].start = runs[run_count - 1].start; // блок 23..7 вместо 0..7 и 23..24
    --run_count;
  }

  target.clear();
  for (std::size_t slot = 0; slot < run_count; ++slot) {
    target.set_block(slot, ScheduleBlock{runs[slot].start, runs[slot].end, runs[slot].activity});
  }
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

ScheduleActivity Schedule::activity_at(int day_minute, const ActivityQuery& query) const noexcept {
  // Сезон сдвигает программу вперёд на offset часов, значит фактическая минута
  // m соответствует базовой m - offset * 60. Часовые блоки остаются часовыми.
  const int shift_minutes = season_work_offset_hours(query.season) * kMinutesPerHour;
  const int minute = wrap_minute(day_minute - shift_minutes);

  // Без таблицы приоритетов HigherPriority вырождается в правило слота: все
  // активности равны, кэш уже хранит победителя с большим индексом.
  if (query.overlap != OverlapPolicy::HigherPriority || query.priorities == nullptr) {
    return hour_activity_[static_cast<std::size_t>(minute / kMinutesPerHour)];
  }

  const ActivityPriorities& priorities = *query.priorities;
  ScheduleActivity winner = ScheduleActivity::Idle;
  std::uint8_t winner_priority = kPriorityLowest;
  bool found = false;
  for (const ScheduleBlock& block : blocks_) {
    if (block.empty() || !block.contains_minute(minute)) {
      continue;
    }
    const std::uint8_t priority = priorities.priority(block.activity);
    // «<=» оставляет при равных приоритетах блок с большим индексом слота.
    if (!found || priority <= winner_priority) {
      winner = block.activity;
      winner_priority = priority;
      found = true;
    }
  }
  return found ? winner : ScheduleActivity::Idle;
}

ScheduleActivity Schedule::activity_at(int day_minute, SeasonMask season) const noexcept {
  ActivityQuery query;
  query.season = season;
  return activity_at(day_minute, query);
}

ScheduleActivity Schedule::activity_at_hour(int hour, const ActivityQuery& query) const noexcept {
  // wrap_hour до умножения: час может быть произвольным int, hour * 60 — нет.
  return activity_at(wrap_hour(hour) * kMinutesPerHour, query);
}

ScheduleActivity Schedule::activity_at_hour(int hour, SeasonMask season) const noexcept {
  ActivityQuery query;
  query.season = season;
  return activity_at_hour(hour, query);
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

void Schedule::fill_day(ScheduleActivity* out, const ActivityQuery& query) const noexcept {
  const int shift_hours = season_work_offset_hours(query.season);

  if (query.overlap != OverlapPolicy::HigherPriority || query.priorities == nullptr) {
    // Правило слота: кэш уже содержит победителя, сезон — это поворот на offset.
    for (int hour = 0; hour < kHoursPerDay; ++hour) {
      const ScheduleActivity activity =
          hour_activity_[static_cast<std::size_t>(wrap_hour(hour - shift_hours))];
      std::memset(out + static_cast<std::size_t>(hour) * kMinutesPerHour,
                  static_cast<int>(activity), static_cast<std::size_t>(kMinutesPerHour));
    }
    return;
  }

  // Приоритетный путь: заполняем 24 часа, обновляя победителя по блокам. Это
  // blocks × 24 проверок на расписание, а не 24 × blocks на каждый час.
  const ActivityPriorities& priorities = *query.priorities;
  std::array<ScheduleActivity, kHoursPerDay> activities = idle_hours();
  std::array<std::uint8_t, kHoursPerDay> best_priority{};
  best_priority.fill(static_cast<std::uint8_t>(kPriorityLowest + 1)); // «не покрыто»
  for (const ScheduleBlock& block : blocks_) {
    if (block.empty()) {
      continue;
    }
    const std::uint8_t priority = priorities.priority(block.activity);
    for (int base_hour = 0; base_hour < kHoursPerDay; ++base_hour) {
      if (!block.contains_minute(base_hour * kMinutesPerHour)) {
        continue;
      }
      const int hour = wrap_hour(base_hour + shift_hours);
      // Блоки перебираются по возрастанию слота, «<=» оставляет при равных
      // приоритетах более поздний слот.
      if (priority <= best_priority[static_cast<std::size_t>(hour)]) {
        best_priority[static_cast<std::size_t>(hour)] = priority;
        activities[static_cast<std::size_t>(hour)] = block.activity;
      }
    }
  }
  for (int hour = 0; hour < kHoursPerDay; ++hour) {
    std::memset(out + static_cast<std::size_t>(hour) * kMinutesPerHour,
                static_cast<int>(activities[static_cast<std::size_t>(hour)]),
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

void assign_shift(Schedule& target, const ShiftProfile& profile) noexcept {
  write_hours(target, profile_hours(profile, 0));
}

void assign_shift(Schedule& target, const ShiftProfile& profile, SeasonMask season) noexcept {
  write_hours(target, profile_hours(profile, season_work_offset_hours(season)));
}

} // namespace schedule
} // namespace nd
