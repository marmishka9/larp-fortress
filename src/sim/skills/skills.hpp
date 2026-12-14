#pragma once

// ---------------------------------------------------------------------------
// src/sim/skills/skills.hpp — навыки и опыт жителя (M5-SKILLS-02).
//
// Зона: src/sim/skills/** (AGENTS.md §2). Контракты: include/contracts/core.hpp
// (SkillId), include/contracts/data.hpp (SkillDef, Registry).
//
// Набор навыков фиксирован docs/SPEC.md §7.1: 38 навыков (перечисление Skill).
// Логический id навыка — 1..38; 0 не используется, как kInvalidDef в
// contracts/core.hpp. SkillDef из data.hpp задаёт max_level (schema
// data/schema/skill.schema.json: 1..100); система дополнительно ограничивает
// уровень значением kMaxSkillLevel = 20 (docs/SPEC.md §7.1).
//
// Опыт:
//   * уровень 0 — 0 xp;
//   * порог следующего уровня растёт линейно: base * (level + 1),
//     накопленный порог уровня L — base * L * (L + 1) / 2;
//   * gain_xp добавляет очки насыщающе: выше порога max_level xp не растёт,
//     поэтому уровень никогда не выходит за 0..max_level;
//   * xp_to_next — сколько очков осталось до следующего уровня (0 на потолке);
//   * rust (спад/ржавчина) вычитает опыт, но не ниже 0; уровень
//     пересчитывается и не может стать отрицательным.
//
// Рост за работу и обучение (M5-SKILLS-02):
//   * practice() — опыт за единицы работы: amount = work_units * xp_per_unit.
//     Одна игровая операция поднимает уровень не более чем на 1, поэтому
//     большой заказ не «проскакивает» несколько уровней;
//   * learn_from_mentor() — ученик получает опыт, только если наставник строго
//     выше по этому навыку; темп растёт с разницей уровней. Наставник не
//     меняется, его SkillSystem передаётся константной ссылкой;
//   * advance_idle() — течение времени без практики: после kRustGraceHours
//     каждый час теряется rust_xp_per_hour(level) опыта. Чем выше уровень,
//     тем медленнее ржавчина. Любая практика/опыт сбрасывают счётчик простоя
//     этого навыка, поэтому ржавеют только непрактикуемые навыки.
//
// Свободные функции обучения/деградации (M30-SKILLS-02):
//   * mentor_bonus() — линейный бонус от уровня учителя: 0 при уровне 0,
//     ровно 1.0 при kMaxSkillLevel, выше потолка зажимается;
//   * teach() — ученик получает kMentorXpPerHour * hours * (1 + mentor_bonus)
//     опыта, учитель — kTeachTeacherXpShare от фактически полученного учеником
//     опыта; уровни не выходят за max_level;
//   * rust() — явная деградация без практики: game_hours *
//     rust_xp_per_hour(level) опыта, но не ниже 0 уровня. Не трогает счётчик
//     простоя; для «времени само по себе» есть advance_idle().
//
// Легендарный навык — уровень kLegendarySkillLevel (глобальный потолок 20).
// Он даёт дополнительный бонус к скорости и качеству сверх линейного.
//
// Бонусы: множители скорости работы и качества результата растут линейно от
// уровня. Они не меняют состояние, поэтому безопасны в горячем пути.
//
// Глобального изменяемого состояния нет: всё состояние — поля SkillSystem,
// таблица ключей навыков — immutable constexpr. Время приходит снаружи через
// advance_idle(), собственных часов и статиков у системы нет. Класс не
// аллоцирует память, поэтому 10k действий не дают утечек (проверяется в
// tests/sim/skills/**).
// ---------------------------------------------------------------------------

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "contracts/core.hpp"
#include "contracts/data.hpp"

