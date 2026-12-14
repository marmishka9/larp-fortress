// tests/sim/mood/test_thoughts.cpp — тесты M30-MOOD-02 (зона tests/sim/mood/**).
//
// Покрытие:
//   * decay_thoughts уменьшает |weight| к нулю, сохраняет знак, удаляет
//     нулевые, сохраняет порядок оставшихся; count не растёт, ёмкость цела;
//   * amount <= 0 — no-op (в том числе для мыслей с уже нулевым весом);
//   * крайние значения int16 не переполняют |weight|;
//   * dominant_thought — максимальный |weight|, при равенстве первая,
//     nullptr на пустом;
//   * summarize считает знаки, sum == size(), ноль — neutral;
//   * пустой буфер безопасен для всех трёх операций;
//   * tick_mood после затухания продолжает работать (старое поведение цело).

#include <cstdint>

#include "mood.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

nd::Thought make_thought(nd::DefId id, std::int16_t weight) {
  nd::Thought thought;
  thought.id = id;
  thought.weight = weight;
  thought.expires_tick = 0;
  thought.about = nd::kNoEntity;
  return thought;
}

// Проверяет веса по порядку и то, что ids остались на своих местах.
void require_thoughts(const nd::ThoughtBuffer& buffer, const std::int16_t* weights,
                      const nd::DefId* ids, std::uint32_t count) {
  REQUIRE(buffer.size() == count);
  for (std::uint32_t i = 0; i < count; ++i) {
    REQUIRE(buffer[i].weight == weights[i]);
    REQUIRE(buffer[i].id == ids[i]);
  }
}

} // namespace

TEST_CASE("sim_mood_thoughts: decay shrinks magnitudes and keeps order", "[sim_mood][thoughts]") {
  nd::ThoughtBuffer buffer;
  buffer.push(make_thought(1, 10));
  buffer.push(make_thought(2, -4));
  buffer.push(make_thought(3, 0));
  buffer.push(make_thought(4, 7));
  buffer.push(make_thought(5, -20));

  nd::decay_thoughts(buffer, 3);

  // 0 так и остаётся нулём и удаляется; -4 уходит в -1; порядок сохранён.
  const std::int16_t after_three[] = {7, -1, 4, -17};
  const nd::DefId ids_after_three[] = {1, 2, 4, 5};
  require_thoughts(buffer, after_three, ids_after_three, 4);

  nd::decay_thoughts(buffer, 5);

  // 4 и -1 «растаяли» до нуля, 7 -> 2, -17 -> -12.
  const std::int16_t after_eight[] = {2, -12};
  const nd::DefId ids_after_eight[] = {1, 5};
  require_thoughts(buffer, after_eight, ids_after_eight, 2);

  // Затухание не трогает mood/stress-остатки буфера.
  REQUIRE(buffer.mood_carry == 0.0f);
  REQUIRE(buffer.stress_carry == 0.0f);
}

TEST_CASE("sim_mood_thoughts: decay removes everything and shrinks count", "[sim_mood][thoughts]") {
  nd::ThoughtBuffer buffer;
  buffer.push(make_thought(1, 2));
  buffer.push(make_thought(2, -3));
  buffer.push(make_thought(3, 4));

  nd::decay_thoughts(buffer, 10);
  REQUIRE(buffer.empty());
  REQUIRE(buffer.size() == 0);

  // Большое затухание по пустому буферу — no-op.
  nd::decay_thoughts(buffer, 100);
  REQUIRE(buffer.empty());
}

TEST_CASE("sim_mood_thoughts: non-positive decay is a no-op", "[sim_mood][thoughts]") {
  nd::ThoughtBuffer buffer;
  buffer.push(make_thought(1, 5));
  buffer.push(make_thought(2, 0));
  buffer.push(make_thought(3, -2));

  nd::decay_thoughts(buffer, 0);
  const std::int16_t unchanged[] = {5, 0, -2};
  const nd::DefId ids[] = {1, 2, 3};
  require_thoughts(buffer, unchanged, ids, 3);

  nd::decay_thoughts(buffer, -7);
  require_thoughts(buffer, unchanged, ids, 3);
}

TEST_CASE("sim_mood_thoughts: decay does not grow capacity", "[sim_mood][thoughts]") {
  nd::ThoughtBuffer buffer;
  for (std::uint32_t i = 0; i < nd::kMaxThoughtsPerResident; ++i) {
    buffer.push(make_thought(i + 1, 9));
  }
  REQUIRE(buffer.size() == nd::kMaxThoughtsPerResident);

  nd::decay_thoughts(buffer, 2);
  REQUIRE(buffer.size() == nd::kMaxThoughtsPerResident);
  for (std::uint32_t i = 0; i < buffer.size(); ++i) {
    REQUIRE(buffer[i].weight == 7);
    REQUIRE(buffer[i].id == i + 1);
  }

  // После полного забывания буфер снова принимает мысли: ёмкость не сузилась.
  nd::decay_thoughts(buffer, 100);
  REQUIRE(buffer.empty());
  REQUIRE(buffer.push(make_thought(1, 3)));
  REQUIRE(buffer.size() == 1);
  REQUIRE(buffer[0].weight == 3);
}

