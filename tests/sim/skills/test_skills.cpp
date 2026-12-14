// tests/sim/skills/test_skills.cpp — тесты задач M5-SKILLS-01/02
// (зона tests/sim/skills/**).
//
// Покрытие M5-SKILLS-01:
//   * xp -> уровень, накопленные пороги и xp_to_next;
//   * кламп уровня на 20 и на потолок из SkillDef (через set_max_level);
//   * независимость навыков;
//   * 10k действий по всем 38 навыкам без выхода за инварианты и без
//     динамической памяти у SkillSystem;
//   * спад/ржавчина не уводит опыт/уровень ниже 0;
//   * бонусы скорости/качества растут с уровнем;
//   * стабильные ключи 38 навыков.
//
// Покрытие M5-SKILLS-02:
//   * опыт за работу (practice) и не более +1 уровня за операцию;
//   * ржавчина без практики (advance_idle): grace, медленнее на высоких
//     уровнях, практика сбрасывает простой;
//   * наставник -> ученик: только вверх, темп от разницы уровней, наставник
//     не меняется;
//   * легендарный навык на глобальном потолке и его бонус;
//   * 1000 жителей: рабочее действие + тик простоя < 1 мс в Debug.
//
// Покрытие M30-SKILLS-02:
//   * mentor_bonus: 0 -> 0, kMaxSkillLevel -> 1.0, линейный рост и кламп;
//   * teach: ученик получает опыт, учитель растёт медленнее, бонус от уровня
//     учителя, no-op на 0/отрицательных часах и невалидном навыке, max_level;
//   * rust: деградация по rust_xp_per_hour, не ниже 0 уровня;
//   * 1000 пар учитель/ученик по 100 часов < 5 мс в Debug.

#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string_view>
#include <type_traits>
#include <vector>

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

TEST_CASE("sim_skills: practice gains work xp but at most one level", "[sim_skills]") {
  nd::SkillSystem skills;

  // Работа даёт опыт пропорционально единицам: 10 * 1 = 10 < порога уровня 1.
  REQUIRE(skills.practice(nd::Skill::Mining, 10.0f, 1.0f) == 0);
  REQUIRE(skills.xp(nd::Skill::Mining) == 10);
  REQUIRE(skills.level(nd::Skill::Mining) == 0);

  // Огромный заказ не перескакивает уровни: опыт упирается в порог 1 уровня.
  REQUIRE(skills.practice(nd::Skill::Mining, 1'000'000.0f, 1'000'000.0f) == 1);
  REQUIRE(skills.level(nd::Skill::Mining) == 1);
  REQUIRE(skills.xp(nd::Skill::Mining) == nd::xp_for_level(1));

  // Следующая операция — ровно +1 уровень и снова упор в порог.
  REQUIRE(skills.practice(nd::Skill::Mining, 1'000'000.0f, 1.0f) == 1);
  REQUIRE(skills.level(nd::Skill::Mining) == 2);
  REQUIRE(skills.xp(nd::Skill::Mining) == nd::xp_for_level(2));
  REQUIRE(skills.idle_hours(nd::Skill::Mining) == 0.0f);

  // Дробная работа меньше очка не даёт опыта, но остаётся практикой.
  REQUIRE(skills.practice(nd::Skill::Fishing, 0.5f, 1.0f) == 0);
  REQUIRE(skills.xp(nd::Skill::Fishing) == 0);

  // Невалидные аргументы — no-op.
  REQUIRE(skills.practice(nd::Skill::Count, 1.0f, 1.0f) == 0);
  REQUIRE(skills.practice(nd::Skill::Carpentry, 0.0f, 10.0f) == 0);
  REQUIRE(skills.practice(nd::Skill::Carpentry, -5.0f, 10.0f) == 0);
  REQUIRE(skills.practice(nd::Skill::Carpentry, 5.0f, -10.0f) == 0);
  REQUIRE(skills.xp(nd::Skill::Carpentry) == 0);

  // На потолке практика не добавляет опыт и не поднимает уровень.
  nd::SkillLevels max_levels = nd::SkillSystem::default_max_levels();
  max_levels[nd::skill_index(nd::Skill::Cooking)] = 2;
  nd::SkillSystem capped(max_levels);
  for (int i = 0; i < 4; ++i) {
    capped.practice(nd::Skill::Cooking, 1'000'000.0f, 1'000'000.0f);
  }
  REQUIRE(capped.level(nd::Skill::Cooking) == 2);
  REQUIRE(capped.xp(nd::Skill::Cooking) == nd::xp_for_level(2, 2));
  REQUIRE(capped.practice(nd::Skill::Cooking, 1000.0f, 1000.0f) == 0);
  REQUIRE(capped.xp(nd::Skill::Cooking) == nd::xp_for_level(2, 2));
}

