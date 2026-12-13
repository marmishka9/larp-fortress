// tests/sim/ai/test_utility_ai.cpp — тесты M5-AI-01 (зона tests/sim/ai/**).
//
// Покрытие:
//   * голодный выбирает Eat, уставший — Sleep (даже в рабочий час);
//   * при полных потребностях и открытой работе выбирается Work с job/target;
//   * без доступной работы остаётся Idle/Social, а не Work;
//   * расписание (Work/Rest/Alarm) смещает выбор, не перебивая критические
//     потребности; приоритет работ 1..5 ограничивает принимаемые работы;
//   * навык и стресс меняют score работы в ожидаемую сторону;
//   * фазы решений 0.5 Гц: на каждом тике думает 1/40 жителей;
//   * снимок работ выбирает лучший priority и отдельно Haul;
//   * RNG детерминирован при одинаковом seed (near-tie выбор);
//   * PathService: plan_path создаёт и снимает запись поиска, без утечек;
//   * nullptr-поля ResidentView не роняют решение.

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "job_board.hpp"
#include "mood.hpp"
#include "needs.hpp"
#include "path_service.hpp"
#include "relationship_graph.hpp"
#include "schedule.hpp"
#include "utility_ai.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

nd::Vec3i tile(int x, int y = 0, int z = 0) {
  return nd::Vec3i{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                   static_cast<std::int16_t>(z)};
}

nd::EntityId entity(std::uint32_t raw) {
  return static_cast<nd::EntityId>(raw);
}

nd::ResidentView make_view(nd::EntityId id, const nd::Needs& needs, const nd::Mood& mood,
                           const nd::Personality& personality, const nd::Skills& skills) {
  nd::ResidentView view;
  view.id = id;
  view.needs = &needs;
  view.mood = &mood;
  view.personality = &personality;
  view.skills = &skills;
  return view;
}

nd::JobId add_job(nd::JobBoard& board, nd::JobKind kind, int x, std::uint8_t priority) {
  const nd::JobId id = board.create(kind, tile(x));
  nd::jobs_detail::set_priority(board, id, priority);
  return id;
}

float score_of(const nd::Decision& decision, nd::ActionKind action) {
  return decision.scores[static_cast<std::size_t>(action)];
}

} // namespace

TEST_CASE("sim_ai: hungry resident chooses eat", "[sim_ai]") {
  nd::Needs needs;
  nd::set_need_value(needs, nd::NeedKind::Hunger, 0.0f); // остальные полны

  const nd::Mood mood{};
  const nd::Personality personality{};
  const nd::Skills skills{};
  const nd::ResidentView view = make_view(entity(1), needs, mood, personality, skills);

  nd::Schedule schedule{nd::ScheduleBlock::Work};
  nd::JobBoard board;
  add_job(board, nd::JobKind::Dig, 3, 1); // работа есть, но голод сильнее

  nd::UtilityAI ai(101);
  ai.refresh_jobs(board, nd::JobRegion{}, 0, 0);

  const nd::Decision decision = ai.decide(view, schedule, 0);
  REQUIRE(decision.action == nd::ActionKind::Eat);
  REQUIRE(decision.utility == score_of(decision, nd::ActionKind::Eat));
  REQUIRE(score_of(decision, nd::ActionKind::Eat) > score_of(decision, nd::ActionKind::Work));
  REQUIRE(score_of(decision, nd::ActionKind::Eat) > score_of(decision, nd::ActionKind::Idle));
  REQUIRE_FALSE(decision.has_job);
  REQUIRE(decision.block == nd::ScheduleBlock::Work);
}

TEST_CASE("sim_ai: tired resident chooses sleep", "[sim_ai]") {
  nd::Needs needs;
  nd::set_need_value(needs, nd::NeedKind::Sleep, 0.0f);

  const nd::Mood mood{};
  const nd::Personality personality{};
  const nd::Skills skills{};
  const nd::ResidentView view = make_view(entity(2), needs, mood, personality, skills);

  nd::Schedule schedule{nd::ScheduleBlock::Work}; // даже в рабочий час
  nd::JobBoard board;
  add_job(board, nd::JobKind::Dig, 1, 1);

  nd::UtilityAI ai(102);
  ai.refresh_jobs(board, nd::JobRegion{}, 0, 0);

  const nd::Decision decision = ai.decide(view, schedule, 0);
  REQUIRE(decision.action == nd::ActionKind::Sleep);
  REQUIRE(score_of(decision, nd::ActionKind::Sleep) > score_of(decision, nd::ActionKind::Work));
  REQUIRE(score_of(decision, nd::ActionKind::Sleep) > score_of(decision, nd::ActionKind::Idle));
}

