// src/sim/ai/utility_ai.cpp — utility AI жителя (M5-AI-01).
//
// Зона: src/sim/ai/** (AGENTS.md §2). Формулы score и инварианты — в
// utility_ai.hpp; здесь только реализация.
//
// Горячий путь (decide) не аллоцирует: все массивы фиксированного размера,
// снимок работ — std::array, scratch-вектор переиспользуется refresh_jobs.
// RNG и снимок живут в объекте UtilityAI, глобального состояния нет.

#include "utility_ai.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "job_board.hpp"
#include "mood.hpp"
#include "needs.hpp"
#include "path_service.hpp"
#include "relationship_graph.hpp"

namespace nd {
namespace {

constexpr std::size_t kEat = static_cast<std::size_t>(ActionKind::Eat);
constexpr std::size_t kDrink = static_cast<std::size_t>(ActionKind::Drink);
constexpr std::size_t kSleep = static_cast<std::size_t>(ActionKind::Sleep);
constexpr std::size_t kWork = static_cast<std::size_t>(ActionKind::Work);
constexpr std::size_t kHaul = static_cast<std::size_t>(ActionKind::Haul);
constexpr std::size_t kSocial = static_cast<std::size_t>(ActionKind::Social);
constexpr std::size_t kIdle = static_cast<std::size_t>(ActionKind::Idle);

float clampf(float value, float lo, float hi) noexcept {
  if (value < lo) {
    return lo;
  }
  return value > hi ? hi : value;
}

// Грань личности: 0 в контрактном Personality означает «не задана» и
// трактуется нейтрально (0.5), как в mood.hpp::personality_modifiers.
float facet01(std::uint8_t value) noexcept {
  return value == 0 ? 0.5f : static_cast<float>(value) / 255.0f;
}

float skill01(std::uint8_t level) noexcept {
  const std::uint8_t capped = level > Skills::kMaxLevel ? Skills::kMaxLevel : level;
  return static_cast<float>(capped) / static_cast<float>(Skills::kMaxLevel);
}

float need_deficit(const Needs* needs, NeedKind kind) noexcept {
  if (needs == nullptr) {
    return 0.0f;
  }
  const float value = nd::need_value(*needs, kind);
  return clampf((kNeedMax - value) / kNeedMax, 0.0f, 1.0f);
}

// need(weight, d) = weight * d^2 * критический множитель.
float need_action_score(float weight, float deficit, const UtilityTuning& tuning) noexcept {
  const float d = clampf(deficit, 0.0f, 1.0f);
  float score = weight * d * d;
  if (d >= tuning.critical_deficit) {
    score *= tuning.critical_boost;
  }
  return score;
}

// job_factor(p) = 1 + 0.25 * (5 - p) / 4; p вне 1..5 зажимается.
float job_factor(std::uint8_t priority) noexcept {
  const int p = priority < 1 ? 1 : (priority > 5 ? 5 : static_cast<int>(priority));
  return 1.0f + 0.25f * static_cast<float>(5 - p) / 4.0f;
}

float schedule_multiplier(ActionKind action, ScheduleBlock block,
                          const UtilityTuning& tuning) noexcept {
  switch (block) {
  case ScheduleBlock::Sleep:
    switch (action) {
    case ActionKind::Sleep:
      return tuning.sleep_block_sleep;
    case ActionKind::Work:
    case ActionKind::Haul:
      return tuning.sleep_block_work;
    case ActionKind::Social:
    case ActionKind::Idle:
      return tuning.sleep_block_social_idle;
    default:
      return 1.0f;
    }
  case ScheduleBlock::Work:
    switch (action) {
    case ActionKind::Sleep:
      return tuning.work_block_sleep;
    case ActionKind::Work:
    case ActionKind::Haul:
      return tuning.work_block_work;
    case ActionKind::Social:
    case ActionKind::Idle:
      return tuning.work_block_social_idle;
    default:
      return 1.0f;
    }
  case ScheduleBlock::Rest:
    switch (action) {
    case ActionKind::Sleep:
      return tuning.rest_block_sleep;
    case ActionKind::Work:
    case ActionKind::Haul:
      return tuning.rest_block_work;
    case ActionKind::Social:
    case ActionKind::Idle:
      return tuning.rest_block_social_idle;
    default:
      return 1.0f;
    }
  case ScheduleBlock::Alarm:
    switch (action) {
    case ActionKind::Sleep:
      return tuning.alarm_block_sleep;
    case ActionKind::Work:
    case ActionKind::Haul:
      return tuning.alarm_block_work;
    case ActionKind::Social:
    case ActionKind::Idle:
      return tuning.alarm_block_social_idle;
    default:
      return 1.0f;
    }
  case ScheduleBlock::Count:
    break;
  }
  return 1.0f;
}

// splitmix64-финализатор: близкие seed (0, 1, 2, ...) не должны давать
// коррелированные первые выходы. Копия формулы core/rng, чтобы не тянуть
// приватный заголовок другого модуля в зону sim.
std::uint64_t mix_seed(std::uint64_t seed) noexcept {
  seed += 0x9E3779B97F4A7C15ull;
  seed = (seed ^ (seed >> 30u)) * 0xBF58476D1CE4E5B9ull;
  seed = (seed ^ (seed >> 27u)) * 0x94D049BB133111EBull;
  return seed ^ (seed >> 31u);
}

Rng make_rng(std::uint64_t seed) noexcept {
  Rng rng{};
  rng.state = mix_seed(seed);
  return rng;
}

} // namespace

const JobSnapshot::Slot& JobSnapshot::slot(JobKind kind) const noexcept {
  static const Slot empty{};
  const auto index = static_cast<std::size_t>(kind);
  return index < slots.size() ? slots[index] : empty;
}

JobChoice best_work(const JobSnapshot& snapshot) noexcept {
  JobChoice choice;
  for (std::size_t i = 0; i < snapshot.slots.size(); ++i) {
    if (i == static_cast<std::size_t>(JobKind::Haul)) {
      continue;
    }
    const JobSnapshot::Slot& slot = snapshot.slots[i];
    if (slot.count == 0 || slot.priority == 0) {
      continue;
    }
    // Строгое «<»: при равном priority выигрывает вид с меньшим номером.
    if (!choice.found || slot.priority < choice.priority) {
      choice.found = true;
      choice.kind = static_cast<JobKind>(i);
      choice.id = slot.id;
      choice.priority = slot.priority;
      choice.target = slot.target;
    }
  }
  return choice;
}

JobChoice best_haul(const JobSnapshot& snapshot) noexcept {
  JobChoice choice;
  const JobSnapshot::Slot& slot = snapshot.slot(JobKind::Haul);
  if (slot.count == 0 || slot.priority == 0) {
    return choice;
  }
  choice.found = true;
  choice.kind = JobKind::Haul;
  choice.id = slot.id;
  choice.priority = slot.priority;
  choice.target = slot.target;
  return choice;
}

UtilityAI::UtilityAI() noexcept : rng_(make_rng(kDefaultSeed)) {
  scratch_.reserve(1024);
}

UtilityAI::UtilityAI(UtilityTuning tuning) noexcept
    : tuning_(tuning), rng_(make_rng(kDefaultSeed)) {
  scratch_.reserve(1024);
}

UtilityAI::UtilityAI(std::uint64_t seed, UtilityTuning tuning) noexcept
    : tuning_(tuning), rng_(make_rng(seed)) {
  scratch_.reserve(1024);
}

void UtilityAI::set_seed(std::uint64_t seed) noexcept {
  rng_ = make_rng(seed);
}

void UtilityAI::refresh_jobs(const JobBoard& board, JobRegion region, std::uint16_t filter,
                             Tick now) {
  snapshot_ = JobSnapshot{};
  snapshot_.valid = true;
  snapshot_.refreshed_tick = now;
  snapshot_.region = region;
  snapshot_.filter = filter;

  scratch_.clear();
  board.query(JobKind::Count, filter, region, scratch_);

  for (JobId id : scratch_) {
    const Job* job = board.get(id);
    if (job == nullptr) {
      continue;
    }
    const auto index = static_cast<std::size_t>(job->kind);
    if (index >= snapshot_.slots.size()) {
      continue;
    }
    JobSnapshot::Slot& slot = snapshot_.slots[index];
    if (slot.count == 0) {
      slot.id = job->id;
      slot.priority = job->priority;
      slot.target = job->target;
    }
    ++slot.count;
  }
}

Decision UtilityAI::decide(const ResidentView& view, const Schedule& schedule, Tick now) noexcept {
  return decide(view, schedule, nullptr, now);
}

Decision UtilityAI::decide(const ResidentView& view, const Schedule& schedule,
                           const RelationshipGraph* relations, Tick now) noexcept {
  Decision decision;
  const ScheduleBlock block = schedule.effective_block(now);
  decision.block = block;

  const float stress01 = view.mood != nullptr
                             ? clampf(static_cast<float>(view.mood->stress) / 100.0f, 0.0f, 1.0f)
                             : 0.0f;
  const float mood01 =
      view.mood != nullptr
          ? clampf((static_cast<float>(view.mood->mood) + 100.0f) / 200.0f, 0.0f, 1.0f)
          : 0.5f;

  const PersonalityFacets facets{};
  float discipline = 0.5f;
  float cheerfulness = 0.5f;
  if (view.personality != nullptr) {
    discipline = facet01(view.personality->facets[facets.discipline]);
    cheerfulness = facet01(view.personality->facets[facets.cheerfulness]);
  }

  const float need_mult = 1.0f + tuning_.need_stress_boost * stress01;

  const float d_hunger = need_deficit(view.needs, NeedKind::Hunger);
  const float d_thirst = need_deficit(view.needs, NeedKind::Thirst);
  const float d_sleep = need_deficit(view.needs, NeedKind::Sleep);
  const float d_comfort = need_deficit(view.needs, NeedKind::Comfort);
  const float d_hygiene = need_deficit(view.needs, NeedKind::Hygiene);
  const float d_social = need_deficit(view.needs, NeedKind::Social);
  const float d_fun = need_deficit(view.needs, NeedKind::Fun);

  std::array<float, kActionCount> scores{};

  scores[kEat] =
      view.food_available ? need_action_score(tuning_.eat, d_hunger, tuning_) * need_mult : 0.0f;
  scores[kDrink] =
      view.drink_available ? need_action_score(tuning_.drink, d_thirst, tuning_) * need_mult : 0.0f;
  scores[kSleep] = view.can_sleep ? need_action_score(tuning_.sleep, d_sleep, tuning_) * need_mult *
                                        schedule_multiplier(ActionKind::Sleep, block, tuning_)
                                  : 0.0f;

  const float social_base = std::max(need_action_score(tuning_.social, d_social, tuning_),
                                     0.5f * need_action_score(tuning_.social, d_fun, tuning_));
  float social = social_base * need_mult * (0.75f + 0.5f * cheerfulness) *
                 schedule_multiplier(ActionKind::Social, block, tuning_);
  if (relations != nullptr && relations->degree(view.id) == 0) {
    // Не с кем общаться: социальное действие возможно, но заметно слабее.
    social *= 0.25f;
  }
  scores[kSocial] = social;

  const float idle_deficit =
      0.5f * d_fun * d_fun + 0.3f * d_comfort * d_comfort + 0.2f * d_hygiene * d_hygiene;
  // Канал восстановления от стресса. urgent — неотложные потребности: пока
  // житель голоден/хочет пить/спать, отдых от стресса не перебивает их.
  const float urgent = std::max(std::max(d_hunger, d_thirst), d_sleep);
  const float stress_relief =
      tuning_.stress_rest_boost * stress01 * stress01 * (1.0f - clampf(urgent, 0.0f, 1.0f));
  const float idle_schedule = schedule_multiplier(ActionKind::Idle, block, tuning_);
  scores[kIdle] = tuning_.idle * (tuning_.idle_base + idle_deficit) * idle_schedule + stress_relief;

  const JobChoice work = best_work(snapshot_);
  const JobChoice haul = best_haul(snapshot_);
  const bool work_allowed = work.found && work.priority <= schedule.work_priority();
  const bool haul_allowed = haul.found && haul.priority <= schedule.work_priority();

  const float mood_factor = tuning_.work_mood_floor + (1.0f - tuning_.work_mood_floor) * mood01;
  const float stress_factor = 1.0f - tuning_.work_stress_penalty * stress01;
  const float personality_factor = 0.75f + 0.5f * discipline;

  if (work_allowed) {
    const float skill = view.skills != nullptr ? skill01(view.skills->level(work.kind)) : 0.0f;
    scores[kWork] = tuning_.work * mood_factor * stress_factor * personality_factor *
                    (1.0f + tuning_.work_skill_bonus * skill) * job_factor(work.priority) *
                    schedule_multiplier(ActionKind::Work, block, tuning_);
  }
  if (haul_allowed) {
    const float skill = view.skills != nullptr ? skill01(view.skills->level(JobKind::Haul)) : 0.0f;
    scores[kHaul] = tuning_.haul * mood_factor * stress_factor * personality_factor *
                    (1.0f + tuning_.work_skill_bonus * skill) * job_factor(haul.priority) *
                    schedule_multiplier(ActionKind::Haul, block, tuning_);
  }

  if (!work_allowed && !haul_allowed) {
    // Автозамена расписания (docs/SPEC.md §7.3). Work/Haul не получают бонус:
    // иначе работа без работы могла бы победить Idle.
    const ActionKind fallback = schedule.fallback_action(now);
    if (fallback != ActionKind::Work && fallback != ActionKind::Haul) {
      const auto index = static_cast<std::size_t>(fallback);
      if (index < scores.size()) {
        scores[index] += tuning_.fallback_bonus;
      }
    }
  }

  if (tuning_.jitter > 0.0f) {
    for (float& score : scores) {
      score *= 1.0f + (rng_.next_float() * 2.0f - 1.0f) * tuning_.jitter;
    }
  }

  decision.scores = scores;

  float best = -1.0f;
  std::size_t best_index = kIdle;
  for (std::size_t i = 0; i < scores.size(); ++i) {
    if (scores[i] > best) {
      best = scores[i];
      best_index = i;
    }
  }

  if (best <= 0.0f) {
    decision.action = ActionKind::Idle;
    decision.utility = scores[kIdle];
    return decision;
  }

  // Near-tie: RNG выбирает среди действий, отличающихся от лучшего не более
  // чем на tie_epsilon. Это единственное место, где решение недетерминировано
  // при одинаковом seed (сам выбор детерминирован seed'ом).
  std::array<std::size_t, kActionCount> candidates{};
  std::size_t candidate_count = 0;
  for (std::size_t i = 0; i < scores.size(); ++i) {
    if (scores[i] > 0.0f && (best - scores[i]) <= tuning_.tie_epsilon) {
      candidates[candidate_count] = i;
      ++candidate_count;
    }
  }

  std::size_t chosen = best_index;
  if (candidate_count > 1) {
    const int pick = rng_.range(0, static_cast<int>(candidate_count) - 1);
    chosen = candidates[static_cast<std::size_t>(pick)];
  }

  decision.action = static_cast<ActionKind>(chosen);
  decision.utility = scores[chosen];

  if (decision.action == ActionKind::Work && work_allowed) {
    decision.has_job = true;
    decision.job_kind = work.kind;
    decision.job = work.id;
    decision.target = work.target;
  } else if (decision.action == ActionKind::Haul && haul_allowed) {
    decision.has_job = true;
    decision.job_kind = haul.kind;
    decision.job = haul.id;
    decision.target = haul.target;
  }

  return decision;
}

std::uint32_t UtilityAI::decision_phase(std::uint32_t resident_index) noexcept {
  return resident_index % kDecisionIntervalTicks;
}

bool UtilityAI::decision_due(std::uint32_t resident_index, Tick now) noexcept {
  const Tick phase = static_cast<Tick>(decision_phase(resident_index));
  return (now % static_cast<Tick>(kDecisionIntervalTicks)) == phase;
}

PathSearch UtilityAI::plan_path(PathService& service, World& world, EntityId self, Vec3i from,
                                Vec3i to, Tick now, std::uint8_t priority,
                                std::uint32_t deadline_ticks) {
  PathRequest request;
  request.from = from;
  request.to = to;
  request.agent = static_cast<std::uint32_t>(self);
  request.priority = priority;
  const Tick deadline = now + static_cast<Tick>(deadline_ticks);
  request.deadline_tick =
      deadline > 0xFFFFFFFFull ? 0xFFFFFFFFu : static_cast<std::uint32_t>(deadline);
  request.budget_nodes = 0;
  return service.create(world, request);
}

} // namespace nd