TEST_CASE("sim_skills: rust without practice is slower for high levels", "[sim_skills]") {
  nd::SkillSystem skills;
  skills.gain_xp(nd::Skill::Mining, nd::xp_for_level(2)); // уровень 2
  skills.gain_xp(nd::Skill::Melee, nd::xp_for_level(10)); // уровень 10
  REQUIRE(skills.level(nd::Skill::Mining) == 2);
  REQUIRE(skills.level(nd::Skill::Melee) == 10);

  const std::uint32_t mining_xp = skills.xp(nd::Skill::Mining);
  const std::uint32_t melee_xp = skills.xp(nd::Skill::Melee);

  // Grace-окно: первые kRustGraceHours простоя бесплатны.
  REQUIRE(skills.advance_idle(nd::kRustGraceHours) == 0);
  REQUIRE(skills.xp(nd::Skill::Mining) == mining_xp);
  REQUIRE(skills.xp(nd::Skill::Melee) == melee_xp);

  // Дальше ржавчина идёт; высокий уровень сопротивляется сильнее.
  // Опыта ровно на пороге уровня, поэтому первый же час простоя снимает
  // уровень: по одному у обоих навыков.
  REQUIRE(skills.advance_idle(10.0f) == 2);
  const std::uint32_t mining_loss = mining_xp - skills.xp(nd::Skill::Mining);
  const std::uint32_t melee_loss = melee_xp - skills.xp(nd::Skill::Melee);
  REQUIRE(mining_loss > 0);
  REQUIRE(melee_loss > 0);
  REQUIRE(melee_loss < mining_loss);

  // Простой насыщается на grace: повторный вызов теряет только новые часы.
  REQUIRE(skills.idle_hours(nd::Skill::Mining) == nd::kRustGraceHours);
  const std::uint32_t mining_before = skills.xp(nd::Skill::Mining);
  REQUIRE(skills.advance_idle(1.0f) == 0);
  const std::uint32_t one_hour_loss = mining_before - skills.xp(nd::Skill::Mining);
  REQUIRE(one_hour_loss > 0);
  REQUIRE(one_hour_loss < mining_loss);

  // Некорректные часы — no-op.
  const std::uint32_t before = skills.xp(nd::Skill::Mining);
  REQUIRE(skills.advance_idle(0.0f) == 0);
  REQUIRE(skills.advance_idle(-5.0f) == 0);
  REQUIRE(skills.xp(nd::Skill::Mining) == before);
}