TEST_CASE("sim_ai: thirsty resident chooses drink", "[sim_ai]") {
  nd::Needs needs;
  nd::set_need_value(needs, nd::NeedKind::Thirst, 0.0f); // остальные полны

  const nd::Mood mood{};
  const nd::Personality personality{};
  const nd::Skills skills{};
  const nd::ResidentView view = make_view(entity(14), needs, mood, personality, skills);

  nd::Schedule schedule{nd::ScheduleBlock::Work}; // даже в рабочий час
  nd::JobBoard board;
  add_job(board, nd::JobKind::Dig, 2, 1);

  nd::UtilityAI ai(114);
  ai.refresh_jobs(board, nd::JobRegion{}, 0, 0);

  const nd::Decision decision = ai.decide(view, schedule, 0);
  REQUIRE(decision.action == nd::ActionKind::Drink);
  REQUIRE(score_of(decision, nd::ActionKind::Drink) > score_of(decision, nd::ActionKind::Eat));
  REQUIRE(score_of(decision, nd::ActionKind::Drink) > score_of(decision, nd::ActionKind::Work));
  REQUIRE_FALSE(decision.has_job);
}

TEST_CASE("sim_ai: satisfied resident with a job chooses work", "[sim_ai]") {
  const nd::Needs needs{}; // все потребности полны
  const nd::Mood mood{};
  const nd::Personality personality{};
  const nd::Skills skills{};
  const nd::ResidentView view = make_view(entity(3), needs, mood, personality, skills);

  nd::Schedule schedule{nd::ScheduleBlock::Work};
  nd::JobBoard board;
  const nd::JobId job = add_job(board, nd::JobKind::Dig, 4, 2);

  nd::UtilityAI ai(103);
  ai.refresh_jobs(board, nd::JobRegion{}, 0, 0);

  const nd::Decision decision = ai.decide(view, schedule, 0);
  REQUIRE(decision.action == nd::ActionKind::Work);
  REQUIRE(decision.has_job);
  REQUIRE(decision.job == job);
  REQUIRE(decision.job_kind == nd::JobKind::Dig);
  REQUIRE(decision.target.x == 4);
  REQUIRE(score_of(decision, nd::ActionKind::Work) > score_of(decision, nd::ActionKind::Idle));
}

TEST_CASE("sim_ai: no open work falls back to idle or social", "[sim_ai]") {
  const nd::Needs needs{};
  const nd::Mood mood{};
  const nd::Personality personality{};
  const nd::Skills skills{};
  const nd::ResidentView view = make_view(entity(4), needs, mood, personality, skills);

  nd::Schedule schedule{nd::ScheduleBlock::Work};
  nd::JobBoard board; // ни одной работы

  nd::UtilityAI ai(104);
  ai.refresh_jobs(board, nd::JobRegion{}, 0, 0);

  const nd::Decision decision = ai.decide(view, schedule, 0);
  REQUIRE((decision.action == nd::ActionKind::Idle || decision.action == nd::ActionKind::Social));
  REQUIRE(decision.action != nd::ActionKind::Work);
  REQUIRE(decision.action != nd::ActionKind::Haul);
  REQUIRE_FALSE(decision.has_job);
  REQUIRE(score_of(decision, nd::ActionKind::Work) == 0.0f);
  REQUIRE(score_of(decision, nd::ActionKind::Haul) == 0.0f);
}

TEST_CASE("sim_ai: schedule work/rest/alarm shifts the choice", "[sim_ai]") {
  const nd::Needs needs{};
  const nd::Mood mood{};
  const nd::Personality personality{};
  const nd::Skills skills{};
  const nd::ResidentView view = make_view(entity(5), needs, mood, personality, skills);

  nd::JobBoard board;
  add_job(board, nd::JobKind::Dig, 1, 1);

  nd::UtilityAI ai(105);
  ai.refresh_jobs(board, nd::JobRegion{}, 0, 0);

  nd::Schedule work{nd::ScheduleBlock::Work};
  const nd::Decision work_decision = ai.decide(view, work, 0);
  REQUIRE(work_decision.action == nd::ActionKind::Work);

  nd::Schedule rest{nd::ScheduleBlock::Rest};
  const nd::Decision rest_decision = ai.decide(view, rest, 0);
  REQUIRE(rest_decision.action == nd::ActionKind::Idle);

  nd::Schedule alarm{nd::ScheduleBlock::Rest};
  alarm.set_alarm(true);
  const nd::Decision alarm_decision = ai.decide(view, alarm, 0);
  REQUIRE(alarm_decision.action == nd::ActionKind::Work);
  REQUIRE(alarm_decision.block == nd::ScheduleBlock::Alarm);
}

