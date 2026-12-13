// tests/sim/mood/test_breaks.cpp — тесты M5-MOOD-02 (зона tests/sim/mood/**).
//
// Покрытие:
//   * тип срыва детерминирован: стресс 80..94 паника, 95..99 уход, 100 ярость;
//     80 — порог, 79 срыва не даёт;
//   * триггеры: боль >= порога даёт ярость, критический голод — ступор
//     (при предельном стрессе — ярость);
//   * длительность ограничена и растёт с тяжестью стресса;
//   * отдых и положительные мысли ускоряют восстановление; отдых и срыв
//     заканчиваются за конечное время и снимают стресс;
//   * после срыва действует пауза, иначе срыв перезапускался бы каждый тик;
//   * одинаковые входы дают одинаковый результат (детерминизм, без RNG).

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>

#include "breaks.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

nd::Thought make_thought(std::int16_t weight) {
  nd::Thought thought;
  thought.id = 1;
  thought.weight = weight;
  thought.expires_tick = 0;
  thought.about = nd::kNoEntity;
  return thought;
}

bool close_to(float actual, float expected, float eps) {
  return std::fabs(actual - expected) <= eps;
}

// Срыв по стрессу 90: тип Panic, длительность 0.625 игровых суток.
nd::BreakState start_at_90(nd::Tick now) {
  nd::Mood mood{};
  mood.stress = 90;
  const nd::Needs needs{};
  nd::BreakState state;
  nd::maybe_start_break(state, mood, needs, 0.0f, now);
  return state;
}

struct RunResult {
  nd::MentalBreak type = nd::MentalBreak::None;
  float duration = 0.0f;
  float remaining = 0.0f;
  std::int16_t stress = 0;
};

RunResult run_sequence() {
  nd::Mood mood{};
  mood.stress = 85;
  nd::Needs needs{};
  needs.hunger = 200;
  nd::BreakState state;
  nd::ThoughtBuffer thoughts;
  thoughts.push(make_thought(6));
  nd::maybe_start_break(state, mood, needs, 0.1f, 3);
  for (int i = 0; i < 5; ++i) {
    nd::tick_break(state, mood, thoughts, (i % 2) == 0, static_cast<nd::Tick>(10 + i), 0.05f);
  }
  return RunResult{state.type, state.duration_days, state.remaining_days, mood.stress};
}

} // namespace

TEST_CASE("sim_mood_breaks: stress selects a deterministic break type", "[sim_mood][breaks]") {
  constexpr std::uint8_t kFull = 255;
  constexpr float kNoPain = 0.0f;

  REQUIRE(nd::break_type_for(0, kFull, kNoPain) == nd::MentalBreak::None);
  REQUIRE(nd::break_type_for(79, kFull, kNoPain) == nd::MentalBreak::None);
  REQUIRE(nd::break_type_for(80, kFull, kNoPain) == nd::MentalBreak::Panic);
  REQUIRE(nd::break_type_for(94, kFull, kNoPain) == nd::MentalBreak::Panic);
  REQUIRE(nd::break_type_for(95, kFull, kNoPain) == nd::MentalBreak::Flee);
  REQUIRE(nd::break_type_for(99, kFull, kNoPain) == nd::MentalBreak::Flee);
  REQUIRE(nd::break_type_for(100, kFull, kNoPain) == nd::MentalBreak::Rage);

  // Повторный вызов на тех же входах даёт тот же тип.
  for (std::int16_t stress = 80; stress <= 100; ++stress) {
    const nd::MentalBreak first = nd::break_type_for(stress, kFull, kNoPain);
    const nd::MentalBreak second = nd::break_type_for(stress, kFull, kNoPain);
    REQUIRE(first == second);
    REQUIRE(first != nd::MentalBreak::None);
  }
}

