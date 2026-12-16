#pragma once

// ---------------------------------------------------------------------------
// src/sim/culture/culture.hpp — места культуры: храмы, таверны, искусство и
// праздники (M31-CULTURE-01).
//
// Зона: src/sim/culture/** (AGENTS.md §2). Контракты не меняются:
//   * include/contracts/core.hpp — Vec3i, Rng;
//   * include/contracts/sim.hpp  — Mood (потребитель дельт).
// Модуль не включает заголовки чужих src/<module>/** и не имеет глобального
// состояния: всё принадлежит экземпляру CultureSystem.
//
// Модель:
//   * Venue — одно место культуры: вид (Shrine/Tavern/Art), позиция, качество
//     0..1, стоимость содержания и флаг active. id выдаётся системой
//     монотонно и не переиспользуется до clear(); качество клампится;
//   * daily_bonus(pop) — вклад активных мест в настроение и социалку за день.
//     Вклад каждого места пропорционален quality01 и весу вида; сумма
//     ограничена CultureTuning::max_mood_bonus. pop == 0 или нет активных
//     мест — нулевой бонус. Вызов не аллоцирует и регистрирует mood_delta как
//     дневной бонус, применённый к жителям: именно он (а не пересчёт по
//     мутировавшим позже местам) задаёт остаток бюджета посещаемости. Порядок
//     в тике фиксирован: daily_bonus(pop) → возможные мутации мест/тюнинга →
//     attendance_for_day(day, visitors); мутация между ними не расширяет
//     бюджет задним числом;
//   * maybe_festival(day, pop, rng) — редкий праздник. Не проводится, если
//     население ниже festival_min_pop или не прошёл festival_cooldown_days с
//     прошлого праздника. Один вызов Rng только в момент, когда праздник
//     действительно проводится: разовый бонус
//     last_festival_bonus() в [0.75, 1.25] * festival_bonus. При одинаковом
//     сиде и одинаковой последовательности вызовов результат повторяем;
//     отклонённый вызов (мало людей, cooldown) Rng не трогает;
//   * art_value(id) — культурная ценность места: quality01 * вес редкости
//     вида (храм 1.5, искусство 1.0, таверна 0.5). Неактивное/неизвестное
//     место — 0. Функция чистая и не зависит от глобального состояния.
//   * daily_upkeep() (M41-CULTURE-02) — сумма upkeep активных мест за день.
//     Неактивные места денег не требуют. Сумма кешируется вместе с бонусами
//     и пересчитывается set_upkeep, поэтому вызов O(1) и не аллоцирует;
//   * attendance_preview(id, visitors) (M41-CULTURE-02) — чистый расчёт
//     разового бонуса за посещаемость места:
//     quality01 * min(visitors, capacity) / capacity * max_mood_bonus.
//     Неактивное или неизвестное место, capacity == 0 или visitors == 0 — 0.
//     Ничего не списывает и пригоден для UI/прогноза;
//   * дневной бюджет посещаемости (M44-CULTURE-03): посещаемость не
//     стекается бесконечно, и у неё нет отдельного «второго» лимита. День —
//     явный параметр: attendance_bonus(day, id, visitors) и
//     attendance_for_day(day, visitors) при смене day сбрасывают израсходованное
//     и списывают из остатка (begin_day(day) — явный сброс до первого
//     начисления; тихого автостарта «дня 0» нет). Бюджет посещаемости на день:
//     max_mood_bonus − зафиксированный на день daily_bonus(pop).mood_delta.
//     Зафиксированное значение — mood_delta последнего daily_bonus(pop),
//     вызванного до старта дня (или до расчёта бюджета до старта дня); оно не
//     пересчитывается от мутаций set_active/remove_venue/set_tuning между
//     daily_bonus и посещаемостью. Поэтому суммарный mood культуры за сутки
//     (daily_bonus + посещаемость) не превышает CultureTuning::max_mood_bonus
//     при любых мутациях; при смене max_mood_bonus вниз→вверх в тот же день
//     израсходованное не сбрасывается и бюджет не выдаётся дважды. Выбран
//     именно бюджет, а не охват min(1, sum(capacity)/pop): охват менял бы
//     daily_bonus и штрафовал маленькие колонии дважды (за население и за
//     вместимость); бюджет же ограничивает ровно посещаемость.
//
// Веса видов (доли quality01, складываются по активным местам):
//   * Shrine: mood 1.00, social 0.25;
//   * Tavern: mood 0.25, social 1.00;
//   * Art:    mood 0.75, social 0.50.
// Поэтому и настроение, и социалка растут и от числа, и от качества мест.
//
// Бюджет (docs/PERFORMANCE.md §2, acceptance M31-CULTURE-01 / M44-CULTURE-03):
// перф-тест 1000 мест x 1000 дней — best-of-5, < 8 мс Debug (< 20 мс под
// ASAN_ENABLED) с запасом на нагруженный CI. Суммы по активным местам кешируются при
// add/remove/set_active/set_quality/set_upkeep, поэтому daily_bonus и
// daily_upkeep — O(1) без аллокаций. attendance_for_day — один проход по
// местам без поиска по id и без аллокаций. maybe_festival тоже не аллоцирует:
// только скалярные поля.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "contracts/core.hpp"
#include "contracts/sim.hpp"