TEST_CASE("sim_ai: schedule work priority gates accepted jobs", "[sim_ai]") {
  const nd::Needs needs{};
  const nd::Mood mood{};
  const nd::Personality personality{};
  const nd::Skills skills{};
  const nd::ResidentView view = make_view(entity(6), needs, mood, personality, skills);

  nd::JobBoard board;
  add_job(board, nd::JobKind::Dig, 1, 5); // низший приоритет

  nd::UtilityAI ai(106);
  ai.refresh_jobs(board, nd::JobRegion{}, 0, 0);

  nd::Schedule schedule{nd::ScheduleBlock::Work};
  schedule.set_work_priority(2);
  const nd::Decision blocked = ai.decide(view, schedule, 0);
  REQUIRE(blocked.action != nd::ActionKind::Work);
  REQUIRE_FALSE(blocked.has_job);

  schedule.set_work_priority(5);
  const nd::Decision allowed = ai.decide(view, schedule, 0);
  REQUIRE(allowed.action == nd::ActionKind::Work);
  REQUIRE(allowed.has_job);
}

TEST_CASE("sim_ai: skill raises and stress lowers work score", "[sim_ai]") {
  const nd::Needs needs{};
  const nd::Mood calm{};
  nd::Mood stressed{};
  stressed.stress = 100;
  const nd::Personality personality{};
  const nd::Skills novice{};
  nd::Skills expert{};
  expert.set_level(nd::JobKind::Dig, nd::Skills::kMaxLevel);

  nd::Schedule schedule{nd::ScheduleBlock::Work};
  nd::JobBoard board;
  add_job(board, nd::JobKind::Dig, 1, 1);

  nd::UtilityAI ai(107);
  ai.refresh_jobs(board, nd::JobRegion{}, 0, 0);

  const nd::Decision novice_decision =
      ai.decide(make_view(entity(7), needs, calm, personality, novice), schedule, 0);
  const nd::Decision expert_decision =
      ai.decide(make_view(entity(8), needs, calm, personality, expert), schedule, 0);
  const nd::Decision stressed_decision =
      ai.decide(make_view(entity(9), needs, stressed, personality, expert), schedule, 0);

  REQUIRE(score_of(expert_decision, nd::ActionKind::Work) >
          score_of(novice_decision, nd::ActionKind::Work));
  REQUIRE(score_of(stressed_decision, nd::ActionKind::Work) <
          score_of(expert_decision, nd::ActionKind::Work));
}

TEST_CASE("sim_ai: stress re-prioritises actions toward rest and needs", "[sim_ai]") {
  const nd::Personality personality{};
  const nd::Skills skills{};

  nd::Mood calm{};
  nd::Mood breaking{};
  breaking.stress = 100; // docs/SPEC.md §6.3: 80..100 — риск срыва, 100 — срыв

  nd::Schedule schedule{nd::ScheduleBlock::Work};
  nd::JobBoard board;
  add_job(board, nd::JobKind::Dig, 1, 1);

  nd::UtilityAI ai(115);
  ai.refresh_jobs(board, nd::JobRegion{}, 0, 0);

  // Полные потребности: в покое — работа, в срыве — отдых вместо работы.
  const nd::Needs full{};
  const nd::Decision calm_satisfied =
      ai.decide(make_view(entity(15), full, calm, personality, skills), schedule, 0);
  const nd::Decision breaking_satisfied =
      ai.decide(make_view(entity(15), full, breaking, personality, skills), schedule, 0);
  REQUIRE(calm_satisfied.action == nd::ActionKind::Work);
  REQUIRE(breaking_satisfied.action == nd::ActionKind::Idle);
  REQUIRE(score_of(breaking_satisfied, nd::ActionKind::Idle) >
          score_of(breaking_satisfied, nd::ActionKind::Work));

  // Умеренный голод: в покое работа выигрывает, под стрессом — еда (потребность
  // усиливается, работа штрафуется, но отдых не подавляет неотложную еду).
  nd::Needs hungry;
  nd::set_need_value(hungry, nd::NeedKind::Hunger, 33.0f);
  const nd::Decision calm_hungry =
      ai.decide(make_view(entity(16), hungry, calm, personality, skills), schedule, 0);
  const nd::Decision breaking_hungry =
      ai.decide(make_view(entity(16), hungry, breaking, personality, skills), schedule, 0);
  REQUIRE(calm_hungry.action == nd::ActionKind::Work);
  REQUIRE(breaking_hungry.action == nd::ActionKind::Eat);
  REQUIRE(score_of(breaking_hungry, nd::ActionKind::Eat) >
          score_of(breaking_hungry, nd::ActionKind::Work));
}

