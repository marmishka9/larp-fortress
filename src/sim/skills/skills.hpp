#pragma once

// ---------------------------------------------------------------------------
// src/sim/skills/skills.hpp — навыки и опыт жителя (M5-SKILLS-01).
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
// Бонусы: множители скорости работы и качества результата растут линейно от
// уровня. Они не меняют состояние, поэтому безопасны в горячем пути.
//
// Глобального изменяемого состояния нет: всё состояние — поля SkillSystem,
// таблица ключей навыков — immutable constexpr. Класс не аллоцирует память,
// поэтому 10k действий не дают утечек (проверяется в tests/sim/skills/**).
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
  // max_level, переполнения uint32 нет.
  std::uint8_t gain_xp(Skill skill, std::uint32_t amount) noexcept;

  // Спад/ржавчина: убирает floor(game_hours * xp_per_hour) опыта, но не ниже 0.
  // Возвращает число потерянных уровней. Отрицательные/NaN аргументы — no-op.
  std::uint8_t rust(Skill skill, float game_hours, float xp_per_hour) noexcept;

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
  };

  void recompute(Track& track, std::uint8_t max_level) noexcept;

  std::array<Track, kSkillCount> tracks_{};
  SkillLevels max_levels_{};
};

} // namespace nd
