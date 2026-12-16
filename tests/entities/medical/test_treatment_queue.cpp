// tests/entities/medical/test_treatment_queue.cpp — тесты задачи M30-MED-02.
//
// Зона: tests/entities/medical/** (AGENTS.md §2).
//
// Что проверяем:
//   * порядок триажа Immediate > Delayed > Expectant, FIFO внутри приоритета;
//   * дубль пациента отклоняется, после cancel() повторный enqueue разрешён;
//   * progress убывает, уход не применяется до завершения и применяется ровно
//     в момент завершения;
//   * навык врача 0..1 сокращает фактическое время лечения в границах x2..x1;
//   * cancel() и исчезнувшая рана освобождают слот;
//   * все CareKind (bandage/pressure_dressing/tourniquet/antiseptic) реально
//     применяются через MedicalSystem;
//   * 1000 раненых сливаются одним тиком < 1 мс в Debug.
//
// Тела строятся напрямую из контрактных BodyPart: модуль медицины не включает
// src/entities/body/** (AGENTS.md §2).

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <limits>
#include <span>
#include <vector>

#include "contracts/core.hpp"
#include "contracts/data.hpp"
#include "contracts/entities.hpp"
#include "treatment_queue.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

using nd::medical::CareKind;
using nd::medical::TreatmentQueue;
using nd::medical::TriagePriority;

nd::BodyPart make_part(nd::BodyPartId id, nd::BodyPartId parent, float size) {
  nd::BodyPart part;
  part.id = id;
  part.parent = parent;
  part.size = size;
  part.tissue_count = 2;
  part.tissues[0].thickness_m = 0.002f;
  part.tissues[1].thickness_m = 0.02f;
  part.tissues[0].integrity = 1.0f;
  part.tissues[1].integrity = 1.0f;
  return part;
}

// Простое тело: торс (часть 1) и конечность (часть 4).
nd::Body make_body() {
  nd::Body body;
  body.plan = 1;
  body.parts.push_back(make_part(1, 0, 0.45f));
  body.parts.push_back(make_part(4, 1, 0.07f));
  return body;
}

nd::Wound make_wound(float bleeding, float infection = 0.0f) {
  nd::Wound wound;
  wound.type = nd::WoundType::Cut;
  wound.part = 1;
  wound.depth = 0.01f;
  wound.size = 0.005f;
  wound.bleeding = bleeding;
  wound.infection = infection;
  wound.pain = 0.4f;
  wound.created_tick = 1;
  wound.tissue_layer = 0;
  wound.nerve_damage = 0.1f;
  return wound;
}

nd::Health wounded(float bleeding, float infection = 0.0f) {
  nd::Health health;
  health.wounds.push_back(make_wound(bleeding, infection));
  return health;
}

nd::EntityId entity(std::uint32_t value) {
  return static_cast<nd::EntityId>(value);
}

// Крутит очередь до завершения задачи пациента, возвращает число тиков.
int drain(TreatmentQueue& queue, nd::EntityId patient, float dt = 0.5f, float skill = 1.0f) {
  int steps = 0;
  while (queue.active(patient) && steps < 100000) {
    queue.tick(dt, skill);
    ++steps;
  }
  return steps;
}

} // namespace