TEST_CASE("sim_ai: extreme inputs give finite deterministic scores", "[sim_ai]") {
  // Все потребности пусты, mood/stress на границах int16: score обязан
  // остаться конечным (без NaN/inf), а два AI с одним seed — совпасть.
  nd::Needs needs{};
  nd::Mood mood;
  mood.stress = 32767;
  mood.mood = -32768;
  nd::Personality personality;
  personality.facets.fill(255);
  nd::Skills skills;
  skills.set_level(nd::JobKind::Dig, nd::Skills::kMaxLevel);

  nd::Schedule schedule{nd::ScheduleBlock::Work};
  nd::JobBoard board;
  add_job(board, nd::JobKind::Dig, 1, 1);

  nd::UtilityAI first(4242);
  nd::UtilityAI second(4242);
  first.refresh_jobs(board, nd::JobRegion{}, 0, 0);
  second.refresh_jobs(board, nd::JobRegion{}, 0, 0);

  const nd::ResidentView view = make_view(entity(17), needs, mood, personality, skills);
  for (nd::Tick tick = 0; tick < nd::UtilityAI::kDecisionIntervalTicks; ++tick) {
    const nd::Decision a = first.decide(view, schedule, tick);
    const nd::Decision b = second.decide(view, schedule, tick);
    REQUIRE(a.action == b.action);
    for (float score : a.scores) {
      REQUIRE(std::isfinite(score));
      REQUIRE(score >= 0.0f);
    }
  }
}

TEST_CASE("sim_ai: social action wins when social need is critical", "[sim_ai]") {
  nd::Needs needs;
  nd::set_need_value(needs, nd::NeedKind::Social, 0.0f);
  const nd::Mood mood{};
  const nd::Personality personality{};
  const nd::Skills skills{};

  nd::Schedule schedule{nd::ScheduleBlock::Rest};
  nd::RelationshipGraph graph;
  REQUIRE(graph.add(entity(10), entity(11), 50));

  nd::UtilityAI ai(108); // снимок работ пуст: работы нет

  const nd::Decision decision =
      ai.decide(make_view(entity(10), needs, mood, personality, skills), schedule, &graph, 0);
  REQUIRE(decision.action == nd::ActionKind::Social);
  REQUIRE(score_of(decision, nd::ActionKind::Social) > score_of(decision, nd::ActionKind::Idle));
}

TEST_CASE("sim_ai: decision phases spread 1000 residents over 40 ticks", "[sim_ai]") {
  constexpr std::uint32_t kResidents = 1000;
  constexpr std::uint32_t kPhases = nd::UtilityAI::kDecisionIntervalTicks;

  for (nd::Tick tick = 0; tick < kPhases; ++tick) {
    std::uint32_t due = 0;
    for (std::uint32_t i = 0; i < kResidents; ++i) {
      if (nd::UtilityAI::decision_due(i, tick)) {
        ++due;
      }
    }
    REQUIRE(due == kResidents / kPhases); // 25, а не 1000
  }

  // Каждый житель думает ровно один раз за окно фазы.
  for (std::uint32_t i = 0; i < kResidents; ++i) {
    std::uint32_t count = 0;
    for (nd::Tick tick = 0; tick < kPhases; ++tick) {
      if (nd::UtilityAI::decision_due(i, tick)) {
        ++count;
      }
    }
    REQUIRE(count == 1);
    REQUIRE(nd::UtilityAI::decision_phase(i) == i % kPhases);
  }
}