namespace nd {

// Идентификатор места культуры. Стабилен до clear(); kNoVenue — отказ
// (невалидный вид/переполнение счётчика).
using VenueId = std::uint32_t;
inline constexpr VenueId kNoVenue = 0xFFFFFFFFu;

// Вид места культуры. Значения стабильны; новые — перед Count, без
// перенумерации.
enum class VenueKind : std::uint8_t {
  Shrine = 0,
  Tavern = 1,
  Art = 2,
  Count = 3,
};

// Одно место культуры. quality01 — качество 0..1 (клампится при добавлении и
// set_quality). upkeep — стоимость содержания за день (>= 0, хранится для
// экономики; модуль её не тратит). capacity — вместимость для расчёта бонуса
// посещаемости (мест, по умолчанию 8). active == false означает «место есть, но
// не работает»: в бонусы, art_value и содержание оно не входит.
struct Venue {
  VenueId id = kNoVenue;
  VenueKind kind = VenueKind::Shrine;
  Vec3i pos{};
  float quality01 = 0.0f;
  float upkeep = 0.0f;
  std::uint32_t capacity = 8;
  bool active = true;
  // Производный кеш quality01 / capacity для бонуса посещаемости (0 при
  // capacity == 0). Поле только для чтения: писать в него напрямую нельзя,
  // кеш обновляют сеттеры add_venue/set_quality/set_capacity/set_active.
  // Наружу для чтения используйте attendance_preview(), а не это поле.
  float quality_per_capacity = 0.0f;
};

// Настройки культуры. Все значения санитизируются в конструкторе/set_tuning():
// бонусы не отрицательны (NaN -> 0), cooldown минимум 1 день. max_mood_bonus —
// общий потолок и для mood, и для social, чтобы маленькая колония не получала
// бесконечный стек от числа мест.
struct CultureTuning {
  float mood_bonus_per_quality = 8.0f;
  float social_bonus = 4.0f;
  float max_mood_bonus = 20.0f;
  std::uint32_t festival_cooldown_days = 14;
  float festival_bonus = 12.0f;
  std::uint32_t festival_min_pop = 6;
};

// Верхняя граница upkeep места (п. set_upkeep/добавление): +inf клампится в
// неё, чтобы daily_upkeep оставался конечным и каст в int64 в экономике не давал
// UB.
inline constexpr float kMaxUpkeep = 1000000.0f;

// Итог дня: чистые дельты, которые вызывающая сторона применяет к Mood/Needs.
// Оба поля в тех же единицах, что Mood::mood (-100..100), и неотрицательны.
struct CultureBonus {
  float mood_delta = 0.0f;
  float social_delta = 0.0f;
};

// Культура колонии. Значимый value-type: копируется/перемещается, глобального
// состояния нет. Мутации списка мест обновляют кеш сумм; ежедневные вызовы
// состояние не меняют.
class CultureSystem {
public:
  CultureSystem() noexcept = default;
  explicit CultureSystem(CultureTuning tuning) noexcept;

  const CultureTuning& tuning() const noexcept {
    return tuning_;
  }
  // Настройки санитизируются (см. CultureTuning).
  void set_tuning(CultureTuning tuning) noexcept;

  // --- регистрация -------------------------------------------------------
  // Добавляет место; quality01 клампится в 0..1, upkeep — в 0..kMaxUpkeep
  // (NaN -> 0, +inf -> kMaxUpkeep). Возвращает id или kNoVenue для
  // невалидного вида (Count/вне enum). Место создаётся активным.
  VenueId add_venue(VenueKind kind, float quality01, Vec3i pos = {}, float upkeep = 0.0f);