TEST_CASE("sim_skills: practice resets rust and never goes below zero", "[sim_skills]") {
  nd::SkillSystem skills;

  // Практика сбрасывает накопленный простой.
  skills.practice(nd::Skill::Mining, 1.0f, 50.0f);
  REQUIRE(skills.xp(nd::Skill::Mining) == 50);
  REQUIRE(skills.advance_idle(20.0f) == 0);
  REQUIRE(skills.idle_hours(nd::Skill::Mining) == 20.0f);

  skills.practice(nd::Skill::Mining, 1.0f, 10.0f);
  REQUIRE(skills.idle_hours(nd::Skill::Mining) == 0.0f);
  REQUIRE(skills.advance_idle(20.0f) == 0); // было бы 40 ч без сброса
  REQUIRE(skills.idle_hours(nd::Skill::Mining) == 20.0f);
  REQUIRE(skills.xp(nd::Skill::Mining) == 60);

  // Полная ржавчина упирается в 0 и не уходит в минус.
  skills.gain_xp(nd::Skill::Fishing, nd::kBaseSkillXp);
  REQUIRE(skills.level(nd::Skill::Fishing) == 1);
  REQUIRE(skills.advance_idle(10'000.0f) == 1);
  REQUIRE(skills.level(nd::Skill::Fishing) == 0);
  REQUIRE(skills.xp(nd::Skill::Fishing) == 0);
  REQUIRE(skills.advance_idle(10'000.0f) == 0);
  REQUIRE(skills.xp(nd::Skill::Fishing) == 0);
}

TEST_CASE("sim_skills: mentor teaches only upward with level bonus", "[sim_skills]") {
  nd::SkillSystem mentor;
  mentor.gain_xp(nd::Skill::Carpentry, nd::xp_for_level(10));
  REQUIRE(mentor.level(nd::Skill::Carpentry) == 10);
  const std::uint32_t mentor_xp = mentor.xp(nd::Skill::Carpentry);

  nd::SkillSystem pupil;
  // Наставник не выше ученика — обучения нет (здесь один и тот же объект).
  REQUIRE(pupil.learn_from_mentor(nd::Skill::Carpentry, pupil, 10.0f) == 0);
  REQUIRE(pupil.xp(nd::Skill::Carpentry) == 0);

  // Разница 10 уровней: 6 * (1 + 0.1 * 10) = 12 опыта за час.
  REQUIRE(pupil.learn_from_mentor(nd::Skill::Carpentry, mentor, 1.0f) == 0);
  REQUIRE(pupil.xp(nd::Skill::Carpentry) == 12);

  // Долгая сессия поднимает ученика не более чем на 1 уровень.
  REQUIRE(pupil.learn_from_mentor(nd::Skill::Carpentry, mentor, 1000.0f) == 1);
  REQUIRE(pupil.level(nd::Skill::Carpentry) == 1);
  REQUIRE(pupil.xp(nd::Skill::Carpentry) == nd::xp_for_level(1));

  // Наставник не изменился.
  REQUIRE(mentor.level(nd::Skill::Carpentry) == 10);
  REQUIRE(mentor.xp(nd::Skill::Carpentry) == mentor_xp);

  // Невалидный навык/часы — no-op.
  REQUIRE(pupil.learn_from_mentor(nd::Skill::Count, mentor, 1.0f) == 0);
  REQUIRE(pupil.learn_from_mentor(nd::Skill::Carpentry, mentor, 0.0f) == 0);
  REQUIRE(pupil.learn_from_mentor(nd::Skill::Carpentry, mentor, -1.0f) == 0);
}

TEST_CASE("sim_skills: legendary skill at the global cap", "[sim_skills]") {
  nd::SkillSystem skills;
  for (int i = 0; i < 19; ++i) {
    REQUIRE(skills.practice(nd::Skill::Mining, 1'000'000.0f, 1000.0f) == 1);
  }
  REQUIRE(skills.level(nd::Skill::Mining) == 19);
  REQUIRE_FALSE(skills.is_legendary(nd::Skill::Mining));

  REQUIRE(skills.practice(nd::Skill::Mining, 1'000'000.0f, 1000.0f) == 1);
  REQUIRE(skills.level(nd::Skill::Mining) == nd::kMaxSkillLevel);
  REQUIRE(skills.is_legendary(nd::Skill::Mining));

  // Легендарный бонус добавляется сверх линейного: 1 + 0.02 * 20 + 0.10.
  const nd::SkillBonus bonus = skills.bonus(nd::Skill::Mining);
  REQUIRE(close_to(bonus.speed, 1.5f, 1e-6f));
  REQUIRE(close_to(bonus.quality, 1.35f, 1e-6f));

  // Навык с низким потолком легендарным не становится.
  nd::SkillLevels max_levels = nd::SkillSystem::default_max_levels();
  max_levels[nd::skill_index(nd::Skill::Cooking)] = 3;
  nd::SkillSystem capped(max_levels);
  for (int i = 0; i < 5; ++i) {
    capped.practice(nd::Skill::Cooking, 1'000'000.0f, 1000.0f);
  }
  REQUIRE(capped.level(nd::Skill::Cooking) == 3);
  REQUIRE_FALSE(capped.is_legendary(nd::Skill::Cooking));
  REQUIRE(close_to(capped.speed_multiplier(nd::Skill::Cooking), 1.06f, 1e-6f));
}

TEST_CASE("sim_skills: 1000 residents stay under 1 ms per work tick", "[sim_skills]") {
  constexpr std::size_t kResidents = 1000;
  std::vector<nd::SkillSystem> residents(kResidents);

  // Один рабочий тик: действие с опытом и течение игрового времени.
  const auto tick = [&residents]() {
    for (nd::SkillSystem& skills : residents) {
      skills.practice(nd::Skill::Mining, 1.0f, 20.0f);
      skills.advance_idle(0.05f);
    }
  };

  tick(); // прогрев: первые данные в кэше, уровни пересчитаны
  double best_ms = 1.0e9;
  constexpr int kRuns = 5;
  for (int run = 0; run < kRuns; ++run) {
    const auto start = std::chrono::steady_clock::now();
    tick();
    const auto stop = std::chrono::steady_clock::now();
    const double elapsed_ms = std::chrono::duration<double, std::milli>(stop - start).count();
    best_ms = elapsed_ms < best_ms ? elapsed_ms : best_ms;
  }

  REQUIRE(best_ms < 1.0);

  for (const nd::SkillSystem& skills : residents) {
    REQUIRE(skills.level(nd::Skill::Mining) <= skills.max_level(nd::Skill::Mining));
    REQUIRE(skills.xp(nd::Skill::Mining) <= nd::xp_for_level(skills.max_level(nd::Skill::Mining),
                                                             skills.max_level(nd::Skill::Mining)));
  }
}

TEST_CASE("sim_skills: mentor bonus spans zero to one", "[sim_skills]") {
  REQUIRE(nd::mentor_bonus(0) == 0.0f);
  REQUIRE(close_to(nd::mentor_bonus(nd::kMaxSkillLevel / 2), 0.5f, 1e-6f));
  REQUIRE(close_to(nd::mentor_bonus(nd::kMaxSkillLevel), 1.0f, 1e-6f));

  // Выше глобального потолка бонус зажимается в 1.0.
  REQUIRE(close_to(nd::mentor_bonus(nd::kMaxSkillLevel + 1), 1.0f, 1e-6f));
  REQUIRE(close_to(nd::mentor_bonus(200), 1.0f, 1e-6f));

  // Монотонный рост и границы [0, 1] на всём диапазоне уровней.
  float previous = 0.0f;
  for (std::uint8_t level = 0; level <= nd::kMaxSkillLevel; ++level) {
    const float bonus = nd::mentor_bonus(level);
    REQUIRE(bonus >= 0.0f);
    REQUIRE(bonus <= 1.0f);
    REQUIRE(bonus >= previous);
    if (level > 0) {
      REQUIRE(bonus > previous);
    }
    previous = bonus;
  }
}

TEST_CASE("sim_skills: teach raises student faster than teacher", "[sim_skills]") {
  nd::SkillSystem teacher;
  teacher.gain_xp(nd::Skill::Carpentry, nd::xp_for_level(10));
  REQUIRE(teacher.level(nd::Skill::Carpentry) == 10);
  const std::uint32_t teacher_xp = teacher.xp(nd::Skill::Carpentry);

  nd::SkillSystem student;
  // Бонус учителя 10 уровня = 10/20 = 0.5: 6 * 1.5 = 9 опыта за час.
  const float gained = nd::teach(teacher, student, nd::Skill::Carpentry, 1.0f);
  REQUIRE(close_to(gained, 9.0f, 1e-6f));
  REQUIRE(student.xp(nd::Skill::Carpentry) == 9);
  REQUIRE(student.level(nd::Skill::Carpentry) == 0);

  // Учитель не теряет уровень и получает 0.25 от прироста ученика.
  REQUIRE(teacher.level(nd::Skill::Carpentry) == 10);
  const std::uint32_t teacher_gain = teacher.xp(nd::Skill::Carpentry) - teacher_xp;
  REQUIRE(teacher_gain == 2); // 9 * 0.25 = 2.25 -> 2
  REQUIRE(teacher_gain < student.xp(nd::Skill::Carpentry));

  // Бонус растёт с уровнем учителя: 0 уровень -> 6 опыта, 20 -> 12.
  nd::SkillSystem novice;
  nd::SkillSystem beginner;
  const float slow = nd::teach(novice, beginner, nd::Skill::Mining, 1.0f);
  REQUIRE(close_to(slow, 6.0f, 1e-6f));

  nd::SkillSystem master;
  master.gain_xp(nd::Skill::Mining, nd::xp_for_level(nd::kMaxSkillLevel));
  REQUIRE(master.level(nd::Skill::Mining) == nd::kMaxSkillLevel);
  nd::SkillSystem advanced;
  const float fast = nd::teach(master, advanced, nd::Skill::Mining, 1.0f);
  REQUIRE(close_to(fast, 12.0f, 1e-6f));
  REQUIRE(fast > slow);
}

TEST_CASE("sim_skills: teach with zero time or invalid skill is a no-op", "[sim_skills]") {
  nd::SkillSystem teacher;
  teacher.gain_xp(nd::Skill::Mining, nd::xp_for_level(5));
  nd::SkillSystem student;
  const std::uint32_t teacher_xp = teacher.xp(nd::Skill::Mining);

  REQUIRE(nd::teach(teacher, student, nd::Skill::Mining, 0.0f) == 0.0f);
  REQUIRE(nd::teach(teacher, student, nd::Skill::Mining, -1.0f) == 0.0f);
  REQUIRE(nd::teach(teacher, student, nd::Skill::Mining, std::numeric_limits<float>::quiet_NaN()) ==
          0.0f);
  REQUIRE(nd::teach(teacher, student, nd::Skill::Count, 1.0f) == 0.0f);

  REQUIRE(student.level(nd::Skill::Mining) == 0);
  REQUIRE(student.xp(nd::Skill::Mining) == 0);
  REQUIRE(teacher.xp(nd::Skill::Mining) == teacher_xp);
}

TEST_CASE("sim_skills: teach respects max_level", "[sim_skills]") {
  nd::SkillLevels max_levels = nd::SkillSystem::default_max_levels();
  max_levels[nd::skill_index(nd::Skill::Cooking)] = 2;

  nd::SkillSystem teacher(max_levels);
  teacher.gain_xp(nd::Skill::Cooking, nd::xp_for_level(2, 2));
  REQUIRE(teacher.level(nd::Skill::Cooking) == 2);

  nd::SkillSystem student(max_levels);
  const float first = nd::teach(teacher, student, nd::Skill::Cooking, 1000.0f);
  REQUIRE(first > 0.0f);
  REQUIRE(student.level(nd::Skill::Cooking) == 2);
  REQUIRE(student.xp(nd::Skill::Cooking) == nd::xp_for_level(2, 2));
  REQUIRE(teacher.level(nd::Skill::Cooking) <= 2);

  // На потолке обучение больше не даёт опыта ни ученику, ни учителю.
  REQUIRE(nd::teach(teacher, student, nd::Skill::Cooking, 1000.0f) == 0.0f);
  REQUIRE(student.level(nd::Skill::Cooking) == 2);
  REQUIRE(student.xp(nd::Skill::Cooking) == nd::xp_for_level(2, 2));
  REQUIRE(teacher.level(nd::Skill::Cooking) <= 2);
}

TEST_CASE("sim_skills: free rust decays by level and never goes negative", "[sim_skills]") {
  nd::SkillSystem skills;
  skills.gain_xp(nd::Skill::Mining, nd::xp_for_level(5));
  REQUIRE(skills.level(nd::Skill::Mining) == 5);

  // Потеря = часы * rust_xp_per_hour(текущий уровень), не дублируем формулу.
  const std::uint32_t before = skills.xp(nd::Skill::Mining);
  const std::uint32_t expected_loss = static_cast<std::uint32_t>(10.0f * nd::rust_xp_per_hour(5));
  nd::rust(skills, nd::Skill::Mining, 10.0f);
  REQUIRE(before - skills.xp(nd::Skill::Mining) == expected_loss);
  REQUIRE(skills.level(nd::Skill::Mining) == 4);

  // Большая деградация упирается в 0 уровня и 0 опыта.
  nd::rust(skills, nd::Skill::Mining, 1'000'000.0f);
  REQUIRE(skills.level(nd::Skill::Mining) == 0);
  REQUIRE(skills.xp(nd::Skill::Mining) == 0);
  nd::rust(skills, nd::Skill::Mining, 1'000'000.0f);
  REQUIRE(skills.level(nd::Skill::Mining) == 0);
  REQUIRE(skills.xp(nd::Skill::Mining) == 0);

  // Некорректные часы и невалидный навык — no-op.
  skills.gain_xp(nd::Skill::Fishing, nd::kBaseSkillXp);
  const std::uint32_t fishing_xp = skills.xp(nd::Skill::Fishing);
  nd::rust(skills, nd::Skill::Fishing, 0.0f);
  nd::rust(skills, nd::Skill::Fishing, -1.0f);
  nd::rust(skills, nd::Skill::Count, 10.0f);
  REQUIRE(skills.xp(nd::Skill::Fishing) == fishing_xp);
  REQUIRE(skills.level(nd::Skill::Fishing) == 1);
}

TEST_CASE("sim_skills: 1000 teacher pairs for 100 hours stay under 5 ms", "[sim_skills]") {
  constexpr std::size_t kPairs = 1000;
  std::vector<nd::SkillSystem> teachers(kPairs);
  std::vector<nd::SkillSystem> students(kPairs);
  for (std::size_t i = 0; i < kPairs; ++i) {
    teachers[i].gain_xp(nd::Skill::Mining, nd::xp_for_level(10));
  }

  const auto pass = [&teachers, &students]() {
    for (std::size_t i = 0; i < kPairs; ++i) {
      nd::teach(teachers[i], students[i], nd::Skill::Mining, 100.0f);
    }
  };

  pass(); // прогрев: заполнение кэша и первые пересчёты уровней
  double best_ms = 1.0e9;
  constexpr int kRuns = 5;
  for (int run = 0; run < kRuns; ++run) {
    const auto start = std::chrono::steady_clock::now();
    pass();
    const auto stop = std::chrono::steady_clock::now();
    const double elapsed_ms = std::chrono::duration<double, std::milli>(stop - start).count();
    best_ms = elapsed_ms < best_ms ? elapsed_ms : best_ms;
  }

  REQUIRE(best_ms < 5.0);

  for (std::size_t i = 0; i < kPairs; ++i) {
    REQUIRE(students[i].level(nd::Skill::Mining) <= students[i].max_level(nd::Skill::Mining));
    REQUIRE(teachers[i].level(nd::Skill::Mining) <= teachers[i].max_level(nd::Skill::Mining));
  }
}