TEST_CASE("sim_ai: job snapshot indexes best work and haul separately", "[sim_ai]") {
  nd::JobBoard board;
  const nd::JobId low = add_job(board, nd::JobKind::Dig, 1, 5);
  const nd::JobId best = add_job(board, nd::JobKind::Dig, 2, 1);
  add_job(board, nd::JobKind::Cook, 3, 1); // тот же priority, но вид позже Dig
  const nd::JobId haul = add_job(board, nd::JobKind::Haul, 4, 1);

  nd::UtilityAI ai(109);
  ai.refresh_jobs(board, nd::JobRegion{}, 0, 0);

  const nd::JobChoice work = nd::best_work(ai.jobs());
  REQUIRE(work.found);
  REQUIRE(work.kind == nd::JobKind::Dig);
  REQUIRE(work.id == best);
  REQUIRE(work.priority == 1);
  REQUIRE(work.target.x == 2);
  REQUIRE(low != best);

  const nd::JobChoice haul_choice = nd::best_haul(ai.jobs());
  REQUIRE(haul_choice.found);
  REQUIRE(haul_choice.kind == nd::JobKind::Haul);
  REQUIRE(haul_choice.id == haul);
  REQUIRE(haul_choice.priority == 1);
}

TEST_CASE("sim_ai: near ties are resolved deterministically by seeded Rng", "[sim_ai]") {
  nd::Needs needs;
  nd::set_need_value(needs, nd::NeedKind::Hunger, 0.0f);
  nd::set_need_value(needs, nd::NeedKind::Thirst, 0.0f);

  const nd::Mood mood{};
  const nd::Personality personality{};
  const nd::Skills skills{};
  const nd::ResidentView view = make_view(entity(12), needs, mood, personality, skills);
  const nd::Schedule schedule{nd::ScheduleBlock::Work};

  nd::UtilityTuning tuning;
  tuning.eat = 2.0f;
  tuning.drink = 2.0f; // Eat и Drink дают ровно одинаковый score

  nd::UtilityAI first(777, tuning);
  nd::UtilityAI second(777, tuning);

  for (nd::Tick tick = 0; tick < nd::UtilityAI::kDecisionIntervalTicks; ++tick) {
    const nd::Decision a = first.decide(view, schedule, tick);
    const nd::Decision b = second.decide(view, schedule, tick);
    REQUIRE(a.action == b.action);
    REQUIRE(a.utility == b.utility);
    REQUIRE((a.action == nd::ActionKind::Eat || a.action == nd::ActionKind::Drink));
  }
}

TEST_CASE("sim_ai: null resident data degrades to idle", "[sim_ai]") {
  const nd::ResidentView view; // все указатели null, условий нет
  const nd::Schedule schedule{nd::ScheduleBlock::Work};

  nd::UtilityAI ai(110);
  const nd::Decision decision = ai.decide(view, schedule, 0);
  REQUIRE(decision.action == nd::ActionKind::Idle);
  REQUIRE_FALSE(decision.has_job);
}

TEST_CASE("sim_ai: plan_path opens and releases a PathService search", "[sim_ai]") {
  nd::World world;
  world.size = nd::Vec3i{8, 8, 1};
  nd::PathService paths;
  const nd::EntityId self = entity(42);

  {
    const nd::PathSearch search =
        nd::UtilityAI::plan_path(paths, world, self, tile(0), tile(4, 4, 0), 100, 2, 40);
    REQUIRE(search.search_id != nd::kInvalidPathSearch);
    REQUIRE(paths.active_searches() == 1);
    REQUIRE(paths.priority(search.search_id) == 2);
    REQUIRE(paths.deadline(search.search_id) == 140);
  }
  REQUIRE(paths.active_searches() == 0);
}

TEST_CASE("sim_ai: many path searches leave no schedule records behind", "[sim_ai]") {
  nd::World world;
  world.size = nd::Vec3i{8, 8, 1};
  nd::PathService paths;
  const nd::EntityId self = entity(43);

  {
    std::vector<nd::PathSearch> searches;
    searches.reserve(64);
    for (std::uint32_t i = 0; i < 64; ++i) {
      searches.push_back(
          nd::UtilityAI::plan_path(paths, world, self, tile(0), tile(4, 4, 0), i, 3, 40));
    }
    REQUIRE(paths.active_searches() == 64);
  }
  REQUIRE(paths.active_searches() == 0);
}