namespace nd {

// Логический уровень выше 20 в v0.1 не используется (docs/SPEC.md §7.1).
inline constexpr std::uint8_t kMaxSkillLevel = 20;

// Базовый опыт за уровень 1.Накопленный порог L — kBaseSkillXp * L * (L + 1) / 2.
inline constexpr std::uint32_t kBaseSkillXp = 100;

// Бонусы за один уровень. На 20 уровне: скорость +40%, качество +30%.
inline constexpr float kSkillSpeedPerLevel = 0.02f;
inline constexpr float kSkillQualityPerLevel = 0.015f;

// Ржавчина: первые kRustGraceHours игровых часов без практики бесплатны, затем
// каждый час теряется kRustXpPerHour / (1 + kRustLevelResistance * level)
// опыта, то есть высокие уровни ржавеют медленнее.
inline constexpr float kRustGraceHours = 24.0f;
inline constexpr float kRustXpPerHour = 4.0f;
inline constexpr float kRustLevelResistance = 0.05f;

// Наставник: ученик получает kMentorXpPerHour опыта в час, умноженные на
// (1 + kMentorBonusPerLevel * разница уровней). Наставник обязан быть строго
// выше ученика, иначе обучения нет.
inline constexpr float kMentorXpPerHour = 6.0f;
inline constexpr float kMentorBonusPerLevel = 0.1f;

// Доля фактического опыта ученика, которую получает учитель за teach().
inline constexpr float kTeachTeacherXpShare = 0.25f;

// Легендарный навык — глобальный потолок уровня; сверх линейного бонуса он
// добавляет фиксированные проценты к скорости и качеству.
inline constexpr std::uint8_t kLegendarySkillLevel = 20;
inline constexpr float kLegendarySpeedBonus = 0.10f;
inline constexpr float kLegendaryQualityBonus = 0.05f;

// Фиксированный набор навыков docs/SPEC.md §7.1. Значение — стабильный
// логический id 1..38; Skill::Count — граница массива, а не навык.
enum class Skill : SkillId {
  Mining = 1,
  Construction,
  Carpentry,
  Masonry,
  Metalworking,
  Turning,
  Milling,
  Welding,
  Electronics,
  Chemistry,
  OilRefining,
  Medicine,
  Surgery,
  Pharmacy,
  Care,
  Cooking,
  Brewing,
  Farming,
  AnimalHusbandry,
  Butchery,
  Leatherworking,
  Tailoring,
  Hunting,
  Fishing,
  Foraging,
  Shooting,
  Melee,
  Throwing,
  Explosives,
  Driving,
  DronePiloting,
  Mechanics,
  Repair,
  Logistics,
  Trade,
  Persuasion,
  Leadership,
  Scouting,
  Count
};

inline constexpr std::size_t kSkillCount = 38;
static_assert(static_cast<std::size_t>(Skill::Count) == kSkillCount + 1,
              "Skill::Count must follow the 38th skill");

// Индекс в массивах состояния. Для Skill::Count/невалидного значения результат
// не определён; используйте is_valid_skill() до вызова.
constexpr std::size_t skill_index(Skill skill) noexcept {
  return static_cast<std::size_t>(static_cast<SkillId>(skill) - 1);
}

constexpr bool is_valid_skill(Skill skill) noexcept {
  const SkillId id = static_cast<SkillId>(skill);
  return id >= 1 && id <= static_cast<SkillId>(kSkillCount);
}

// Полный ключ дефа ("skill:mining"). Для невалидного навыка — пустая строка.
std::string_view skill_key(Skill skill) noexcept;

// Накопленный опыт, необходимый для уровня level. level и max_level
// зажимаются: level 0 -> 0, level >= max_level -> порог max_level.
std::uint32_t xp_for_level(std::uint8_t level, std::uint8_t max_level = kMaxSkillLevel) noexcept;

// Темп ржавчины (опыт/час) для уровня level: kRustXpPerHour /
// (1 + kRustLevelResistance * level). Чистая функция, не меняет состояние.
float rust_xp_per_hour(std::uint8_t level) noexcept;

// Множители, которые система отдаёт работе/качеству.
struct SkillBonus {
  float speed = 1.0f;   // множитель скорости работы, >= 1
  float quality = 1.0f; // множитель качества результата, >= 1
};

using SkillLevels = std::array<std::uint8_t, kSkillCount>;

// Состояние навыков одного жителя. Копируется побайтово, не аллоцирует.
class SkillSystem {
public:
  SkillSystem() noexcept : max_levels_(default_max_levels()) {}

  // max_levels[i] — потолок i-го навыка (0/значения > 20 зажимаются в
  // set_max_level). Индекс — skill_index(Skill), см. kSkillCount.
  explicit SkillSystem(const SkillLevels& max_levels) noexcept;

  static SkillLevels default_max_levels() noexcept;

  // Добавляет опыт. Возвращает число полученных уровней (0, если amount == 0,
  // навык невалиден или уровень уже на потолке). Опыт насыщается на пороге
  // max_level, переполнения uint32 нет. В отличие от practice(), это «сырое»
  // начисление (эффекты, сейв, отладка) и может поднять сразу несколько
  // уровней. Опыт считается практикой и сбрасывает счётчик ржавчины.
  std::uint8_t gain_xp(Skill skill, std::uint32_t amount) noexcept;

