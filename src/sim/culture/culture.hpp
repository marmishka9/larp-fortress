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
//     мест — нулевой бонус. Вызов чистый (const) и не аллоцирует;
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
//     стекается бесконечно. begin_day(day) сбрасывает израсходованное,
//     attendance_bonus(id, visitors) списывает из остатка и возвращает
//     выданную часть, attendance_for_day(visitors) делает то же одним
//     проходом по venues(). Сумма бонусов посещаемости за день не превышает
//     CultureTuning::max_mood_bonus. Если begin_day() не вызывали, первый
//     вызов начисления сам стартует день 0, поэтому стек «без дня» невозможен.
//     Выбран именно бюджет, а не охват min(1, sum(capacity)/pop): охват
//     менял бы daily_bonus и штрафовал маленькие колонии дважды (за население
//     и за вместимость); бюджет же ограничивает ровно посещаемость.
//
// Веса видов (доли quality01, складываются по активным местам):
//   * Shrine: mood 1.00, social 0.25;
//   * Tavern: mood 0.25, social 1.00;
//   * Art:    mood 0.75, social 0.50.
// Поэтому и настроение, и социалка растут и от числа, и от качества мест.
//
// Бюджет (docs/PERFORMANCE.md §2, acceptance M31-CULTURE-01): 1000 мест x
// 1000 дней < 5 мс Debug. Суммы по активным местам кешируются при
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
  // Кеш quality01 / capacity для бонуса посещаемости (0 при capacity == 0).
  // Система обновляет его в add_venue/set_quality/set_capacity; наружу для
  // чтения используйте attendance_preview(), а не это поле.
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
  // Добавляет место; quality01 клампится в 0..1, upkeep — в >= 0. Возвращает
  // id или kNoVenue для невалидного вида (Count/вне enum). Место создаётся
  // активным.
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

  // Меняет стоимость содержания места (клампится в >= 0). false: такого id
  // нет. Кеш daily_upkeep пересчитывается сразу для активного места;
  // неактивное место в кеш не входит и учтётся при set_active(true).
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
  // Чистый, O(1), без аллокаций.
  CultureBonus daily_bonus(std::uint32_t pop) const noexcept;

  // --- посещаемость и дневной бюджет (M41-CULTURE-02 / M44-CULTURE-03) ----
  // Начинает день: сбрасывает израсходованный бюджет посещаемости. Повторный
  // вызов с тем же днём — no-op (бюджет не возвращается). Любой другой день
  // (в том числе меньший после перезагрузки часов) начинает день заново.
  void begin_day(std::uint32_t day) noexcept;
  std::uint32_t attendance_day() const noexcept {
    return attendance_day_;
  }
  bool attendance_day_started() const noexcept {
    return attendance_day_started_;
  }
  // Израсходовано за текущий день, 0..max_mood_bonus.
  float attendance_used() const noexcept {
    return attendance_used_;
  }
  // Остаток дневного бюджета. После set_tuning с меньшим max_mood_bonus
  // может стать 0, но не отрицательным.
  float attendance_remaining() const noexcept;

  // Начисляет бонус посещаемости с учётом дневного бюджета и возвращает
  // выданную часть: min(preview, attendance_remaining()). Сумма за день не
  // превышает max_mood_bonus. Неактивное/неизвестное место, capacity == 0 или
  // visitors == 0 — 0 и бюджет не тратит. Первый вызов без begin_day()
  // стартует день 0.
  float attendance_bonus(VenueId id, std::uint32_t visitors) noexcept;

  // То же для всех мест одним проходом по venues(): visitors[i] — число
  // посетителей места venues()[i]. Если visitors короче, оставшиеся места
  // считаются без посетителей. Возвращает суммарный выданный бонус дня
  // (<= max_mood_bonus). O(venues()), без поиска по id и без аллокаций.
  float attendance_for_day(std::span<const std::uint32_t> visitors) noexcept;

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
};

// Сумма upkeep активных мест за день (M41-CULTURE-02). Неактивные места в
// содержание не входят. Чистый O(1)-вызов без аллокаций.
float daily_upkeep(const CultureSystem& culture) noexcept;

// Бонус посещаемости списывается через CultureSystem::attendance_bonus() /
// attendance_for_day(): у модуля нет свободной функции без бюджета, иначе
// дневной потолок max_mood_bonus можно было бы обойти, суммируя preview.

} // namespace nd
