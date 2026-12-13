#pragma once

// ---------------------------------------------------------------------------
// src/sim/ai/utility_ai.hpp — utility AI жителя (M5-AI-01).
//
// Зона: src/sim/ai/** (AGENTS.md §2). Контракты: include/contracts/sim.hpp
// (Needs/Mood/Personality/JobBoard/JobKind), include/contracts/core.hpp
// (Rng/Tick/EntityId), include/contracts/world.hpp (Vec3i/World/PathSearch).
//
// Задача: раз в 0.5 Гц (40 базовых тиков при 20 Гц) выбрать действие
// eat/drink/sleep/work/haul/social/idle по потребностям, mood/stress, навыкам
// и личности; взять лучшую открытую работу с JobBoard; по запросу построить
// путь через PathService. Решения сдвинуты по фазе: житель i думает на тиках,
// где (now % 40) == (i % 40), поэтому 1000 жителей дают 25 решений на тик, а
// не 1000 (docs/PERFORMANCE.md §8).
//
// Формулы score (все значения clamp 0..1; d(n) = (100 - need_value(n))/100,
// stress = mood.stress/100, mood01 = (mood.mood + 100)/200):
//
//   need(weight, d) = weight * d^2 * (d >= critical_deficit ? critical_boost : 1)
//   need_mult       = 1 + need_stress_boost * stress
//
//   Eat     = food_available  ? need(eat,   d(Hunger)) * need_mult : 0
//   Drink   = drink_available ? need(drink, d(Thirst)) * need_mult : 0
//   Sleep   = can_sleep       ? need(sleep, d(Sleep))  * need_mult
//                               * schedule(Sleep, block) : 0
//   Social  = max(need(social, d(Social))),
//                 0.5 * need(social, d(Fun)))
//             * need_mult
//             * (0.75 + 0.5 * facet01(cheerfulness))
//             * schedule(Social, block)
//             * (relations && degree(id) == 0 ? 0.25 : 1)
//   Idle    = idle * (idle_base + 0.5*d(Fun)^2 + 0.3*d(Comfort)^2
//                              + 0.2*d(Hygiene)^2)
//             * schedule(Idle, block)
//             + stress_rest_boost * stress^2 * (1 - urgent)
//   Work    = work * (work_mood_floor + (1 - work_mood_floor) * mood01)
//             * (1 - work_stress_penalty * stress)
//             * (0.75 + 0.5 * facet01(discipline))
//             * (1 + work_skill_bonus * skill01(best_work.kind))
//             * job_factor(best_work.priority)
//             * schedule(Work, block)
//   Haul    = haul * (те же mood/stress/personality/навык(Haul)/job/schedule)
//
// urgent = max(d(Hunger), d(Thirst), d(Sleep)) — насколько житель неотложно
// голоден/хочет пить/спать. Стресс добавляет к Idle канал восстановления
// (stress_rest_boost), но только пока нет неотложной потребности: сначала
// еда/вода/сон, потом отдых от стресса. Это и есть «стресс/срыв меняет
// приоритет действий»: при высоком стрессе удовлетворённый житель бросает
// работу и отдыхает, а не работает до срыва (docs/SPEC.md §6.3–6.4,
// «отказ от работы»).
//
// job_factor(p) = 1 + 0.25 * (5 - clamp(p,1,5)) / 4 (priority 1 -> 1.25, 5 -> 1.0).
// Работа учитывается, только если job.priority <= schedule.work_priority().
// Если открытых работ нет, Work/Haul равны 0, и AI уходит в Social/Idle
// (автозамена расписания, docs/SPEC.md §7.3).
//
// schedule(Action, block) — множители из UtilityTuning: сон ночью, работа в
// рабочие часы, отдых в Rest, тревога (Alarm) подавляет сон и усиливает работу.
//
// RNG: один Rng на объект UtilityAI, состояние — в объекте (без глобальных
// переменных). RNG используется для jitter (по умолчанию 0) и для
// детерминированного выбора среди near-tie действий (|best - score| <=
// tie_epsilon). Одинаковый seed => одинаковая последовательность решений.
//
// JobBoard индексируется снимком JobSnapshot: query(JobKind::Count) один раз
// на refresh_jobs (обычно раз в 40 тиков), а не в цикле по жителям. Снимок
// сбрасывается при каждой перезагрузке задач; это и есть «индексы работ» из
// docs/PERFORMANCE.md §3.
// ---------------------------------------------------------------------------

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "ai_types.hpp"
#include "contracts/core.hpp"
#include "contracts/sim.hpp"
#include "schedule.hpp"

namespace nd {

class RelationshipGraph;

class PathService;

// Вход одного решения. Все указатели заимствованные и валидны только на
// время вызова; поля допускают nullptr (нейтральное значение).
struct ResidentView {
  EntityId id = kNoEntity;
  const Needs* needs = nullptr;
  const Mood* mood = nullptr;
  const Personality* personality = nullptr;
  const Skills* skills = nullptr;

  // Внешние условия: есть ли еда/вода и можно ли спать. По умолчанию всё
  // доступно; системы мира могут выставлять false, если запасов нет.
  bool food_available = true;
  bool drink_available = true;
  bool can_sleep = true;
};

// Снимок открытых работ по видам. query() доски уже сортирует по
// (priority, id), поэтому первый встреченный job каждого вида — лучший.
struct JobSnapshot {
  struct Slot {
    std::uint32_t count = 0;   // сколько открытых работ этого вида
    JobId id = 0;              // лучшая работа (минимальный priority)
    std::uint8_t priority = 0; // 1 (высший) .. 5 (низший); 0 = нет работы
    Vec3i target{};
  };

