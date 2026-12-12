// tests/sim/needs/test_mood.cpp — тесты M5-NEEDS-01 (зона tests/sim/needs/**).
//
// Покрытие:
//   * мысль с весом +10 поднимает mood, -10 опускает; значения зажимаются;
//   * expires_tick удаляет мысль, expires_tick == 0 живёт бессрочно;
//   * стресс >= 80 даёт break_risk, 100 — breaking; полосы MoodLevel;
//   * полные потребности снижают стресс, пустые — повышают;
//   * Personality влияет на рост/спад стресса и смещение mood;
//   * ThoughtBuffer не переполняется и не аллоцирует (фиксированный массив).

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

#include "mood.hpp"
#include "needs.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

nd::Needs full_needs() {
  return nd::Needs{}; // контрактный default: 255 == 100 по логической шкале
}

nd::Needs empty_needs() {
  nd::Needs needs{};
  nd::set_need_values(needs, nd::NeedArray{});
  return needs;
}

nd::Thought make_thought(std::int16_t weight, nd::Tick expires_tick) {
  nd::Thought thought;
  thought.id = 7;
  thought.weight = weight;
  thought.expires_tick = expires_tick;
  thought.about = nd::kNoEntity;
  return thought;
}

bool close_to(float actual, float expected, float eps) {
  return std::fabs(actual - expected) <= eps;
}

} // namespace

TEST_CASE("sim_mood: thoughts move mood by weight and clamp", "[sim_needs][mood]") {
  nd::Mood mood{};
  nd::ThoughtBuffer thoughts;

  nd::apply_thought(mood, thoughts, make_thought(10, 100));
  REQUIRE(mood.mood == 10);
  REQUIRE(thoughts.size() == 1);
  REQUIRE(thoughts[0].weight == 10);
  REQUIRE(thoughts[0].expires_tick == 100);

  nd::Mood negative{};
  nd::ThoughtBuffer negative_thoughts;
  nd::apply_thought(negative, negative_thoughts, make_thought(-10, 100));
  REQUIRE(negative.mood == -10);
  REQUIRE(negative_thoughts.size() == 1);

  // Сильные мысли зажимаются в -100..100, без переполнения int16.
  nd::Mood clamped{};
  nd::ThoughtBuffer clamped_thoughts;
  nd::apply_thought(clamped, clamped_thoughts, make_thought(1000, 100));
  REQUIRE(clamped.mood == 100);
  nd::apply_thought(clamped, clamped_thoughts, make_thought(-1000, 100));
  REQUIRE(clamped.mood == -100);
}

TEST_CASE("sim_mood: expiry removes thoughts, zero expiry is permanent", "[sim_needs][mood]") {
  nd::Mood mood{};
  nd::ThoughtBuffer thoughts; // фиксированный массив, без аллокаций
  const nd::Needs needs = full_needs();
  const nd::Personality personality{};

  nd::apply_thought(mood, thoughts, make_thought(5, 50));
  REQUIRE(thoughts.size() == 1);

  // now < expires_tick: мысль жива.
  nd::tick_mood(mood, thoughts, needs, personality, 49, 0.0f);
  REQUIRE(thoughts.size() == 1);

  // now == expires_tick: мысль удаляется, даже при нулевом game_days.
  nd::tick_mood(mood, thoughts, needs, personality, 50, 0.0f);
  REQUIRE(thoughts.empty());

  nd::apply_thought(mood, thoughts, make_thought(3, 0));
  REQUIRE(thoughts.size() == 1);
  nd::tick_mood(mood, thoughts, needs, personality, 1000000, 0.0f);
  REQUIRE(thoughts.size() == 1);

  // Две мысли: просроченная уходит, вечная остаётся.
  nd::apply_thought(mood, thoughts, make_thought(-4, 60));
  REQUIRE(thoughts.size() == 2);
  nd::tick_mood(mood, thoughts, needs, personality, 60, 0.0f);
  REQUIRE(thoughts.size() == 1);
  REQUIRE(thoughts[0].expires_tick == 0);
}

TEST_CASE("sim_mood: break flags and stress bands", "[sim_needs][mood]") {
  nd::Mood mood{};
  mood.stress = 79;
  REQUIRE_FALSE(nd::mood_flags(mood).break_risk);
  REQUIRE_FALSE(nd::mood_flags(mood).breaking);

  mood.stress = 80;
  REQUIRE(nd::mood_flags(mood).break_risk);
  REQUIRE_FALSE(nd::mood_flags(mood).breaking);
  REQUIRE(nd::mood_level(mood) == nd::MoodLevel::BreakRisk);

  mood.stress = 100;
  REQUIRE(nd::mood_flags(mood).break_risk);
  REQUIRE(nd::mood_flags(mood).breaking);

  // Пороги полос docs/SPEC.md §6.3.
  mood.stress = 0;
  REQUIRE(nd::mood_level(mood) == nd::MoodLevel::Stable);
  mood.stress = 19;
  REQUIRE(nd::mood_level(mood) == nd::MoodLevel::Stable);
  mood.stress = 20;
  REQUIRE(nd::mood_level(mood) == nd::MoodLevel::Tense);
  mood.stress = 49;
  REQUIRE(nd::mood_level(mood) == nd::MoodLevel::Tense);
  mood.stress = 50;
  REQUIRE(nd::mood_level(mood) == nd::MoodLevel::High);
  mood.stress = 79;
  REQUIRE(nd::mood_level(mood) == nd::MoodLevel::High);

  // Свои пороги.
  nd::MoodThresholds custom{50, 70};
  mood.stress = 55;
  REQUIRE(nd::mood_flags(mood, custom).break_risk);
  REQUIRE_FALSE(nd::mood_flags(mood, custom).breaking);
}