TEST_CASE("treatment queue: triage order and FIFO", "[entities][medical]") {
  nd::Body body = make_body();
  TreatmentQueue queue;

  nd::Health expectant = wounded(0.01f);
  nd::Health delayed_first = wounded(0.01f);
  nd::Health delayed_second = wounded(0.01f);
  nd::Health immediate = wounded(0.01f);

  const nd::EntityId e = entity(1);
  const nd::EntityId d1 = entity(2);
  const nd::EntityId d2 = entity(3);
  const nd::EntityId i = entity(4);

  REQUIRE(queue.enqueue(e, &body, &expectant, TriagePriority::Expectant, CareKind::Bandage, 0, 10));
  REQUIRE(
      queue.enqueue(d1, &body, &delayed_first, TriagePriority::Delayed, CareKind::Bandage, 0, 11));
  REQUIRE(
      queue.enqueue(d2, &body, &delayed_second, TriagePriority::Delayed, CareKind::Bandage, 0, 12));
  REQUIRE(queue.enqueue(i, &body, &immediate, TriagePriority::Immediate, CareKind::Bandage, 0, 13));
  REQUIRE(queue.size() == 4);

  REQUIRE(queue.peek() != nullptr);
  CHECK(queue.peek()->patient == i);
  CHECK(queue.peek()->priority == TriagePriority::Immediate);

  drain(queue, i);
  CHECK_FALSE(queue.active(i));
  REQUIRE(queue.peek() != nullptr);
  CHECK(queue.peek()->patient == d1);
  CHECK(queue.peek()->priority == TriagePriority::Delayed);

  drain(queue, d1);
  CHECK_FALSE(queue.active(d1));
  REQUIRE(queue.peek() != nullptr);
  CHECK(queue.peek()->patient == d2);

  drain(queue, d2);
  CHECK_FALSE(queue.active(d2));
  REQUIRE(queue.peek() != nullptr);
  CHECK(queue.peek()->patient == e);
  CHECK(queue.peek()->priority == TriagePriority::Expectant);

  drain(queue, e);
  CHECK_FALSE(queue.active(e));
  CHECK(queue.size() == 0);
  CHECK(queue.peek() == nullptr);

  CHECK(TreatmentQueue::priority_rank(TriagePriority::Immediate) >
        TreatmentQueue::priority_rank(TriagePriority::Delayed));
  CHECK(TreatmentQueue::priority_rank(TriagePriority::Delayed) >
        TreatmentQueue::priority_rank(TriagePriority::Expectant));
}

TEST_CASE("treatment queue: duplicate patient is rejected", "[entities][medical]") {
  nd::Body body = make_body();
  TreatmentQueue queue;
  nd::Health health = wounded(0.01f);
  const nd::EntityId p = entity(7);

  REQUIRE(queue.enqueue(p, &body, &health, TriagePriority::Delayed, CareKind::Bandage, 0));
  CHECK(queue.size() == 1);
  CHECK_FALSE(queue.enqueue(p, &body, &health, TriagePriority::Immediate, CareKind::Antiseptic, 0));
  CHECK(queue.size() == 1);

  CHECK(queue.cancel(p));
  CHECK_FALSE(queue.active(p));
  CHECK(queue.size() == 0);
  CHECK_FALSE(queue.cancel(p));

  // После отмены пациент снова принимается.
  REQUIRE(queue.enqueue(p, &body, &health, TriagePriority::Delayed, CareKind::Bandage, 0));
  CHECK(queue.size() == 1);

  // Некорректные аргументы не создают задачу.
  CHECK_FALSE(
      queue.enqueue(entity(8), &body, &health, TriagePriority::Delayed, CareKind::Bandage, 5));
  CHECK_FALSE(
      queue.enqueue(nd::kNoEntity, &body, &health, TriagePriority::Delayed, CareKind::Bandage, 0));
  CHECK_FALSE(
      queue.enqueue(entity(9), nullptr, &health, TriagePriority::Delayed, CareKind::Bandage, 0));
  CHECK_FALSE(
      queue.enqueue(entity(9), &body, nullptr, TriagePriority::Delayed, CareKind::Bandage, 0));
}

TEST_CASE("treatment queue: progress advances before care is applied", "[entities][medical]") {
  nd::Body body = make_body();
  TreatmentQueue queue;
  nd::Health health = wounded(0.01f);
  const nd::EntityId p = entity(7);

  REQUIRE(queue.enqueue(p, &body, &health, TriagePriority::Delayed, CareKind::Bandage, 0, 42));
  REQUIRE(queue.peek() != nullptr);
  CHECK(queue.peek()->patient == p);
  CHECK(queue.peek()->queued == 42);
  CHECK(queue.peek()->wound == 0);
  CHECK(queue.peek()->care == CareKind::Bandage);
  CHECK(queue.peek()->body == &body);
  CHECK(queue.peek()->health == &health);

  const float duration = queue.peek()->duration;
  CHECK(duration > 0.0f);
  CHECK(queue.peek()->progress == duration);
  const float bleeding_before = health.wounds[0].bleeding;

  // Половина времени прошла: задача ещё активна, уход не применён.
  queue.tick(duration * 0.5f, 1.0f);
  CHECK(queue.active(p));
  REQUIRE(queue.peek() != nullptr);
  CHECK(queue.peek()->progress < duration);
  CHECK(queue.peek()->progress > 0.0f);
  CHECK(health.wounds[0].bleeding == bleeding_before);

  // Завершение применяет бинт и освобождает очередь.
  drain(queue, p);
  CHECK_FALSE(queue.active(p));
  CHECK(queue.size() == 0);
  CHECK(health.wounds[0].bleeding < bleeding_before);
}