  std::array<Slot, static_cast<std::size_t>(JobKind::Count)> slots{};
  Tick refreshed_tick = 0;
  std::uint16_t filter = 0;
  JobRegion region{};
  bool valid = false;

  const Slot& slot(JobKind kind) const noexcept;
};

struct JobChoice {
  bool found = false;
  JobKind kind = JobKind::Dig;
  JobId id = 0;
  std::uint8_t priority = 0;
  Vec3i target{};
};

// Результат решения. scores содержит все семь score (после jitter), чтобы
// тесты и отладка видели, почему действие выбрано.
struct Decision {
  ActionKind action = ActionKind::Idle;
  ScheduleBlock block = ScheduleBlock::Rest;
  bool has_job = false;
  JobKind job_kind = JobKind::Dig;
  JobId job = 0;
  Vec3i target{};
  float utility = 0.0f;
  std::array<float, kActionCount> scores{};
};

// Веса и множители. Значения подобраны так, чтобы (а) критическая потребность
// перекрывала расписание, (б) при полных потребностях и открытой работе
// выбиралась работа, (в) без работы оставался Idle/Social.
struct UtilityTuning {
  // Базовые веса действий.
  float eat = 2.2f;
  float drink = 2.5f;
  float sleep = 3.0f;
  float work = 1.0f;
  float haul = 0.9f;
  float social = 1.6f;
  float idle = 1.0f;
  float idle_base = 0.3f;

  // Потребности и стресс.
  float need_stress_boost = 0.5f;    // need-действия при стрессе
  float work_stress_penalty = 0.35f; // работа при стрессе
  float stress_rest_boost = 1.6f;    // канал отдыха от стресса (Idle) при stress^2
  float work_mood_floor = 0.6f;      // вклад mood в работу
  float work_skill_bonus = 0.3f;     // вклад навыка в работу
  float critical_deficit = 0.7f;     // порог «критической» потребности
  float critical_boost = 1.5f;       // множитель критической потребности

  // Множители расписания.
  float sleep_block_sleep = 2.5f;
  float sleep_block_work = 0.15f;
  float sleep_block_social_idle = 1.0f;
  float work_block_work = 1.6f;
  float work_block_sleep = 0.5f;
  float work_block_social_idle = 0.6f;
  float rest_block_work = 0.15f;
  float rest_block_sleep = 0.8f;
  float rest_block_social_idle = 2.5f;
  float alarm_block_work = 2.5f;
  float alarm_block_sleep = 0.1f;
  float alarm_block_social_idle = 0.3f;

  // Автозамена и RNG.
  float fallback_bonus = 0.1f; // бонус fallback-действию, когда работы нет
  float jitter = 0.0f;         // 0 = формула точная; RNG только для near-tie
  float tie_epsilon = 1e-4f;
};

// Utility AI одного поселения. Объект хранит настройки, RNG и снимок работ;
// состояние жителя приходит параметром. Один объект — один поток (не
// thread-safe, как и все системы планировщика).
class UtilityAI {
public:
  // 20 Гц / 0.5 Гц = 40 тиков между решениями.
  static constexpr std::uint32_t kDecisionIntervalTicks = kBaseTickHz * 2u;
  static constexpr std::uint64_t kDefaultSeed = 0x4E454F4E2D414931ull; // "NEON-AI1"

  UtilityAI() noexcept;
  explicit UtilityAI(UtilityTuning tuning) noexcept;
  UtilityAI(std::uint64_t seed, UtilityTuning tuning = {}) noexcept;

  const UtilityTuning& tuning() const noexcept {
    return tuning_;
  }
  void set_tuning(UtilityTuning tuning) noexcept {
    tuning_ = tuning;
  }

  Rng& rng() noexcept {
    return rng_;
  }
  const Rng& rng() const noexcept {
    return rng_;
  }
  void set_seed(std::uint64_t seed) noexcept;

  // Обновляет снимок открытых работ. Вызывайте не чаще раза в
  // kDecisionIntervalTicks (обычно на границе окна решений).
  void refresh_jobs(const JobBoard& board, JobRegion region, std::uint16_t filter, Tick now);

  const JobSnapshot& jobs() const noexcept {
    return snapshot_;
  }

  // Оценивает жителя. Перегрузка без relations эквивалентна nullptr.
  Decision decide(const ResidentView& view, const Schedule& schedule, Tick now) noexcept;
  Decision decide(const ResidentView& view, const Schedule& schedule,
                  const RelationshipGraph* relations, Tick now) noexcept;

  // Фаза решения: житель i думает, когда (now % 40) == (i % 40).
  static std::uint32_t decision_phase(std::uint32_t resident_index) noexcept;
  static bool decision_due(std::uint32_t resident_index, Tick now) noexcept;

  // Запрос пути к выбранной цели. Возвращает move-only PathSearch: вызывающий
  // владеет им и продвигает step(); деструктор снимает запись из
  // PathService. priority 0 — высший (contracts/world.hpp).
  static PathSearch plan_path(PathService& service, World& world, EntityId self, Vec3i from,
                              Vec3i to, Tick now, std::uint8_t priority = 3,
                              std::uint32_t deadline_ticks = 40);

private:
  UtilityTuning tuning_{};
  Rng rng_{};
  JobSnapshot snapshot_{};
  std::vector<JobId> scratch_{};
};

// Лучшая работа среди всех видов, кроме Haul; при равном priority выигрывает
// вид с меньшим номером (детерминированно). Haul ищется отдельно, чтобы
// действие Haul можно было оценить своим весом и навыком.
JobChoice best_work(const JobSnapshot& snapshot) noexcept;
JobChoice best_haul(const JobSnapshot& snapshot) noexcept;

} // namespace nd
