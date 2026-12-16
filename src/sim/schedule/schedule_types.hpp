#pragma once

// ---------------------------------------------------------------------------
// src/sim/schedule/schedule_types.hpp — суточные расписания и смены (M5-SCHEDULE-01).
//
// Зона: src/sim/schedule/** (AGENTS.md §2). Контракты: include/contracts/sim.hpp,
// include/contracts/data.hpp, include/contracts/core.hpp.
//
// Модель docs/SPEC.md §7.3: личное расписание — сон, работа, еда, отдых;
// смены (день/ночь/вечер) и сезонная поправка; приоритеты активностей 1..5.
//
// Единицы:
//   * игровые сутки = 24 часа = 1440 минут; минута — целое 0..1439;
//   * блок расписания задаётся в часах (start_hour, end_hour), поэтому все
//     минуты внутри часа имеют одну активность;
//   * блок может пересекать полночь: end_hour < start_hour (например 22..6);
//   * end_hour == 24 допустим для блока, кончающегося в полночь (8..24);
//   * start_hour == end_hour — пустой блок; set_block его отвергает.
//
// Явные правила запросов (без «магии»):
//   * дыра (минута не покрыта ни одним блоком) → ScheduleActivity::Idle;
//   * пересечение (минуту покрывают несколько блоков) → побеждает блок с
//     большим индексом слота, то есть позже добавленный/перезаписанный слот;
//   * пустое расписание валидно как значение, но не как программа: activity_at
//     возвращает Idle, validate() сообщает NoBlocks|Gap.
//
// Глобального состояния нет: Schedule, ScheduleBlock, ShiftProfile — обычные
// value-типы. Кэшируются таблица 24 часов и (при пересечениях) 24-часовой
// победитель по приоритетам; оба кэша сбрасываются при изменении блоков.
//
// Имена типов вынесены в namespace nd::schedule, а не в nd: в
// src/sim/ai/schedule.hpp (M5-AI-01) уже есть nd::Schedule и
// nd::ScheduleBlock другой природы. Оба модуля линкуются в библиотеку sim,
// поэтому совпадение полных имён дало бы ODR-нарушение. Интеграция AI с этим
// модулем — отдельная задача владельца src/sim/ai/**.
// ---------------------------------------------------------------------------

#include <array>
#include <cstddef>
#include <cstdint>

#include "contracts/data.hpp"

namespace nd {
namespace schedule {

inline constexpr int kHoursPerDay = 24;
inline constexpr int kMinutesPerHour = 60;
inline constexpr int kMinutesPerDay = kHoursPerDay * kMinutesPerHour; // 1440

// Ёмкость расписания: не больше одного интервала на час суток. Этого хватает
// на 24-часовую программу и оставляет запас для пересекающихся исключений.
inline constexpr std::size_t kMaxBlocks = 24;

// Что житель делает в данный час. Значения — часть API (сейв/скрипты), новые
// добавляются перед Count, существующие не перенумеровываются.
enum class ScheduleActivity : std::uint8_t {
  Sleep = 0,
  Work = 1,
  Eat = 2,
  Leisure = 3,
  Idle = 4,
  Count = 5,
};

inline constexpr std::size_t kActivityCount = static_cast<std::size_t>(ScheduleActivity::Count);

constexpr bool is_valid_activity(ScheduleActivity activity) noexcept {
  return static_cast<std::uint8_t>(activity) < static_cast<std::uint8_t>(ScheduleActivity::Count);
}

// Один интервал суточного расписания.
//
// start_hour ∈ [0, 23], end_hour ∈ [0, 24]. end_hour < start_hour означает
// переход через полночь; start_hour == end_hour — пустой интервал (0 минут).
struct ScheduleBlock {
  std::uint8_t start_hour = 0;
  std::uint8_t end_hour = 0;
  ScheduleActivity activity = ScheduleActivity::Idle;

  constexpr int start_minute() const noexcept {
    return static_cast<int>(start_hour) * kMinutesPerHour;
  }

  constexpr int end_minute() const noexcept {
    return static_cast<int>(end_hour) * kMinutesPerHour;
  }

  constexpr bool empty() const noexcept {
    return start_hour == end_hour;
  }

  constexpr bool wraps_midnight() const noexcept {
    return end_hour < start_hour;
  }

  // Корректность для хранения в Schedule. Часы и активность обязаны быть в
  // диапазоне; пустой интервал не хранится.
  constexpr bool valid() const noexcept {
    return start_hour < kHoursPerDay && end_hour <= kHoursPerDay && start_hour != end_hour &&
           is_valid_activity(activity);
  }