TEST_CASE("treatment queue: completion applies each CareKind", "[entities][medical]") {
  nd::Body body = make_body();
  const nd::EntityId p = entity(1);

  {
    TreatmentQueue queue;
    nd::Health health = wounded(0.02f);
    const float before = health.wounds[0].bleeding;
    REQUIRE(queue.enqueue(p, &body, &health, TriagePriority::Delayed, CareKind::Bandage, 0));
    drain(queue, p);
    CHECK(health.wounds[0].bleeding < before);
    CHECK(health.wounds[0].bleeding > 0.0f);
  }

  {
    TreatmentQueue queue;
    nd::Health health = wounded(0.02f);
    REQUIRE(
        queue.enqueue(p, &body, &health, TriagePriority::Delayed, CareKind::PressureDressing, 0));
    drain(queue, p);
    CHECK(health.wounds[0].bleeding < 0.02f);
  }

  {
    TreatmentQueue queue;
    nd::Health health = wounded(0.02f);
    const float pain_before = health.wounds[0].pain;
    REQUIRE(queue.enqueue(p, &body, &health, TriagePriority::Delayed, CareKind::Tourniquet, 0));
    drain(queue, p);
    CHECK(health.wounds[0].bleeding == 0.0f);
    CHECK(health.wounds[0].pain > pain_before);
  }

  {
    TreatmentQueue queue;
    nd::Health health = wounded(0.0f, 0.2f);
    REQUIRE(queue.enqueue(p, &body, &health, TriagePriority::Delayed, CareKind::Antiseptic, 0));
    drain(queue, p);
    CHECK(health.wounds[0].infection < 0.2f);
  }

  {
    TreatmentQueue queue;
    nd::Health health;
    nd::Wound deep = make_wound(0.0f, 0.3f);
    deep.depth = 0.3f;
    deep.size = 0.01f;
    deep.tissue_layer = 0;
    health.wounds.push_back(deep);
    REQUIRE(queue.enqueue(p, &body, &health, TriagePriority::Delayed, CareKind::Debride, 0));
    drain(queue, p);
    CHECK(health.wounds[0].infection < 0.3f);
    CHECK(health.wounds[0].depth < 0.3f);
  }

  {
    TreatmentQueue queue;
    nd::Health health = wounded(0.0f);
    health.wounds[0].part = 4;
    // Ампутация пишет в created_tick тик завершения (now), а не тик
    // постановки в очередь (task.queued = 42).
    REQUIRE(queue.enqueue(p, &body, &health, TriagePriority::Delayed, CareKind::Amputation, 0, 42));
    REQUIRE(queue.peek() != nullptr);
    CHECK(queue.peek()->queued == 42);
    drain(queue, p);
    // Отдельный вызов с явным now проверяет именно завершение операции.
    TreatmentQueue timed;
    nd::Health timed_health = wounded(0.0f);
    timed_health.wounds[0].part = 4;
    REQUIRE(timed.enqueue(p, &body, &timed_health, TriagePriority::Delayed, CareKind::Amputation, 0,
                          42));
    REQUIRE(timed.tick(100.0f, 1.0f, 77));
    REQUIRE(timed_health.wounds.size() == 2);
    CHECK(timed_health.wounds[1].created_tick == 77);
    CHECK(timed_health.wounds[1].created_tick != 42);

    REQUIRE(health.wounds.size() == 2);
    CHECK(health.wounds[1].severed);
    CHECK(health.wounds[1].part == 4);
  }
}

