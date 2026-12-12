// tests/sim/skills/test_skills.cpp — тесты задачи M5-SKILLS-01
// (зона tests/sim/skills/**).
//
// Покрытие:
//   * xp -> уровень, накопленные пороги и xp_to_next;
//   * кламп уровня на 20 и на потолок из SkillDef (через set_max_level);
//   * независимость навыков;
//   * 10k действий по всем 38 навыкам без выхода за инварианты и без
//     динамической памяти у SkillSystem;
//   * спад/ржавчина не уводит опыт/уровень ниже 0;
//   * бонусы скорости/качества растут с уровнем;
//   * стабильные ключи 38 навыков.

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <type_traits>

#include "skills.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

bool close_to(float actual, float expected, float eps) {
  return std::fabs(actual - expected) <= eps;
}

nd::Skill skill_at(std::size_t index) {
  return static_cast<nd::Skill>(static_cast<nd::SkillId>(index + 1));
}

std::uint32_t cap_xp(const nd::SkillSystem& skills, nd::Skill skill) {
  const std::uint8_t max_level = skills.max_level(skill);
  return nd::xp_for_level(max_level, max_level);
}

} // namespace

TEST_CASE("sim_skills: xp drives levels and xp_to_next", "[sim_skills]") {
  nd::SkillSystem skills;

  REQUIRE(skills.level(nd::Skill::Mining) == 0);
  REQUIRE(skills.xp(nd::Skill::Mining) == 0);
  REQUIRE(skills.xp_to_next(nd::Skill::Mining) == nd::kBaseSkillXp);

  // Уровень 1 требует ровно kBaseSkillXp накопленного опыта.
  REQUIRE(skills.gain_xp(nd::Skill::Mining, nd::kBaseSkillXp - 1) == 0);
  REQUIRE(skills.level(nd::Skill::Mining) == 0);
  REQUIRE(skills.xp_to_next(nd::Skill::Mining) == 1);

  REQUIRE(skills.gain_xp(nd::Skill::Mining, 1) == 1);
  REQUIRE(skills.level(nd::Skill::Mining) == 1);
  REQUIRE(skills.xp(nd::Skill::Mining) == nd::kBaseSkillXp);
  // Уровень 2 — накопленный порог 100 * 2 * 3 / 2 = 300.
  REQUIRE(skills.xp_to_next(nd::Skill::Mining) == 200);

  REQUIRE(skills.gain_xp(nd::Skill::Mining, 200) == 1);
  REQUIRE(skills.level(nd::Skill::Mining) == 2);
  REQUIRE(skills.xp(nd::Skill::Mining) == 300);
  REQUIRE(skills.xp_to_next(nd::Skill::Mining) == 300);

  // Насыщение на 20 уровне: лишний опыт не копится, уровень не растёт.
  REQUIRE(skills.gain_xp(nd::Skill::Mining, 1'000'000) > 0);
  REQUIRE(skills.level(nd::Skill::Mining) == nd::kMaxSkillLevel);
  REQUIRE(skills.xp(nd::Skill::Mining) == nd::xp_for_level(nd::kMaxSkillLevel));
  REQUIRE(skills.xp_to_next(nd::Skill::Mining) == 0);
  REQUIRE(skills.gain_xp(nd::Skill::Mining, 1000) == 0);
  REQUIRE(skills.level(nd::Skill::Mining) == nd::kMaxSkillLevel);
}

TEST_CASE("sim_skills: max_level from SkillDef clamps the level", "[sim_skills]") {
  nd::SkillLevels max_levels = nd::SkillSystem::default_max_levels();
  max_levels[nd::skill_index(nd::Skill::Cooking)] = 3;
  nd::SkillSystem skills(max_levels);

  REQUIRE(skills.max_level(nd::Skill::Cooking) == 3);
  REQUIRE(skills.gain_xp(nd::Skill::Cooking, 1'000'000) > 0);
  REQUIRE(skills.level(nd::Skill::Cooking) == 3);
  REQUIRE(skills.xp(nd::Skill::Cooking) == nd::xp_for_level(3, 3));
  REQUIRE(skills.xp_to_next(nd::Skill::Cooking) == 0);

  // Понижение потолка пересчитывает уровень вниз, а не оставляет старый.
  skills.set_max_level(nd::Skill::Cooking, 1);
  REQUIRE(skills.max_level(nd::Skill::Cooking) == 1);
  REQUIRE(skills.level(nd::Skill::Cooking) == 1);
  REQUIRE(skills.xp(nd::Skill::Cooking) == nd::xp_for_level(1, 1));

  // Ноль и значения выше 20 зажимаются в 1..20.
  skills.set_max_level(nd::Skill::Cooking, 0);
  REQUIRE(skills.max_level(nd::Skill::Cooking) == 1);
  skills.set_max_level(nd::Skill::Cooking, 200);
  REQUIRE(skills.max_level(nd::Skill::Cooking) == nd::kMaxSkillLevel);
}

TEST_CASE("sim_skills: skills are independent", "[sim_skills]") {
  nd::SkillSystem skills;

  skills.gain_xp(nd::Skill::Mining, 1000);
  REQUIRE(skills.level(nd::Skill::Mining) > 0);

  for (std::size_t i = 0; i < nd::kSkillCount; ++i) {
    const nd::Skill skill = skill_at(i);
    if (skill == nd::Skill::Mining) {
      continue;
    }
    REQUIRE(skills.level(skill) == 0);
    REQUIRE(skills.xp(skill) == 0);
  }

  skills.gain_xp(nd::Skill::Carpentry, nd::kBaseSkillXp);
  REQUIRE(skills.level(nd::Skill::Carpentry) == 1);
  REQUIRE(skills.xp(nd::Skill::Carpentry) == nd::kBaseSkillXp);
  REQUIRE(skills.level(nd::Skill::Mining) > 0);
}