TEST_CASE("sim_mood: full needs lower stress, empty needs raise it", "[sim_needs][mood]") {
  const nd::Personality personality{};
  nd::ThoughtBuffer thoughts;

  nd::Mood rested{};
  rested.stress = 60;
  rested.mood = 0;
  nd::tick_mood(rested, thoughts, full_needs(), personality, 1, 1.0f);
  REQUIRE(rested.stress < 60);
  REQUIRE(rested.stress == 40);

  nd::Mood starving{};
  starving.stress = 60;
  starving.mood = 0;
  nd::tick_mood(starving, thoughts, empty_needs(), personality, 1, 1.0f);
  REQUIRE(starving.stress > 60);
  REQUIRE(starving.stress >= 70);

  // Сон и еда (высокие hunger/sleep) — частный случай полного набора:
  // дефицит меньше, стресс ниже.
  nd::Needs fed_but_dirty{};
  nd::set_need_value(fed_but_dirty, nd::NeedKind::Hunger, 100.0f);
  nd::set_need_value(fed_but_dirty, nd::NeedKind::Sleep, 100.0f);
  nd::set_need_value(fed_but_dirty, nd::NeedKind::Thirst, 100.0f);
  nd::set_need_value(fed_but_dirty, nd::NeedKind::Hygiene, 0.0f);
  nd::Mood fed{};
  fed.stress = 60;
  nd::tick_mood(fed, thoughts, fed_but_dirty, personality, 1, 1.0f);
  REQUIRE(fed.stress < 60);
}

TEST_CASE("sim_mood: personality scales stress and biases mood", "[sim_needs][mood]") {
  const nd::PersonalityFacets facets;

  nd::Personality neutral{};
  nd::Personality anxious{};
  anxious.facets[facets.anxiety] = 255;
  nd::Personality brave{};
  brave.facets[facets.bravery] = 255;
  nd::Personality cheerful{};
  cheerful.facets[facets.cheerfulness] = 255;

  const nd::PersonalityModifiers neutral_modifiers = nd::personality_modifiers(neutral);
  const nd::PersonalityModifiers anxious_modifiers = nd::personality_modifiers(anxious);
  const nd::PersonalityModifiers brave_modifiers = nd::personality_modifiers(brave);
  const nd::PersonalityModifiers cheerful_modifiers = nd::personality_modifiers(cheerful);

  REQUIRE(close_to(neutral_modifiers.stress_gain, 1.0f, 0.0001f));
  REQUIRE(close_to(neutral_modifiers.stress_relief, 1.0f, 0.0001f));
  REQUIRE(close_to(neutral_modifiers.mood_bias, 0.0f, 0.0001f));
  REQUIRE(anxious_modifiers.stress_gain > brave_modifiers.stress_gain);
  REQUIRE(brave_modifiers.stress_relief > anxious_modifiers.stress_relief);
  REQUIRE(cheerful_modifiers.mood_bias > 0.0f);

  // Поведенчески: одинаковый стресс, тревожный разгоняется сильнее храброго.
  const nd::Needs needs = empty_needs();
  nd::ThoughtBuffer anxious_thoughts;
  nd::ThoughtBuffer brave_thoughts;
  nd::Mood anxious_mood{};
  anxious_mood.stress = 50;
  anxious_mood.mood = -50;
  nd::Mood brave_mood{};
  brave_mood.stress = 50;
  brave_mood.mood = -50;

  nd::tick_mood(anxious_mood, anxious_thoughts, needs, anxious, 1, 1.0f);
  nd::tick_mood(brave_mood, brave_thoughts, needs, brave, 1, 1.0f);
  REQUIRE(anxious_mood.stress > brave_mood.stress);

  // Весёлость медленно уводит mood вверх при затухании.
  nd::ThoughtBuffer cheerful_thoughts;
  nd::Mood cheerful_mood{};
  nd::tick_mood(cheerful_mood, cheerful_thoughts, full_needs(), cheerful, 1, 1.0f);
  REQUIRE(cheerful_mood.mood > 0);
}

TEST_CASE("sim_mood: thought buffer is bounded and keeps strong thoughts", "[sim_needs][mood]") {
  nd::Mood mood{};
  nd::ThoughtBuffer thoughts;

  for (std::uint32_t i = 0; i < nd::kMaxThoughtsPerResident; ++i) {
    REQUIRE(thoughts.push(make_thought(static_cast<std::int16_t>(1 + i), 0)));
  }
  REQUIRE(thoughts.size() == nd::kMaxThoughtsPerResident);

  // Слабая мысль не вытесняет сильные.
  REQUIRE_FALSE(thoughts.push(make_thought(1, 0)));
  REQUIRE(thoughts.size() == nd::kMaxThoughtsPerResident);

  // Сильная мысль занимает место самой слабой.
  REQUIRE(thoughts.push(make_thought(1000, 0)));
  REQUIRE(thoughts.size() == nd::kMaxThoughtsPerResident);

  bool has_strong = false;
  for (std::uint32_t i = 0; i < thoughts.size(); ++i) {
    if (thoughts[i].weight == 1000) {
      has_strong = true;
    }
  }
  REQUIRE(has_strong);
  REQUIRE(mood.mood == 0); // push сам mood не меняет
}