TEST_CASE("treatment queue: care suggestions follow wound state", "[entities][medical]") {
  nd::Body body = make_body();
  TreatmentQueue queue;

  const nd::Wound bleeding = make_wound(0.01f);
  CHECK(queue.suggest_care(bleeding) == CareKind::Bandage);

  nd::Wound arterial = bleeding;
  arterial.arterial = true;
  CHECK(queue.suggest_care(arterial) == CareKind::PressureDressing);

  const nd::Wound infected = make_wound(0.0f, 0.2f);
  CHECK(queue.suggest_care(infected) == CareKind::Antiseptic);

  nd::Wound clean = make_wound(0.0f);
  clean.pain = 0.0f;
  CHECK(queue.suggest_care(clean) == CareKind::Bandage);

  nd::Wound stump = make_wound(0.0f, 0.1f);
  stump.severed = true;
  CHECK(queue.suggest_care(stump) == CareKind::Antiseptic);

  // Без Body шрам не виден: очередь предлагает только уход по видимым полям.
  nd::Wound deep = make_wound(0.0f);
  deep.depth = 0.3f;
  deep.size = 0.01f;
  deep.tissue_layer = 0;
  CHECK(queue.suggest_care(deep) == CareKind::Bandage);
  CHECK(queue.suggest_care(body, deep) == CareKind::Debride);
}

TEST_CASE("treatment queue: enqueue_best picks the urgent wound", "[entities][medical]") {
  nd::Body body = make_body();
  TreatmentQueue queue;
  const nd::EntityId p = entity(5);

  nd::Health health;
  nd::Wound light = make_wound(1.0e-4f);
  light.pain = 0.1f;
  nd::Wound arterial = make_wound(0.005f);
  arterial.part = 4;
  arterial.arterial = true;
  health.wounds.push_back(light);
  health.wounds.push_back(arterial);

  REQUIRE(queue.enqueue_best(p, &body, &health, 9));
  REQUIRE(queue.peek() != nullptr);
  CHECK(queue.peek()->patient == p);
  CHECK(queue.peek()->wound == 1);
  CHECK(queue.peek()->care == CareKind::PressureDressing);
  CHECK(queue.peek()->priority == TriagePriority::Immediate);
  CHECK(queue.peek()->queued == 9);

  // Повторный enqueue_best для активного пациента отклоняется.
  CHECK_FALSE(queue.enqueue_best(p, &body, &health));
  CHECK(queue.cancel(p));

  // Чистой поверхностной ране уход не нужен.
  nd::Health clean;
  nd::Wound surface = make_wound(0.0f);
  surface.pain = 0.0f;
  clean.wounds.push_back(surface);
  CHECK_FALSE(queue.enqueue_best(entity(6), &body, &clean));

  // Чистая глубокая рана: без крови и инфекции, но грозит шрамом.
  nd::Health scarred;
  nd::Wound deep = make_wound(0.0f);
  deep.depth = 0.3f;
  deep.size = 0.01f;
  deep.tissue_layer = 0;
  deep.pain = 0.0f;
  scarred.wounds.push_back(deep);
  CHECK(queue.enqueue_best(entity(7), &body, &scarred));
  REQUIRE(queue.peek() != nullptr);
  CHECK(queue.peek()->care == CareKind::Debride);
  CHECK(queue.peek()->priority == TriagePriority::Minimal);
}

TEST_CASE("treatment queue: reprioritize follows triage changes", "[entities][medical]") {
  nd::Body body = make_body();
  TreatmentQueue queue;
  nd::Health health = wounded(0.001f); // Delayed: медленная утечка
  const nd::EntityId p = entity(8);

  REQUIRE(queue.enqueue(p, &body, &health, TriagePriority::Delayed, CareKind::Bandage, 0));
  CHECK(queue.reprioritize() == 0);
  REQUIRE(queue.peek() != nullptr);
  CHECK(queue.peek()->priority == TriagePriority::Delayed);

  health.blood = 0.7f; // ниже triage_immediate_blood
  CHECK(queue.reprioritize() == 1);
  REQUIRE(queue.peek() != nullptr);
  CHECK(queue.peek()->priority == TriagePriority::Immediate);

  health.blood = 1.0f;
  health.wounds[0].bleeding = 0.0f;
  health.wounds[0].pain = 0.1f;
  CHECK(queue.reprioritize() == 1);
  REQUIRE(queue.peek() != nullptr);
  CHECK(queue.peek()->priority == TriagePriority::Minimal);
  CHECK(queue.active(p));
  CHECK(queue.size() == 1);
}