  // Опыт за работу: amount = work_units * xp_per_unit (дробная часть
  // отбрасывается). Уровень растёт не более чем на 1 за вызов; возвращает
  // полученные уровни (0 или 1). Работа засчитывается как практика и
  // сбрасывает простой навыка даже при amount < 1.
  std::uint8_t practice(Skill skill, float work_units, float xp_per_unit) noexcept;

  // Обучение у наставника: опыт ученика по навыку skill. Обучение идёт, только
  // если наставник строго выше ученика; темп —
  // kMentorXpPerHour * (1 + kMentorBonusPerLevel * разница уровней).
  // Уровень ученика растёт не более чем на 1 за вызов; наставник не меняется.
  std::uint8_t learn_from_mentor(Skill skill, const SkillSystem& mentor, float hours) noexcept;

  // Спад/ржавчина: убирает floor(game_hours * xp_per_hour) опыта, но не ниже 0.
  // Возвращает число потерянных уровней. Отрицательные/NaN аргументы — no-op.
  std::uint8_t rust(Skill skill, float game_hours, float xp_per_hour) noexcept;

  // Течение времени без практики для всех 38 навыков сразу. После
  // kRustGraceHours простоя каждый час теряется rust_xp_per_hour(level) опыта;
  // накопленный простой насыщается на grace, поэтому повторные вызовы не
  // теряют больше положенного. Возвращает суммарное число потерянных уровней
  // (насыщается на 255). Отрицательные/NaN часы — no-op.
  std::uint8_t advance_idle(float game_hours) noexcept;

  // Игровые часы без практики, накопленные навыком (0..kRustGraceHours после
  // первого срабатывания ржавчины). Для тестов/отладки.
  float idle_hours(Skill skill) const noexcept;

  // Легендарный навык: уровень достиг kLegendarySkillLevel (глобальный потолок).
  bool is_legendary(Skill skill) const noexcept;

  std::uint8_t level(Skill skill) const noexcept;
  std::uint32_t xp(Skill skill) const noexcept;

  // Остаток опыта до следующего уровня; 0, если достигнут max_level.
  std::uint32_t xp_to_next(Skill skill) const noexcept;

  std::uint8_t max_level(Skill skill) const noexcept;

  // Потолок зажимается в 1..kMaxSkillLevel. Текущий уровень и опыт
  // пересчитываются, поэтому понижение потолка не оставляет уровень выше него.
  void set_max_level(Skill skill, std::uint8_t max_level) noexcept;

  SkillBonus bonus(Skill skill) const noexcept;
  float speed_multiplier(Skill skill) const noexcept;
  float quality_multiplier(Skill skill) const noexcept;

  // Подтягивает max_level каждого навыка из SkillDef текущего набора дефов по
  // ключу skill_key(). Отсутствующий деф оставляет текущий потолок.
  // Registry должен ссылаться на загруженный набор (не default-constructed).
  void configure(const Registry& registry) noexcept;

private:
  struct Track {
    std::uint32_t xp = 0;
    std::uint8_t level = 0;
    float idle_hours = 0.0f; // часы без практики, насыщаются на kRustGraceHours
  };

  // Начисляет опыт с необязательным ограничением «не более +1 уровня».
  // Возвращает полученные уровни.
  std::uint8_t grant_xp(Track& track, std::uint8_t max_level, std::uint32_t amount,
                        bool one_level_limit) noexcept;

  void recompute(Track& track, std::uint8_t max_level) noexcept;

  std::array<Track, kSkillCount> tracks_{};
  SkillLevels max_levels_{};
};

// Бонус наставника к обучению: линейно растёт от 0 (учитель 0 уровня) до 1.0
// (учитель на kMaxSkillLevel). Уровни выше потолка зажимаются, поэтому
// результат всегда в [0, 1]. Чистая функция, состояние не меняет.
float mentor_bonus(std::uint8_t teacher_level) noexcept;

// Обучение: ученик получает kMentorXpPerHour * game_hours * (1 + бонус)
// опыта, учитель — kTeachTeacherXpShare от фактически полученного учеником
// опыта. Опыт насыщается на max_level, поэтому уровни не выходят за границы.
// Возвращает фактический прирост опыта ученика (0 при no-op). Нулевые,
// отрицательные и NaN часы, а также невалидный навык — no-op. Детерминирована:
// без ГСЧ, часов и глобального состояния.
float teach(SkillSystem& teacher, SkillSystem& student, Skill skill, float game_hours) noexcept;

// Явная деградация без практики: теряет floor(game_hours *
// rust_xp_per_hour(текущий уровень)) опыта, но не ниже 0 уровня. Отрицательные
// и NaN часы — no-op. Счётчик простоя не меняется (для него есть advance_idle).
void rust(SkillSystem& skills, Skill skill, float game_hours) noexcept;

} // namespace nd