  // Длина интервала в минутах с учётом перехода через полночь.
  constexpr int duration_minutes() const noexcept {
    if (empty()) {
      return 0;
    }
    if (wraps_midnight()) {
      return (kMinutesPerDay - start_minute()) + end_minute();
    }
    return end_minute() - start_minute();
  }

  // Покрывает ли блок минуту суток. Минута вне 0..1439 заворачивается
  // (например, -1 == 1439), чтобы запись о блоке не зависела от дня.
  constexpr bool contains_minute(int day_minute) const noexcept {
    if (empty()) {
      return false;
    }
    int minute = day_minute % kMinutesPerDay;
    if (minute < 0) {
      minute += kMinutesPerDay;
    }
    if (wraps_midnight()) {
      return minute >= start_minute() || minute < end_minute();
    }
    return minute >= start_minute() && minute < end_minute();
  }

  // Удобный конструктор ровно одного часа [hour, hour + 1).
  static constexpr ScheduleBlock hourly(std::uint8_t hour, ScheduleActivity activity) noexcept {
    return ScheduleBlock{hour, static_cast<std::uint8_t>(hour + 1u), activity};
  }
};

static_assert(sizeof(ScheduleBlock) == 3, "ScheduleBlock stays 3 bytes");
static_assert(alignof(ScheduleBlock) == 1, "ScheduleBlock alignment is part of layout");
static_assert(kMinutesPerDay == 1440, "A game day is 1440 minutes");

// Замечания validate(). Пересечения и дыры — не ошибка значения, а явное
// описание программы: их можно обработать (дыра → Idle, пересечение → слот с
// большим индексом), но расписание как 24-часовая программа неполно.
enum class ScheduleIssue : std::uint32_t {
  None = 0,
  NoBlocks = 1u << 0, // в расписании нет ни одного блока
  Overlap = 1u << 1,  // хотя бы один час покрыт двумя блоками
  Gap = 1u << 2,      // хотя бы один час не покрыт ни одним блоком
};

constexpr ScheduleIssue operator|(ScheduleIssue lhs, ScheduleIssue rhs) noexcept {
  return static_cast<ScheduleIssue>(static_cast<std::uint32_t>(lhs) |
                                    static_cast<std::uint32_t>(rhs));
}

constexpr bool has_issue(ScheduleIssue issues, ScheduleIssue flag) noexcept {
  return (static_cast<std::uint32_t>(issues) & static_cast<std::uint32_t>(flag)) != 0;
}

// Смена. Значения стабильны (сейв/скрипты), новые — перед Count.
enum class Shift : std::uint8_t {
  Day = 0,
  Night = 1,
  Evening = 2,
  Count = 3,
};

constexpr bool is_valid_shift(Shift shift) noexcept {
  return static_cast<std::uint8_t>(shift) < static_cast<std::uint8_t>(Shift::Count);
}

// Приоритет активности: 1 — высший, 5 — низший (как Job::priority в sim.hpp).
// Приоритеты не заменяют блоки расписания: они задают порядок, когда блок
// недоступен (AI выбирает замену) или когда интервалы пересекаются.
inline constexpr std::uint8_t kPriorityHighest = 1;
inline constexpr std::uint8_t kPriorityLowest = 5;

struct ActivityPriorities {
  std::array<std::uint8_t, kActivityCount> value{};

  ActivityPriorities() noexcept {
    value.fill(kPriorityLowest);
  }

  constexpr std::uint8_t priority(ScheduleActivity activity) const noexcept {
    const std::size_t index = static_cast<std::size_t>(activity);
    return index < value.size() ? value[index] : kPriorityLowest;
  }