TEST_CASE("treatment queue: doctor skill shortens treatment", "[entities][medical]") {
  const nd::Wound wound = make_wound(0.01f);
  const float base = TreatmentQueue::base_duration(CareKind::Bandage, wound);
  CHECK(base > 0.0f);
  CHECK(TreatmentQueue::duration_for(CareKind::Bandage, wound, 1.0f) == base);
  CHECK(TreatmentQueue::duration_for(CareKind::Bandage, wound, 0.0f) == 2.0f * base);

  // Границы навыка: <= 0 (и NaN) -> x2, >= 1 -> x1, линейно между.
  CHECK(TreatmentQueue::skill_multiplier(-5.0f) == 2.0f);
  CHECK(TreatmentQueue::skill_multiplier(0.0f) == 2.0f);
  CHECK(TreatmentQueue::skill_multiplier(0.5f) == 1.5f);
  CHECK(TreatmentQueue::skill_multiplier(1.0f) == 1.0f);
  CHECK(TreatmentQueue::skill_multiplier(5.0f) == 1.0f);

  // Длительность зависит от ухода и раны.
  CHECK(TreatmentQueue::base_duration(CareKind::PressureDressing, wound) >
        TreatmentQueue::base_duration(CareKind::Bandage, wound));
  const nd::Wound heavy = make_wound(0.02f);
  CHECK(TreatmentQueue::base_duration(CareKind::Bandage, heavy) >
        TreatmentQueue::base_duration(CareKind::Bandage, wound));

  // duration в задаче зависит от навыка: первый tick() при skill 0 удваивает её.
  {
    nd::Body skill_body = make_body();
    nd::Health skill_health = wounded(0.01f);
    TreatmentQueue skill_queue;
    const nd::EntityId p = entity(3);
    REQUIRE(skill_queue.enqueue(p, &skill_body, &skill_health, TriagePriority::Delayed,
                                CareKind::Bandage, 0));
    REQUIRE(skill_queue.peek() != nullptr);
    const float base_duration = skill_queue.peek()->duration;
    skill_queue.tick(0.1f, 0.0f);
    REQUIRE(skill_queue.peek() != nullptr);
    CHECK(skill_queue.peek()->duration == 2.0f * base_duration);
    CHECK(skill_queue.peek()->progress < skill_queue.peek()->duration);
  }

  nd::Body body = make_body();
  nd::Health fast = wounded(0.01f);
  nd::Health slow = wounded(0.01f);
  TreatmentQueue fast_queue;
  TreatmentQueue slow_queue;
  const nd::EntityId f = entity(1);
  const nd::EntityId s = entity(2);
  REQUIRE(fast_queue.enqueue(f, &body, &fast, TriagePriority::Delayed, CareKind::Bandage, 0));
  REQUIRE(slow_queue.enqueue(s, &body, &slow, TriagePriority::Delayed, CareKind::Bandage, 0));

  const int fast_steps = drain(fast_queue, f, 0.25f, 1.0f);
  const int slow_steps = drain(slow_queue, s, 0.25f, 0.0f);
  CHECK(fast_steps > 0);
  CHECK(slow_steps > fast_steps);
  // skill 0 -> x2 времени; допускаем один тик на округление step/dt.
  CHECK(slow_steps >= 2 * fast_steps - 1);
  CHECK(slow_steps <= 2 * fast_steps + 1);
}