  // То же, но сразу задаёт вместимость (capacity) для бонуса посещаемости.
  // Отдельная перегрузка, чтобы не менять сигнатуру add_venue выше.
  VenueId add_venue(VenueKind kind, float quality01, Vec3i pos, float upkeep,
                    std::uint32_t capacity);

  // Удаляет место по id. false: такого id нет. Идентификаторы остальных мест
  // не меняются (id — не индекс).
  bool remove_venue(VenueId id) noexcept;

  // Включает/выключает место. false: такого id нет. Повторный вызов с тем же
  // значением — no-op, true.
  bool set_active(VenueId id, bool active) noexcept;

  // Меняет качество (клампится в 0..1). false: такого id нет.
  bool set_quality(VenueId id, float quality01) noexcept;

  // Меняет вместимость места для бонуса посещаемости. false: такого id нет.
  bool set_capacity(VenueId id, std::uint32_t capacity) noexcept;

  // Меняет стоимость содержания места (клампится в 0..kMaxUpkeep: NaN -> 0,
  // +inf -> kMaxUpkeep, чтобы кеш не становился inf и каст в int64 в
  // экономике не давал UB). false: такого id нет. Кеш daily_upkeep
  // пересчитывается сразу для активного места; неактивное место в кеш не
  // входит и учтётся при set_active(true).
  bool set_upkeep(VenueId id, float upkeep) noexcept;

  // --- чтение ------------------------------------------------------------
  const Venue* venue(VenueId id) const noexcept;
  const std::vector<Venue>& venues() const noexcept {
    return venues_;
  }
  std::size_t venue_count() const noexcept {
    return venues_.size();
  }
  std::size_t active_count() const noexcept {
    return active_count_;
  }
  // Сумма upkeep активных мест за день (кеш daily_upkeep()).
  float active_upkeep() const noexcept {
    return active_upkeep_;
  }
  bool empty() const noexcept {
    return venues_.empty();
  }

  // --- ежедневный вклад --------------------------------------------------
  // Бонус активных мест за день. pop == 0 или нет активных мест — нули.
  // O(1), без аллокаций. Регистрирует mood_delta как применённый за сутки
  // дневной бонус: он становится базой бюджета посещаемости до старта дня.
  // Вызывать в начале суток до мутаций мест/тюнинга и до attendance_for_day.
  CultureBonus daily_bonus(std::uint32_t pop) noexcept;

  // --- посещаемость и дневной бюджет (M41-CULTURE-02 / M44-CULTURE-03) ----
  // Явно начинает день: сбрасывает израсходованный бюджет посещаемости.
  // Повторный вызов с тем же днём — no-op (бюджет не возвращается). Любой
  // другой день (в том числе меньший после перезагрузки часов) начинает день
  // заново. Начисление (attendance_bonus/attendance_for_day) делает то же при
  // смене переданного day, поэтому «забыть начать день» невозможно.
  void begin_day(std::uint32_t day) noexcept;
  std::uint32_t attendance_day() const noexcept {
    return attendance_day_;
  }
  bool attendance_day_started() const noexcept {
    return attendance_day_started_;
  }
  // Дневной бюджет посещаемости: max_mood_bonus − зафиксированный на день
  // daily_bonus(pop).mood_delta. До старта дня берётся зарегистрированный
  // вызовом daily_bonus результат (или текущий расчёт, если его не было).
  // Неотрицателен; при пустой/нулевой культуре равен max_mood_bonus.
  float attendance_budget() const noexcept;
  // Израсходовано за текущий день, 0..attendance_budget(). При сжатии
  // max_mood_bonus через set_tuning отчёт клампится, но накопленное не
  // забывается: возврат max вверх не выдаёт бюджет второй раз.
  float attendance_used() const noexcept;
  // Остаток дневного бюджета. После set_tuning с меньшим max_mood_bonus
  // может стать 0, но не отрицательным.
  float attendance_remaining() const noexcept;

  // Начисляет бонус посещаемости за день `day` с учётом дневного бюджета и
  // возвращает выданную часть: min(preview, attendance_remaining()). При
  // смене day бюджет сбрасывается. Сумма посещаемости за день не превышает
  // attendance_budget(), то есть daily_bonus(pop).mood_delta + посещаемость
  // <= max_mood_bonus; мутации мест/тюнинга после daily_bonus(pop) этот
  // потолок не расширяют. Неактивное/неизвестное место, capacity == 0 или
  // visitors == 0 — 0 и бюджет не тратит.
  float attendance_bonus(std::uint32_t day, VenueId id, std::uint32_t visitors) noexcept;