  // Значения вне 1..5 зажимаются; Count и неизвестные активности игнорируются.
  constexpr void set_priority(ScheduleActivity activity, std::uint8_t priority) noexcept {
    const std::size_t index = static_cast<std::size_t>(activity);
    if (index >= value.size()) {
      return;
    }
    std::uint8_t clamped = priority;
    if (clamped < kPriorityHighest) {
      clamped = kPriorityHighest;
    } else if (clamped > kPriorityLowest) {
      clamped = kPriorityLowest;
    }
    value[index] = clamped;
  }
};

// Как разрешаются пересечения блоков при запросе активности.
//   LaterSlot      — правило Schedule::activity_at без параметров: побеждает
//                    блок с большим индексом слота (поведение M5-SCHEDULE-01);
//   HigherPriority — побеждает активность с меньшим номером priority (1 выше
//                    5); при равных приоритетах — снова больший индекс слота.
enum class OverlapPolicy : std::uint8_t {
  LaterSlot = 0,
  HigherPriority = 1,
};

// Параметры запроса активности (M43-SCHEDULE-02).
//
// season — канонический путь сезонной поправки (per-query): вся программа
// сдвигается на season_work_offset_hours(season) часов (лето -1, зима +1).
// assign_shift собирает базовую программу без сезона; запекать поправку в
// расписание и запрашивать его с тем же season не нужно. activity_at(m,
// {.season = Summer}) на несезонном расписании совпадает с activity_at(m) на
// том же расписании, собранном с сезонной поправкой через from_shift.
//
// overlap/priorities применяются только при пересечении блоков. Если
// priorities == nullptr, HigherPriority вырождается в LaterSlot: все
// активности равны, побеждает слот. Указатель priorities заимствован на время
// запроса, ActivityQuery им не владеет и его не копирует.
struct ActivityQuery {
  SeasonMask season = 0;
  OverlapPolicy overlap = OverlapPolicy::LaterSlot;
  const ActivityPriorities* priorities = nullptr;
};

// Профиль смены: окно работы и приоритеты активностей.
//
// Рабочее окно может пересекать полночь (ночная смена). Приоритеты одинаковы
// для всех дней; сезонная поправка сдвигает окно, но не таблицу приоритетов.
struct ShiftProfile {
  Shift shift = Shift::Day;
  std::uint8_t work_start_hour = 8;
  std::uint8_t work_end_hour = 17;
  ActivityPriorities priorities;
};

// Профиль смены. Для Shift::Count возвращается дневной профиль.
ShiftProfile shift_profile(Shift shift) noexcept;

// Окно работы смены с сезонной поправкой. Часы нормализованы в 0..23;
// end_hour == start_hour невозможен (все окна короче суток).
struct ShiftWindow {
  std::uint8_t start_hour = 0;
  std::uint8_t end_hour = 0;
};

// Сдвиг всего рабочего окна в часах по сезону: лето -1, зима +1, иначе 0.
// Сезон — маска SeasonFlag из data.hpp; комбинация сезонов считается «без
// поправки», чтобы результат не зависел от порядка битов.
int season_work_offset_hours(SeasonMask season) noexcept;

// Окно смены с сезонной поправкой (начало и конец сдвигаются вместе, длина
// окна сохраняется).
ShiftWindow shift_window(Shift shift, SeasonMask season = 0) noexcept;

// Суточное расписание: до 24 интервалов, 24-часовой кэш активностей.
class Schedule {
public:
  static constexpr std::size_t kCapacity = kMaxBlocks;

  Schedule() noexcept = default;

  // Число занятых слотов (пустые блоки не считаются).
  std::size_t count() const noexcept;
  bool empty() const noexcept {
    return count() == 0;
  }

  // Блок слота index. Для index >= kCapacity возвращается пустой блок.
  const ScheduleBlock& block(std::size_t index) const noexcept;
  bool has_block(std::size_t index) const noexcept;

  // Записывает блок в слот index. Отвергает index >= kCapacity и блоки, для
  // которых !ScheduleBlock::valid() (часы вне диапазона, пустой интервал,
  // неизвестная активность). Возвращает true при успехе.
  bool set_block(std::size_t index, ScheduleBlock block) noexcept;

  // Освобождает слот (сбрасывает в пустой блок). true, если index в диапазоне.
  bool remove_block(std::size_t index) noexcept;

  // Убирает все блоки; кэш становится Idle.
  void clear() noexcept;

  // Активность в минуту суток. Минута вне 0..1439 заворачивается по модулю.
  // Дыра → Idle; пересечение → блок с большим индексом слота.
  ScheduleActivity activity_at(int day_minute) const noexcept;

  // Активность в час; час нормализуется по модулю 24.
  ScheduleActivity activity_at_hour(int hour) const noexcept;

  // Запрос активности с сезонной поправкой и правилом пересечений. Минута
  // нормализуется по модулю 1440; дыра → Idle. Сезон сдвигает программу
  // целиком, поэтому блоки остаются часовыми и запрос не ломает кэш.
  ScheduleActivity activity_at(int day_minute, const ActivityQuery& query) const noexcept;