TEST_CASE("treatment queue: duration_for scales with doctor skill", "[entities][medical]") {
  const nd::Wound wound = make_wound(0.01f);
  // base(Bandage, bleeding 0.01) = 4 * (0.5 + 2 * 0.5) = 6 с.
  // skill 0.6 -> множитель 1.4 -> 8.4 с; skill 0/1 -> 12.0/6.0 с.
  CHECK(std::fabs(TreatmentQueue::duration_for(CareKind::Bandage, wound, 0.6f) - 8.4f) < 1.0e-4f);
  CHECK(std::fabs(TreatmentQueue::duration_for(CareKind::Bandage, wound, 0.0f) - 12.0f) < 1.0e-4f);
  CHECK(std::fabs(TreatmentQueue::duration_for(CareKind::Bandage, wound, 1.0f) - 6.0f) < 1.0e-4f);
  // NaN-навык трактуется как отсутствие навыка: x2.
  CHECK(TreatmentQueue::skill_multiplier(std::numeric_limits<float>::quiet_NaN()) == 2.0f);
  CHECK(std::fabs(TreatmentQueue::duration_for(CareKind::Bandage, wound,
                                               std::numeric_limits<float>::quiet_NaN()) -
                  12.0f) < 1.0e-4f);

  // Смена навыка сохраняет долю прогресса: 25% работы за 1.5 с при skill 1
  // (duration 6.0), затем 0.5 с при skill 0.6 (duration 8.4) оставляют
  // 0.75 * 8.4 - 0.5 = 5.8 с.
  nd::Body body = make_body();
  nd::Health health = wounded(0.01f);
  TreatmentQueue queue;
  const nd::EntityId p = entity(31);
  REQUIRE(queue.enqueue(p, &body, &health, TriagePriority::Delayed, CareKind::Bandage, 0));
  queue.tick(1.5f, 1.0f);
  REQUIRE(queue.peek() != nullptr);
  CHECK(std::fabs(queue.peek()->duration - 6.0f) < 1.0e-4f);
  CHECK(std::fabs(queue.peek()->progress - 4.5f) < 1.0e-4f);

  queue.tick(0.5f, 0.6f);
  REQUIRE(queue.peek() != nullptr);
  CHECK(std::fabs(queue.peek()->duration - 8.4f) < 1.0e-4f);
  CHECK(std::fabs(queue.peek()->progress - 5.8f) < 1.0e-4f);
  CHECK(std::fabs(queue.peek()->progress / queue.peek()->duration - 5.8f / 8.4f) < 1.0e-4f);
}

TEST_CASE("treatment queue: restore resumes saved progress", "[entities][medical]") {
  nd::Body body = make_body();
  nd::Health continuous_health = wounded(0.01f);
  nd::Health restored_health = continuous_health;
  const nd::EntityId p = entity(11);
  constexpr float kDt = 1.0f / static_cast<float>(nd::kBaseTickHz);
  constexpr float kSkill = 0.6f;

  TreatmentQueue continuous;
  REQUIRE(continuous.enqueue(p, &body, &continuous_health, TriagePriority::Delayed,
                             CareKind::Bandage, 0, 5));
  for (int i = 0; i < 50; ++i) {
    continuous.tick(kDt, kSkill);
  }
  REQUIRE(continuous.active(p));
  REQUIRE(continuous.peek() != nullptr);
  const float saved_remaining = continuous.peek()->progress;
  REQUIRE(saved_remaining > 0.0f);

  TreatmentQueue restored;
  nd::medical::TreatmentSaveEntry entry;
  entry.patient = p;
  entry.body = &body;
  entry.health = &restored_health;
  entry.care = CareKind::Bandage;
  entry.priority = TriagePriority::Delayed;
  entry.wound = 0;
  entry.remaining_s = saved_remaining;
  entry.queued = 5;
  REQUIRE(restored.restore(entry, kSkill));
  REQUIRE(restored.peek() != nullptr);
  CHECK(restored.peek()->patient == p);
  CHECK(restored.peek()->care == CareKind::Bandage);
  CHECK(restored.peek()->priority == TriagePriority::Delayed);
  CHECK(restored.peek()->wound == 0);
  CHECK(restored.peek()->queued == 5);
  CHECK(std::fabs(restored.peek()->progress - saved_remaining) < 1.0e-5f);
  CHECK(std::fabs(restored.peek()->duration -
                  TreatmentQueue::duration_for(CareKind::Bandage, restored_health.wounds[0],
                                               kSkill)) < 1.0e-5f);

  // 100 тиков после восстановления: прогресс совпадает с непрерывным
  // прогоном ±1 тик (задача ещё активна: осталось ~5.9 с из 8.4 с).
  for (int i = 0; i < 100; ++i) {
    const bool continuous_done = continuous.tick(kDt, kSkill);
    const bool restored_done = restored.tick(kDt, kSkill);
    CHECK(continuous_done == restored_done);
  }
  CHECK(continuous.active(p) == restored.active(p));
  REQUIRE(continuous.active(p));
  REQUIRE(continuous.peek() != nullptr);
  REQUIRE(restored.peek() != nullptr);
  CHECK(std::fabs(continuous.peek()->progress - restored.peek()->progress) <= kDt + 1.0e-4f);
  CHECK(std::fabs(continuous_health.wounds[0].bleeding - restored_health.wounds[0].bleeding) <
        1.0e-6f);

  // Дальнейшее завершение занимает одинаковое число тиков (±1).
  int continuous_steps = 0;
  int restored_steps = 0;
  while (continuous.active(p) && continuous_steps < 1000) {
    continuous.tick(kDt, kSkill);
    ++continuous_steps;
  }
  while (restored.active(p) && restored_steps < 1000) {
    restored.tick(kDt, kSkill);
    ++restored_steps;
  }
  CHECK(continuous_steps > 0);
  CHECK(std::abs(continuous_steps - restored_steps) <= 1);
  CHECK(std::fabs(continuous_health.wounds[0].bleeding - restored_health.wounds[0].bleeding) <
        1.0e-6f);
}