TEST_CASE("sim_mood_breaks: pain and hunger trigger breaks", "[sim_mood][breaks]") {
  constexpr std::uint8_t kFull = 255;
  constexpr std::uint8_t kHungry = 51;
  constexpr std::uint8_t kNotHungry = 52;

  REQUIRE(nd::break_type_for(10, kFull, 0.65f) == nd::MentalBreak::Rage);
  REQUIRE(nd::break_type_for(10, kFull, 0.64f) == nd::MentalBreak::None);
  REQUIRE(nd::break_type_for(0, kFull, 1.0f) == nd::MentalBreak::Rage);

  REQUIRE(nd::break_type_for(10, kHungry, 0.0f) == nd::MentalBreak::Stupor);
  REQUIRE(nd::break_type_for(10, kNotHungry, 0.0f) == nd::MentalBreak::None);
  // Предельный стресс на голоде превращает ступор в ярость.
  REQUIRE(nd::break_type_for(96, kHungry, 0.0f) == nd::MentalBreak::Rage);
  // Боль важнее голода: обе причины сразу дают ярость.
  REQUIRE(nd::break_type_for(0, kHungry, 0.9f) == nd::MentalBreak::Rage);

  // Триггеры работают и через запуск состояния, а не только через выбор типа.
  nd::Mood calm{};
  nd::Needs hungry{};
  hungry.hunger = 40;
  nd::BreakState hunger_state;
  REQUIRE(nd::maybe_start_break(hunger_state, calm, hungry, 0.0f, 0));
  REQUIRE(hunger_state.type == nd::MentalBreak::Stupor);
  REQUIRE(close_to(hunger_state.duration_days, 1.0f, 1e-5f));

  nd::BreakState pain_state;
  REQUIRE(nd::maybe_start_break(pain_state, calm, nd::Needs{}, 0.9f, 0));
  REQUIRE(pain_state.type == nd::MentalBreak::Rage);
  REQUIRE(close_to(pain_state.duration_days, 0.75f, 1e-5f));
}

TEST_CASE("sim_mood_breaks: duration is bounded and grows with stress", "[sim_mood][breaks]") {
  REQUIRE(nd::break_duration_days(nd::MentalBreak::None, 100) == 0.0f);

  // Panic: 0.5 суток у порога, 0.625 при стрессе 90.
  REQUIRE(close_to(nd::break_duration_days(nd::MentalBreak::Panic, 80), 0.5f, 1e-5f));
  REQUIRE(close_to(nd::break_duration_days(nd::MentalBreak::Panic, 90), 0.625f, 1e-5f));
  REQUIRE(close_to(nd::break_duration_days(nd::MentalBreak::Rage, 100), 1.125f, 1e-5f));
  REQUIRE(close_to(nd::break_duration_days(nd::MentalBreak::Flee, 96), 0.49f, 1e-5f));
  REQUIRE(close_to(nd::break_duration_days(nd::MentalBreak::Stupor, 0), 1.0f, 1e-5f));

  REQUIRE(nd::break_duration_days(nd::MentalBreak::Panic, 94) >
          nd::break_duration_days(nd::MentalBreak::Panic, 80));

  // Любой тип укладывается в разумный потолок: срыв конечен.
  for (const nd::MentalBreak type : {nd::MentalBreak::Rage, nd::MentalBreak::Panic,
                                     nd::MentalBreak::Stupor, nd::MentalBreak::Flee}) {
    const float duration = nd::break_duration_days(type, 100);
    REQUIRE(duration > 0.0f);
    REQUIRE(duration <= 30.0f);
  }
}

TEST_CASE("sim_mood_breaks: trigger starts, tick ends with stress relief", "[sim_mood][breaks]") {
  nd::Mood mood{};
  mood.stress = 85;
  const nd::Needs needs{};
  nd::BreakState state;

  REQUIRE(nd::maybe_start_break(state, mood, needs, 0.0f, 10));
  REQUIRE(state.active());
  REQUIRE(state.type == nd::MentalBreak::Panic);
  REQUIRE(state.started_tick == 10);
  REQUIRE(close_to(state.duration_days, 0.5625f, 1e-5f));
  REQUIRE(close_to(state.remaining_days, state.duration_days, 1e-6f));

  // Пока срыв активен, второй не начинается.
  REQUIRE_FALSE(nd::maybe_start_break(state, mood, needs, 0.0f, 11));

  const nd::ThoughtBuffer no_thoughts;
  REQUIRE_FALSE(nd::tick_break(state, mood, no_thoughts, false, 20, 0.0f));
  REQUIRE(state.active()); // нулевой шаг времени не двигает срыв

  REQUIRE_FALSE(nd::tick_break(state, mood, no_thoughts, false, 20, 0.1f));
  REQUIRE(state.active());
  REQUIRE(state.remaining_days < state.duration_days);

  REQUIRE(nd::tick_break(state, mood, no_thoughts, false, 30, 1.0f));
  REQUIRE_FALSE(state.active());
  REQUIRE(state.type == nd::MentalBreak::None);
  REQUIRE(mood.stress == 60); // 85 - 25
  REQUIRE(state.cooldown_until == 30 + 600);

  // На паузе новый срыв не начинается, даже если стресс снова высокий.
  nd::Mood stressed{};
  stressed.stress = 85;
  REQUIRE_FALSE(nd::maybe_start_break(state, stressed, needs, 0.0f, 31));
  // Пауза истекла — срыв снова возможен.
  REQUIRE(nd::maybe_start_break(state, stressed, needs, 0.0f, 630));

  // Тик неактивного срыва — no-op.
  nd::BreakState idle;
  REQUIRE_FALSE(nd::tick_break(idle, stressed, no_thoughts, false, 700, 1.0f));
}