  // То же для всех мест одним проходом по venues() за день `day`: visitors[i]
  // — число посетителей места venues()[i]. Если visitors короче, оставшиеся
  // места считаются без посетителей. При смене day бюджет сбрасывается.
  // Возвращает суммарный выданный бонус дня (<= attendance_budget()).
  // O(venues()), без поиска по id и без аллокаций.
  float attendance_for_day(std::uint32_t day, std::span<const std::uint32_t> visitors) noexcept;

  // Чистый preview без списания бюджета (UI/прогноз): тот же расчёт, что
  // использует начисление. Ничего не меняет.
  float attendance_preview(VenueId id, std::uint32_t visitors) const noexcept;

  // --- праздники ---------------------------------------------------------
  // Пробует провести праздник в день `day`. false: pop < festival_min_pop,
  // не прошёл cooldown или день идёт назад. true: праздник проведён ровно
  // один раз; last_festival_bonus() содержит разовый бонус. Rng трогается
  // только при true, поэтому отклонённые вызовы не сдвигают поток.
  bool maybe_festival(std::uint32_t day, std::uint32_t pop, Rng& rng) noexcept;

  float last_festival_bonus() const noexcept {
    return last_festival_bonus_;
  }
  std::uint32_t last_festival_day() const noexcept {
    return last_festival_day_;
  }
  std::uint32_t festival_count() const noexcept {
    return festival_count_;
  }

  // --- ценность ----------------------------------------------------------
  // quality01 * вес редкости вида; 0 для неизвестного/неактивного места.
  float art_value(VenueId id) const noexcept;

  // Оценка owned-памяти (ёмкость вектора мест), байты.
  std::size_t memory_bytes() const noexcept;

  // Удаляет места и сбрасывает кеш, счётчик id, историю праздников и
  // дневной бюджет посещаемости.
  void clear() noexcept;

private:
  const Venue* find_venue(VenueId id) const noexcept;
  Venue* find_venue(VenueId id) noexcept;
  // Прибавляет (add == true) или вычитает вклад активного места из кеша.
  void apply_active_contribution(const Venue& venue, bool add) noexcept;
  // Чистый расчёт дневного бонуса (для бюджета-фолбэка до старта дня).
  CultureBonus compute_daily_bonus(std::uint32_t pop) const noexcept;
  // mood_delta, уже применённый за сутки для расчёта бюджета посещаемости:
  // зафиксированный на день или зарегистрированный daily_bonus до старта дня.
  float budget_daily_mood() const noexcept;
  // Начинает день day, если он ещё не начат или отличается от текущего.
  void ensure_day(std::uint32_t day) noexcept;
  // Списывает raw из дневного бюджета и возвращает выданную часть.
  float grant_attendance(float raw) noexcept;

  CultureTuning tuning_{};
  std::vector<Venue> venues_;
  VenueId next_id_ = 0;
  float mood_quality_sum_ = 0.0f;
  float social_quality_sum_ = 0.0f;
  std::size_t active_count_ = 0;
  std::uint32_t last_festival_day_ = 0;
  std::uint32_t festival_count_ = 0;
  float last_festival_bonus_ = 0.0f;
  bool festival_held_ = false;
  float active_upkeep_ = 0.0f;
  std::uint32_t attendance_day_ = 0;
  float attendance_used_ = 0.0f;
  bool attendance_day_started_ = false;
  // Зафиксированный на текущий день mood_delta daily_bonus (не зависит от
  // последующих мутаций мест/тюнинга).
  float attendance_day_daily_mood_ = 0.0f;
  // Зарегистрированный daily_bonus mood_delta для следующего старта дня.
  // Хранится максимум за окно: лишний вызов после мутации не поднимет бюджет.
  float booked_daily_mood_ = 0.0f;
  bool booked_daily_valid_ = false;
};

// Сумма upkeep активных мест за день (M41-CULTURE-02). Неактивные места в
// содержание не входят. Чистый O(1)-вызов без аллокаций.
float daily_upkeep(const CultureSystem& culture) noexcept;

// Бонус посещаемости списывается через CultureSystem::attendance_bonus() /
// attendance_for_day(): у модуля нет свободной функции без бюджета, иначе
// дневной потолок max_mood_bonus можно было бы обойти, суммируя preview.

} // namespace nd