TEST_CASE("sim_skills: 10k actions stay bounded without allocation", "[sim_skills]") {
  // SkillSystem — плоское значение: массив треков и потолков, без владения
  // памятью. Тривиальный деструктор — статическая гарантия отсутствия утечек.
  static_assert(std::is_trivially_destructible_v<nd::SkillSystem>);
  static_assert(std::is_trivially_copyable_v<nd::SkillSystem>);

  constexpr std::size_t kActions = 10'000;
  nd::SkillSystem skills;

  for (std::size_t action = 0; action < kActions; ++action) {
    const nd::Skill skill = skill_at(action % nd::kSkillCount);
    if (action % 3 == 0) {
      skills.rust(skill, 0.5f, 100.0f);
    } else {
      skills.gain_xp(skill, static_cast<std::uint32_t>(1 + action % 37));
    }

    REQUIRE(skills.level(skill) <= skills.max_level(skill));
    REQUIRE(skills.max_level(skill) <= nd::kMaxSkillLevel);
    REQUIRE(skills.xp(skill) <= cap_xp(skills, skill));
  }

  // Все накопленные значения остаются валидными и после серии действий.
  for (std::size_t i = 0; i < nd::kSkillCount; ++i) {
    const nd::Skill skill = skill_at(i);
    REQUIRE(skills.level(skill) <= nd::kMaxSkillLevel);
    REQUIRE(skills.xp(skill) <= cap_xp(skills, skill));
  }
}

TEST_CASE("sim_skills: rust never goes below zero", "[sim_skills]") {
  nd::SkillSystem skills;
  skills.gain_xp(nd::Skill::Foraging, 5000);

  const std::uint8_t level_before = skills.level(nd::Skill::Foraging);
  REQUIRE(level_before > 0);

  const std::uint8_t lost = skills.rust(nd::Skill::Foraging, 1000.0f, 1000.0f);
  REQUIRE(lost == level_before);
  REQUIRE(skills.level(nd::Skill::Foraging) == 0);
  REQUIRE(skills.xp(nd::Skill::Foraging) == 0);

  // Повторная ржавчина и некорректные аргументы не уводят ниже нуля.
  REQUIRE(skills.rust(nd::Skill::Foraging, 1000.0f, 1000.0f) == 0);
  REQUIRE(skills.level(nd::Skill::Foraging) == 0);
  REQUIRE(skills.xp(nd::Skill::Foraging) == 0);
  REQUIRE(skills.rust(nd::Skill::Foraging, -1.0f, 100.0f) == 0);
  REQUIRE(skills.rust(nd::Skill::Foraging, 1.0f, -100.0f) == 0);

  // Частичный спад: опыт уменьшается, уровень может упасть, но не ниже 0.
  skills.gain_xp(nd::Skill::Fishing, nd::kBaseSkillXp);
  REQUIRE(skills.level(nd::Skill::Fishing) == 1);
  REQUIRE(skills.rust(nd::Skill::Fishing, 0.5f, 100.0f) == 1);
  REQUIRE(skills.level(nd::Skill::Fishing) == 0);
  REQUIRE(skills.xp(nd::Skill::Fishing) == 50);
  REQUIRE(skills.rust(nd::Skill::Fishing, 0.5f, 100.0f) == 0);
  REQUIRE(skills.xp(nd::Skill::Fishing) == 0);
}

TEST_CASE("sim_skills: level bonuses improve speed and quality", "[sim_skills]") {
  nd::SkillSystem skills;

  REQUIRE(close_to(skills.speed_multiplier(nd::Skill::Melee), 1.0f, 1e-6f));
  REQUIRE(close_to(skills.quality_multiplier(nd::Skill::Melee), 1.0f, 1e-6f));

  skills.gain_xp(nd::Skill::Melee, 300); // уровень 2
  REQUIRE(skills.level(nd::Skill::Melee) == 2);

  const nd::SkillBonus bonus = skills.bonus(nd::Skill::Melee);
  REQUIRE(close_to(bonus.speed, 1.04f, 1e-6f));
  REQUIRE(close_to(bonus.quality, 1.03f, 1e-6f));
  REQUIRE(bonus.speed > 1.0f);
  REQUIRE(bonus.quality > 1.0f);
}

TEST_CASE("sim_skills: 38 stable skill keys", "[sim_skills]") {
  REQUIRE(nd::kSkillCount == 38);
  REQUIRE(nd::skill_key(nd::Skill::Mining) == std::string_view("skill:mining"));
  REQUIRE(nd::skill_key(nd::Skill::Construction) == std::string_view("skill:construction"));
  REQUIRE(nd::skill_key(nd::Skill::Melee) == std::string_view("skill:melee"));
  REQUIRE(nd::skill_key(nd::Skill::Scouting) == std::string_view("skill:scouting"));

  for (std::size_t i = 0; i < nd::kSkillCount; ++i) {
    const nd::Skill skill = skill_at(i);
    REQUIRE(nd::is_valid_skill(skill));
    REQUIRE(!nd::skill_key(skill).empty());
  }

  REQUIRE_FALSE(nd::is_valid_skill(nd::Skill::Count));
  REQUIRE(nd::skill_key(nd::Skill::Count).empty());
}