TEST_CASE("sim_mood_breaks: rest and positive thoughts speed recovery", "[sim_mood][breaks]") {
  nd::ThoughtBuffer empty;
  nd::ThoughtBuffer positive;
  for (int i = 0; i < 10; ++i) {
    positive.push(make_thought(4));
  }
  REQUIRE(nd::positive_thought_weight(positive) == 40);

  REQUIRE(close_to(nd::recovery_speed(empty, false), 1.0f, 1e-6f));
  REQUIRE(close_to(nd::recovery_speed(empty, true), 1.6f, 1e-6f));
  REQUIRE(close_to(nd::recovery_speed(positive, false), 1.4f, 1e-6f));

  // Отрицательные мысли восстановление не ускоряют.
  nd::ThoughtBuffer negative;
  negative.push(make_thought(-50));
  REQUIRE(nd::positive_thought_weight(negative) == 0);
  REQUIRE(close_to(nd::recovery_speed(negative, false), 1.0f, 1e-6f));

  // Ускорение ограничено потолком.
  nd::ThoughtBuffer many;
  for (std::uint32_t i = 0; i < nd::kMaxThoughtsPerResident; ++i) {
    many.push(make_thought(100));
  }
  REQUIRE(close_to(nd::recovery_speed(many, true), 3.0f, 1e-6f));

  // Поведенчески: при одинаковом срыве отдых заканчивает его раньше, а
  // положительные мысли сокращают остаток.
  nd::BreakState rest = start_at_90(0);
  nd::BreakState plain = start_at_90(0);
  nd::BreakState supported = start_at_90(0);
  REQUIRE(rest.active());
  REQUIRE(plain.active());
  REQUIRE(supported.active());

  nd::Mood rest_mood{};
  rest_mood.stress = 90;
  nd::Mood plain_mood{};
  plain_mood.stress = 90;
  nd::Mood supported_mood{};
  supported_mood.stress = 90;

  REQUIRE_FALSE(nd::tick_break(rest, rest_mood, empty, true, 1, 0.2f));
  REQUIRE_FALSE(nd::tick_break(plain, plain_mood, empty, false, 1, 0.2f));
  REQUIRE_FALSE(nd::tick_break(supported, supported_mood, positive, false, 1, 0.2f));

  const bool rest_ended = nd::tick_break(rest, rest_mood, empty, true, 2, 0.2f);
  const bool plain_ended = nd::tick_break(plain, plain_mood, empty, false, 2, 0.2f);
  const bool supported_ended = nd::tick_break(supported, supported_mood, positive, false, 2, 0.2f);

  REQUIRE(rest_ended);
  REQUIRE_FALSE(rest.active());
  REQUIRE(rest_mood.stress == 65);

  REQUIRE_FALSE(plain_ended);
  REQUIRE(plain.active());
  REQUIRE(close_to(plain.remaining_days, 0.225f, 1e-4f));
  REQUIRE(plain_mood.stress == 90);

  REQUIRE_FALSE(supported_ended);
  REQUIRE(supported.active());
  REQUIRE(supported.remaining_days < plain.remaining_days);
}

TEST_CASE("sim_mood_breaks: same inputs produce the same run", "[sim_mood][breaks]") {
  const RunResult first = run_sequence();
  const RunResult second = run_sequence();

  REQUIRE(first.type == second.type);
  REQUIRE(first.type == nd::MentalBreak::Panic);
  REQUIRE(close_to(first.duration, second.duration, 1e-6f));
  REQUIRE(close_to(first.remaining, second.remaining, 1e-6f));
  REQUIRE(first.stress == second.stress);
  REQUIRE(first.remaining > 0.0f);
  REQUIRE(first.remaining < first.duration);
}

TEST_CASE("sim_mood_breaks: break names are stable", "[sim_mood][breaks]") {
  REQUIRE(nd::mental_break_name(nd::MentalBreak::None) != nullptr);
  REQUIRE(nd::mental_break_name(nd::MentalBreak::Rage) != nullptr);
  REQUIRE(nd::mental_break_name(nd::MentalBreak::Panic) != nullptr);
  REQUIRE(nd::mental_break_name(nd::MentalBreak::Stupor) != nullptr);
  REQUIRE(nd::mental_break_name(nd::MentalBreak::Flee) != nullptr);
  REQUIRE(nd::mental_break_name(static_cast<nd::MentalBreak>(200)) != nullptr);
}
