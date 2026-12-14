// src/sim/skills/skills.cpp — навыки и опыт жителя (M5-SKILLS-01).
//
// Зона: src/sim/skills/** (AGENTS.md §2). Формулы и единицы — в skills.hpp.
//
// Порог уровня L: kBaseSkillXp * L * (L + 1) / 2. Опыт хранится как
// накопленное число (0..порог потолка), поэтому уровень — чистая функция от
// xp и max_level и пересчитывается после каждого изменения. Это исключает
// рассинхронизацию xp/level при спаде и смене потолка.

#include "skills.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string_view>

namespace nd {

namespace {

constexpr std::array<std::string_view, kSkillCount> kSkillKeys = {
    "skill:mining",           "skill:construction", "skill:carpentry",
    "skill:masonry",          "skill:metalworking", "skill:turning",
    "skill:milling",          "skill:welding",      "skill:electronics",
    "skill:chemistry",        "skill:oil_refining", "skill:medicine",
    "skill:surgery",          "skill:pharmacy",     "skill:care",
    "skill:cooking",          "skill:brewing",      "skill:farming",
    "skill:animal_husbandry", "skill:butchery",     "skill:leatherworking",
    "skill:tailoring",        "skill:hunting",      "skill:fishing",
    "skill:foraging",         "skill:shooting",     "skill:melee",
    "skill:throwing",         "skill:explosives",   "skill:driving",
    "skill:drone_piloting",   "skill:mechanics",    "skill:repair",
    "skill:logistics",        "skill:trade",        "skill:persuasion",
    "skill:leadership",       "skill:scouting",
};

constexpr std::uint8_t clamp_max_level(std::uint8_t level) noexcept {
  if (level < 1) {
    return 1;
  }
  return level > kMaxSkillLevel ? kMaxSkillLevel : level;
}

std::uint32_t xp_threshold(std::uint8_t level, std::uint8_t max_level) noexcept {
  const std::uint8_t capped = level > max_level ? max_level : level;
  const std::uint64_t l = capped;
  return static_cast<std::uint32_t>(static_cast<std::uint64_t>(kBaseSkillXp) * l * (l + 1) / 2);
}

std::uint32_t saturate_xp(double amount) noexcept {
  constexpr double kMax = static_cast<double>(std::numeric_limits<std::uint32_t>::max());
  if (!(amount > 0.0)) {
    return 0;
  }
  return amount >= kMax ? std::numeric_limits<std::uint32_t>::max()
                        : static_cast<std::uint32_t>(amount);
}

std::uint8_t level_for_xp(std::uint32_t xp, std::uint8_t max_level) noexcept {
  std::uint8_t level = 0;
  while (level < max_level && xp >= xp_threshold(static_cast<std::uint8_t>(level + 1), max_level)) {
    ++level;
  }
  return level;
}

std::uint32_t cap_for_level(std::uint8_t max_level) noexcept {
  return xp_threshold(max_level, max_level);
}

} // namespace

std::string_view skill_key(Skill skill) noexcept {
  if (!is_valid_skill(skill)) {
    return {};
  }
  return kSkillKeys[skill_index(skill)];
}

std::uint32_t xp_for_level(std::uint8_t level, std::uint8_t max_level) noexcept {
  return xp_threshold(level, max_level);
}

float rust_xp_per_hour(std::uint8_t level) noexcept {
  return kRustXpPerHour / (1.0f + kRustLevelResistance * static_cast<float>(level));
}

float mentor_bonus(std::uint8_t teacher_level) noexcept {
  const std::uint8_t capped = teacher_level > kMaxSkillLevel ? kMaxSkillLevel : teacher_level;
  return static_cast<float>(capped) / static_cast<float>(kMaxSkillLevel);
}

SkillLevels SkillSystem::default_max_levels() noexcept {
  SkillLevels levels{};
  levels.fill(kMaxSkillLevel);
  return levels;
}

SkillSystem::SkillSystem(const SkillLevels& max_levels) noexcept
    : max_levels_(default_max_levels()) {
  for (std::size_t i = 0; i < kSkillCount; ++i) {
    max_levels_[i] = clamp_max_level(max_levels[i]);
  }
}

void SkillSystem::recompute(Track& track, std::uint8_t max_level) noexcept {
  const std::uint32_t cap = cap_for_level(max_level);
  if (track.xp > cap) {
    track.xp = cap;
  }
  track.level = level_for_xp(track.xp, max_level);
}

std::uint8_t SkillSystem::grant_xp(Track& track, std::uint8_t max_level, std::uint32_t amount,
                                   bool one_level_limit) noexcept {
  const std::uint8_t old_level = track.level;
  const std::uint32_t cap = cap_for_level(max_level);

  // Игровая операция (работа/наставник) не может перешагнуть больше одного
  // уровня: опыт упирается в порог следующего уровня, остаток не копится.
  std::uint32_t limit = cap;
  if (one_level_limit && old_level < max_level) {
    limit = xp_threshold(static_cast<std::uint8_t>(old_level + 1), max_level);
  }

  if (amount > 0 && track.xp < limit) {
    const std::uint64_t sum = static_cast<std::uint64_t>(track.xp) + amount;
    track.xp = sum > limit ? limit : static_cast<std::uint32_t>(sum);
  }

  track.level = level_for_xp(track.xp, max_level);
  return track.level > old_level ? static_cast<std::uint8_t>(track.level - old_level) : 0;
}

std::uint8_t SkillSystem::gain_xp(Skill skill, std::uint32_t amount) noexcept {
  if (!is_valid_skill(skill) || amount == 0) {
    return 0;
  }

  const std::size_t index = skill_index(skill);
  Track& track = tracks_[index];
  track.idle_hours = 0.0f; // опыт — это практика, простой сбрасывается
  return grant_xp(track, max_levels_[index], amount, false);
}

std::uint8_t SkillSystem::practice(Skill skill, float work_units, float xp_per_unit) noexcept {
  if (!is_valid_skill(skill) || !(work_units > 0.0f) || !(xp_per_unit > 0.0f)) {
    return 0;
  }

  const std::size_t index = skill_index(skill);
  Track& track = tracks_[index];
  track.idle_hours = 0.0f; // даже неполное очко работы — это практика

  const double gain = static_cast<double>(work_units) * static_cast<double>(xp_per_unit);
  return grant_xp(track, max_levels_[index], saturate_xp(gain), true);
}

std::uint8_t SkillSystem::learn_from_mentor(Skill skill, const SkillSystem& mentor,
                                            float hours) noexcept {
  if (!is_valid_skill(skill) || !(hours > 0.0f)) {
    return 0;
  }

  const std::uint8_t mentor_level = mentor.level(skill);
  const std::uint8_t apprentice_level = level(skill);
  if (mentor_level <= apprentice_level) {
    return 0; // наставник должен быть строго выше ученика
  }

  const double diff = static_cast<double>(mentor_level) - static_cast<double>(apprentice_level);
  const double rate = static_cast<double>(kMentorXpPerHour) *
                      (1.0 + static_cast<double>(kMentorBonusPerLevel) * diff);
  const double gain = rate * static_cast<double>(hours);

  const std::size_t index = skill_index(skill);
  Track& track = tracks_[index];
  track.idle_hours = 0.0f; // обучение — тоже практика
  return grant_xp(track, max_levels_[index], saturate_xp(gain), true);
}

std::uint8_t SkillSystem::rust(Skill skill, float game_hours, float xp_per_hour) noexcept {
  if (!is_valid_skill(skill) || !(game_hours > 0.0f) || !(xp_per_hour > 0.0f)) {
    return 0;
  }

  const double loss = static_cast<double>(game_hours) * static_cast<double>(xp_per_hour);
  if (!(loss > 0.0)) {
    return 0;
  }

  constexpr double kMaxLoss = static_cast<double>(std::numeric_limits<std::uint32_t>::max());
  const std::uint32_t amount = loss >= kMaxLoss ? std::numeric_limits<std::uint32_t>::max()
                                                : static_cast<std::uint32_t>(loss);

  const std::size_t index = skill_index(skill);
  Track& track = tracks_[index];
  const std::uint8_t old_level = track.level;
  track.xp = amount >= track.xp ? 0 : track.xp - amount;
  recompute(track, max_levels_[index]);
  return track.level < old_level ? static_cast<std::uint8_t>(old_level - track.level) : 0;
}

std::uint8_t SkillSystem::advance_idle(float game_hours) noexcept {
  if (!(game_hours > 0.0f)) {
    return 0;
  }

  std::uint32_t lost_total = 0;
  for (std::size_t i = 0; i < kSkillCount; ++i) {
    Track& track = tracks_[i];
    if (track.xp == 0) {
      continue; // нечему ржаветь, счётчик простоя не нужен
    }

    track.idle_hours += game_hours;
    if (track.idle_hours <= kRustGraceHours) {
      continue;
    }

    const double active = static_cast<double>(track.idle_hours - kRustGraceHours);
    const std::uint32_t amount =
        saturate_xp(active * static_cast<double>(rust_xp_per_hour(track.level)));
    const std::uint8_t old_level = track.level;
    track.xp = amount >= track.xp ? 0 : track.xp - amount;
    // Окно простоя уже израсходовано: дальше каждый час ржавеет сразу.
    track.idle_hours = kRustGraceHours;
    recompute(track, max_levels_[i]);
    if (track.level < old_level) {
      lost_total += static_cast<std::uint32_t>(old_level - track.level);
    }
  }

  return lost_total > std::numeric_limits<std::uint8_t>::max()
             ? std::numeric_limits<std::uint8_t>::max()
             : static_cast<std::uint8_t>(lost_total);
}

float teach(SkillSystem& teacher, SkillSystem& student, Skill skill, float game_hours) noexcept {
  if (!is_valid_skill(skill) || !(game_hours > 0.0f)) {
    return 0.0f;
  }

  // Опыт «практики» — тот же темп, что у member-обучения, но бонус считается
  // от абсолютного уровня учителя, а не от разницы уровней.
  const double practice_xp =
      static_cast<double>(kMentorXpPerHour) * static_cast<double>(game_hours);
  const double bonus = static_cast<double>(mentor_bonus(teacher.level(skill)));
  const std::uint32_t student_amount = saturate_xp(practice_xp * (1.0 + bonus));

  const std::uint32_t student_before = student.xp(skill);
  student.gain_xp(skill, student_amount);
  const std::uint32_t student_gained = student.xp(skill) - student_before;

  // Учитель получает долю от фактического прироста ученика: у насыщенного
  // потолком ученика учитель не может «фармить» опыт.
  const std::uint32_t teacher_amount =
      saturate_xp(static_cast<double>(student_gained) * static_cast<double>(kTeachTeacherXpShare));
  if (teacher_amount > 0) {
    teacher.gain_xp(skill, teacher_amount);
  }

  return static_cast<float>(student_gained);
}

void rust(SkillSystem& skills, Skill skill, float game_hours) noexcept {
  if (!is_valid_skill(skill) || !(game_hours > 0.0f)) {
    return;
  }
  // Темп ржавчины зависит от текущего уровня; member rust сам насыщает потерю
  // и не опускает опыт/уровень ниже нуля.
  skills.rust(skill, game_hours, rust_xp_per_hour(skills.level(skill)));
}

std::uint8_t SkillSystem::level(Skill skill) const noexcept {
  return is_valid_skill(skill) ? tracks_[skill_index(skill)].level : 0;
}

std::uint32_t SkillSystem::xp(Skill skill) const noexcept {
  return is_valid_skill(skill) ? tracks_[skill_index(skill)].xp : 0;
}

float SkillSystem::idle_hours(Skill skill) const noexcept {
  return is_valid_skill(skill) ? tracks_[skill_index(skill)].idle_hours : 0.0f;
}

bool SkillSystem::is_legendary(Skill skill) const noexcept {
  return is_valid_skill(skill) && level(skill) >= kLegendarySkillLevel;
}

std::uint32_t SkillSystem::xp_to_next(Skill skill) const noexcept {
  if (!is_valid_skill(skill)) {
    return 0;
  }

  const std::size_t index = skill_index(skill);
  const Track& track = tracks_[index];
  const std::uint8_t max_level = max_levels_[index];
  if (track.level >= max_level) {
    return 0;
  }

  const std::uint32_t next = xp_threshold(static_cast<std::uint8_t>(track.level + 1), max_level);
  return next > track.xp ? next - track.xp : 0;
}

std::uint8_t SkillSystem::max_level(Skill skill) const noexcept {
  return is_valid_skill(skill) ? max_levels_[skill_index(skill)] : 0;
}

void SkillSystem::set_max_level(Skill skill, std::uint8_t max_level) noexcept {
  if (!is_valid_skill(skill)) {
    return;
  }

  const std::size_t index = skill_index(skill);
  max_levels_[index] = clamp_max_level(max_level);
  recompute(tracks_[index], max_levels_[index]);
}

SkillBonus SkillSystem::bonus(Skill skill) const noexcept {
  const std::uint8_t skill_level = level(skill);
  const float legendary_speed = is_legendary(skill) ? kLegendarySpeedBonus : 0.0f;
  const float legendary_quality = is_legendary(skill) ? kLegendaryQualityBonus : 0.0f;
  return SkillBonus{1.0f + kSkillSpeedPerLevel * static_cast<float>(skill_level) + legendary_speed,
                    1.0f + kSkillQualityPerLevel * static_cast<float>(skill_level) +
                        legendary_quality};
}

float SkillSystem::speed_multiplier(Skill skill) const noexcept {
  return bonus(skill).speed;
}

float SkillSystem::quality_multiplier(Skill skill) const noexcept {
  return bonus(skill).quality;
}

void SkillSystem::configure(const Registry& registry) noexcept {
  for (std::size_t i = 0; i < kSkillCount; ++i) {
    const Skill skill = static_cast<Skill>(static_cast<SkillId>(i + 1));
    const DefId id = registry.find(DefKind::Skill, skill_key(skill));
    if (id == kInvalidDef) {
      continue;
    }
    if (const SkillDef* def = registry.skill(id)) {
      set_max_level(skill, def->max_level);
    }
  }
}

} // namespace nd