TEST_CASE("treatment queue: restore rejects invalid entries", "[entities][medical]") {
  nd::Body body = make_body();
  nd::Health health = wounded(0.01f);
  const nd::EntityId p = entity(21);
  TreatmentQueue queue;

  auto valid = [&]() {
    nd::medical::TreatmentSaveEntry entry;
    entry.patient = p;
    entry.body = &body;
    entry.health = &health;
    entry.care = CareKind::Bandage;
    entry.priority = TriagePriority::Delayed;
    entry.wound = 0;
    entry.remaining_s = 3.0f;
    return entry;
  };

  // Пустая запись: patient == kNoEntity, body/health == nullptr.
  CHECK_FALSE(queue.restore(nd::medical::TreatmentSaveEntry{}, 1.0f));

  {
    auto entry = valid();
    entry.patient = nd::kNoEntity;
    CHECK_FALSE(queue.restore(entry, 1.0f));
  }
  {
    auto entry = valid();
    entry.body = nullptr;
    CHECK_FALSE(queue.restore(entry, 1.0f));
  }
  {
    auto entry = valid();
    entry.health = nullptr;
    CHECK_FALSE(queue.restore(entry, 1.0f));
  }
  {
    auto entry = valid();
    entry.wound = 1;
    CHECK_FALSE(queue.restore(entry, 1.0f));
  }
  {
    auto entry = valid();
    entry.care = static_cast<CareKind>(nd::medical::kCareKindCount);
    CHECK_FALSE(queue.restore(entry, 1.0f));
  }
  {
    auto entry = valid();
    entry.priority = static_cast<TriagePriority>(nd::medical::kTriagePriorityCount);
    CHECK_FALSE(queue.restore(entry, 1.0f));
  }
  {
    auto entry = valid();
    entry.remaining_s = -0.5f;
    CHECK_FALSE(queue.restore(entry, 1.0f));
  }
  {
    auto entry = valid();
    entry.remaining_s = std::numeric_limits<float>::quiet_NaN();
    CHECK_FALSE(queue.restore(entry, 1.0f));
  }
  {
    auto entry = valid();
    entry.remaining_s = nd::medical::kMaxRestoredRemainingS + 1.0f;
    CHECK_FALSE(queue.restore(entry, 1.0f));
  }
  {
    // remaining_s в шкале переданного навыка: больше полной длительности —
    // битый/чужешкальный sidecar, отклоняем.
    auto entry = valid();
    entry.remaining_s = 3000.0f;
    CHECK_FALSE(queue.restore(entry, 1.0f));
  }
  CHECK(queue.size() == 0);

  REQUIRE(queue.restore(valid(), 1.0f));
  CHECK(queue.size() == 1);
  // Повторный restore активного пациента отклоняется.
  CHECK_FALSE(queue.restore(valid(), 1.0f));
  CHECK(queue.size() == 1);

  // Пакет: одна невалидная запись отвергает весь пакет атомарно.
  TreatmentQueue batch;
  auto second = valid();
  second.patient = entity(22);
  auto third = valid();
  third.patient = entity(24);
  auto broken = valid();
  broken.patient = entity(23);
  broken.wound = 9;
  const std::array<nd::medical::TreatmentSaveEntry, 2> invalid_batch = {second, broken};
  CHECK_FALSE(batch.restore(std::span<const nd::medical::TreatmentSaveEntry>(invalid_batch), 1.0f));
  CHECK(batch.size() == 0);

  // Дубликат пациента внутри пакета.
  const std::array<nd::medical::TreatmentSaveEntry, 2> duplicate_batch = {second, second};
  CHECK_FALSE(
      batch.restore(std::span<const nd::medical::TreatmentSaveEntry>(duplicate_batch), 1.0f));
  CHECK(batch.size() == 0);

  const std::array<nd::medical::TreatmentSaveEntry, 2> good_batch = {second, third};
  REQUIRE(batch.restore(std::span<const nd::medical::TreatmentSaveEntry>(good_batch), 1.0f));
  CHECK(batch.size() == 2);
  CHECK(batch.active(entity(22)));
  CHECK(batch.active(entity(24)));
}