TEST_CASE("sim_mood_thoughts: decay saturates at int16 extremes", "[sim_mood][thoughts]") {
  nd::ThoughtBuffer buffer;
  buffer.push(make_thought(1, 32767));
  buffer.push(make_thought(2, -32768));

  nd::decay_thoughts(buffer, 32767);

  // |weight| берётся в int, поэтому -32768 не переполняется: остаётся -1.
  const std::int16_t expected[] = {-1};
  const nd::DefId ids[] = {2};
  require_thoughts(buffer, expected, ids, 1);
}

TEST_CASE("sim_mood_thoughts: dominant thought is the strongest by magnitude",
          "[sim_mood][thoughts]") {
  nd::ThoughtBuffer empty;
  REQUIRE(nd::dominant_thought(empty) == nullptr);

  nd::ThoughtBuffer single;
  single.push(make_thought(1, -5));
  REQUIRE(nd::dominant_thought(single) == &single[0]);

  nd::ThoughtBuffer mixed;
  mixed.push(make_thought(1, 3));
  mixed.push(make_thought(2, -10));
  mixed.push(make_thought(3, 2));
  REQUIRE(nd::dominant_thought(mixed) == &mixed[1]);
  REQUIRE(nd::dominant_thought(mixed)->weight == -10);

  // Равенство |weight| разрешается первой мыслью.
  nd::ThoughtBuffer tie;
  tie.push(make_thought(1, -4));
  tie.push(make_thought(2, 4));
  tie.push(make_thought(3, 4));
  REQUIRE(nd::dominant_thought(tie) == &tie[0]);

  // Нейтральная мысль — тоже кандидат: важно |weight|, а не знак.
  nd::ThoughtBuffer zeros;
  zeros.push(make_thought(1, 0));
  zeros.push(make_thought(2, 0));
  REQUIRE(nd::dominant_thought(zeros) == &zeros[0]);
  REQUIRE(nd::dominant_thought(zeros)->weight == 0);
}

TEST_CASE("sim_mood_thoughts: summary counts signs and matches size", "[sim_mood][thoughts]") {
  nd::ThoughtBuffer empty;
  const nd::ThoughtSummary zero = nd::summarize(empty);
  REQUIRE(zero.positive == 0);
  REQUIRE(zero.negative == 0);
  REQUIRE(zero.neutral == 0);

  nd::ThoughtBuffer mixed;
  mixed.push(make_thought(1, 5));
  mixed.push(make_thought(2, -1));
  mixed.push(make_thought(3, 0));
  mixed.push(make_thought(4, -9));
  mixed.push(make_thought(5, 3));

  const nd::ThoughtSummary summary = nd::summarize(mixed);
  REQUIRE(summary.positive == 2);
  REQUIRE(summary.negative == 2);
  REQUIRE(summary.neutral == 1);
  REQUIRE(summary.positive + summary.negative + summary.neutral == mixed.size());

  nd::ThoughtBuffer positives;
  for (std::uint32_t i = 0; i < 6; ++i) {
    positives.push(make_thought(i + 1, 6));
  }
  const nd::ThoughtSummary only_positive = nd::summarize(positives);
  REQUIRE(only_positive.positive == positives.size());
  REQUIRE(only_positive.negative == 0);
  REQUIRE(only_positive.neutral == 0);
  REQUIRE(only_positive.positive + only_positive.negative + only_positive.neutral ==
          positives.size());
}

TEST_CASE("sim_mood_thoughts: empty buffer is safe for all operations", "[sim_mood][thoughts]") {
  nd::ThoughtBuffer buffer;
  REQUIRE(buffer.empty());

  nd::decay_thoughts(buffer, 4);
  REQUIRE(buffer.empty());
  REQUIRE(nd::dominant_thought(buffer) == nullptr);

  const nd::ThoughtSummary summary = nd::summarize(buffer);
  REQUIRE(summary.positive == 0);
  REQUIRE(summary.negative == 0);
  REQUIRE(summary.neutral == 0);
}

TEST_CASE("sim_mood_thoughts: mood tick still works after decay", "[sim_mood][thoughts]") {
  nd::Mood mood{};
  nd::ThoughtBuffer thoughts;
  nd::apply_thought(mood, thoughts, make_thought(1, 30));
  REQUIRE(mood.mood == 30);
  REQUIRE(thoughts.size() == 1);

  // Все мысли забыты, но настроение остаётся: затухание — не сброс mood.
  nd::decay_thoughts(thoughts, 100);
  REQUIRE(thoughts.empty());
  REQUIRE(mood.mood == 30);

  const nd::Needs needs{};
  const nd::Personality personality{};
  nd::tick_mood(mood, thoughts, needs, personality, 5, 0.0f);
  REQUIRE(thoughts.empty());
  REQUIRE(mood.mood == 30);
  REQUIRE(mood.stress == 0);

  // Сводка и доминанта согласуются с буфером после затухания.
  nd::apply_thought(mood, thoughts, make_thought(2, -12));
  nd::apply_thought(mood, thoughts, make_thought(3, 2));
  nd::decay_thoughts(thoughts, 3);
  const nd::ThoughtSummary summary = nd::summarize(thoughts);
  REQUIRE(summary.positive == 0);
  REQUIRE(summary.negative == 1);
  REQUIRE(summary.neutral == 0);
  REQUIRE(nd::dominant_thought(thoughts) == &thoughts[0]);
  REQUIRE(nd::dominant_thought(thoughts)->weight == -9);
}