  // Удобная форма сезонного запроса: activity_at(day_minute, {.season = season}).
  ScheduleActivity activity_at(int day_minute, SeasonMask season) const noexcept;

  ScheduleActivity activity_at_hour(int hour, const ActivityQuery& query) const noexcept;
  ScheduleActivity activity_at_hour(int hour, SeasonMask season) const noexcept;

  // Сколько минут суток покрыто хотя бы одним блоком (0..1440). Активность
  // блока не важна: явный Idle-блок тоже покрывает время.
  int covered_minutes() const noexcept;

  // Замечания программы: NoBlocks, Overlap, Gap. Полные сутки без пересечений
  // дают None.
  ScheduleIssue validate() const noexcept;
  bool is_valid() const noexcept {
    return validate() == ScheduleIssue::None;
  }

  const std::array<ScheduleBlock, kCapacity>& blocks() const noexcept {
    return blocks_;
  }

  // Кэш активностей по часам (24 значения). Обновляется при каждой мутации.
  const std::array<ScheduleActivity, kHoursPerDay>& hour_activities() const noexcept {
    return hour_activity_;
  }

  // Пакетный путь для AI-планирования: заполняет out[0..1439] активностями
  // суток. Один вызов на жителя вместо 1440 activity_at; out не проверяется на
  // размер — вызывающий обязан дать ровно kMinutesPerDay элементов.
  void fill_day(ScheduleActivity* out) const noexcept;

  // То же с сезонной поправкой и правилом пересечений. Для LaterSlot это
  // поворот 24-часового кэша, для HigherPriority — выбор победителя по
  // приоритету на каждый час.
  void fill_day(ScheduleActivity* out, const ActivityQuery& query) const noexcept;

  // Программа по смене: рабочее окно + сон в остальное время. Полные сутки,
  // без пересечений и дыр.
  static Schedule from_shift(Shift shift, SeasonMask season = 0) noexcept;
  void apply_shift(Shift shift, SeasonMask season = 0) noexcept;

  // Базовый дневной распорядок docs/SPEC.md §7.3: сон 23..7, еда 7..8 и
  // 17..18, работа 8..17, отдых 18..23. Полные сутки, без пересечений.
  static Schedule standard_day() noexcept;

private:
  void rebuild_cache() noexcept;

  // 24-часовой победитель по приоритетам (только когда есть пересечения).
  // Считается один раз на расписание для данного набора приоритетов и
  // переиспользуется повторными запросами; сбрасывается при мутации блоков.
  const std::array<ScheduleActivity, kHoursPerDay>&
  priority_hours(const ActivityPriorities& priorities) const noexcept;

  std::array<ScheduleBlock, kCapacity> blocks_{};
  std::array<ScheduleActivity, kHoursPerDay> hour_activity_ = idle_hours();

  // Есть ли час, покрытый более чем одним блоком. Если пересечений нет,
  // HigherPriority совпадает с LaterSlot, и приоритеты не нужны.
  bool has_overlap_ = false;

  mutable std::array<ScheduleActivity, kHoursPerDay> priority_hours_ = idle_hours();
  mutable std::array<std::uint8_t, kActivityCount> priority_snapshot_{};
  mutable bool priority_cache_valid_ = false;

  static constexpr std::array<ScheduleActivity, kHoursPerDay> idle_hours() noexcept {
    std::array<ScheduleActivity, kHoursPerDay> hours{};
    for (ScheduleActivity& hour : hours) {
      hour = ScheduleActivity::Idle;
    }
    return hours;
  }
};

// Раскладывает программу смены по 24 часам и записывает её в target.
//
// Каждый час получает ровно одну активность, поэтому дыр и пересечений нет по
// построению, а одинаковые соседние часы склеиваются в один блок:
//   * Work   — часы рабочего окна профиля (окно может идти через полночь);
//   * Eat    — час перед сменой и час сразу после неё;
//   * Sleep  — 8 часов: у ночной смены сразу после работы, у дневной и
//              вечерней — перед утренней едой (сон «в ночь»);
//   * Leisure — всё остальное.
// Приоритет раскладки Work > Eat > Sleep > Leisure: короткое или частично
// перекрытое окно не оставляет дыр. Прежнее содержимое target очищается.
// Сезонная поправка не запекается: единственный канонический путь сезона для
// этой программы — ActivityQuery::season в activity_at/fill_day.
void assign_shift(Schedule& target, const ShiftProfile& profile) noexcept;

} // namespace schedule
} // namespace nd