TEST_CASE("treatment queue: cancel and vanished data free the slot", "[entities][medical]") {
  nd::Body body = make_body();
  TreatmentQueue queue;
  nd::Health health = wounded(0.01f);
  const nd::EntityId p = entity(9);

  REQUIRE(queue.enqueue(p, &body, &health, TriagePriority::Delayed, CareKind::Bandage, 0));
  CHECK(queue.active(p));
  CHECK(queue.cancel(p));
  CHECK_FALSE(queue.active(p));
  CHECK(queue.size() == 0);
  CHECK_FALSE(queue.cancel(p));

  // Рана исчезла до завершения: уход не применяется, слот освобождается.
  nd::Health vanished = wounded(0.01f);
  REQUIRE(queue.enqueue(p, &body, &vanished, TriagePriority::Delayed, CareKind::Bandage, 0));
  vanished.wounds.clear();
  const int steps = drain(queue, p);
  CHECK(steps > 0);
  CHECK_FALSE(queue.active(p));
  CHECK(queue.size() == 0);
}

TEST_CASE("treatment queue: 1000 casualties drain within budget", "[entities][medical][perf]") {
  nd::Body body = make_body();
  constexpr std::size_t kCasualties = 1000;
  constexpr int kRuns = 3;
  const std::array<TriagePriority, 4> priorities = {
      TriagePriority::Immediate, TriagePriority::Delayed, TriagePriority::Minimal,
      TriagePriority::Expectant};

  std::array<double, kRuns> samples{};
  for (int run = 0; run < kRuns; ++run) {
    std::vector<nd::Health> healths(kCasualties);
    for (nd::Health& health : healths) {
      health.wounds.reserve(1);
      health.wounds.push_back(make_wound(0.01f));
    }

    TreatmentQueue queue;
    for (std::size_t i = 0; i < kCasualties; ++i) {
      const nd::EntityId p = entity(static_cast<std::uint32_t>(i + 1));
      const TriagePriority priority = priorities[i % priorities.size()];
      REQUIRE(queue.enqueue(p, &body, &healths[i], priority, CareKind::Bandage, 0,
                            static_cast<nd::Tick>(i)));
    }
    REQUIRE(queue.size() == kCasualties);

    const std::clock_t cpu_start = std::clock();
    queue.tick(1.0e6f, 1.0f);
    const std::clock_t cpu_finish = std::clock();

    samples[static_cast<std::size_t>(run)] =
        1000.0 * static_cast<double>(cpu_finish - cpu_start) / static_cast<double>(CLOCKS_PER_SEC);
    CHECK(queue.size() == 0);
    CHECK(healths[0].wounds[0].bleeding < 0.01f);
  }

  const double best_ms = *std::min_element(samples.begin(), samples.end());
  std::printf(
      "treatment queue perf: 1000 casualties drain = %.3f / %.3f / %.3f ms, min = %.3f ms\n",
      samples[0], samples[1], samples[2], best_ms);

  // Задача: < 1 мс Debug. ASan замедляет в разы, для него бюджет отдельный.
#if defined(ASAN_ENABLED) || defined(UBSAN_ENABLED) || defined(TSAN_ENABLED)
  constexpr double kBudgetMs = 10.0;
#else
  constexpr double kBudgetMs = 1.0;
#endif
  CHECK(best_ms < kBudgetMs);
}
