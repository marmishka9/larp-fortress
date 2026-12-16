// tests/entities/medical/test_medical.cpp — тесты задачи M7-MED-01.
//
// Зона: tests/entities/medical/** (AGENTS.md §2).
//
// Что проверяем:
//   * триаж: Minimal/Delayed/Immediate/Expectant, critical_wounds, worst_wound и
//     неизменность Health;
//   * бинт и давящая повязка: снижают bleeding, артерию держат хуже, жгут
//     обнуляет кровотечение части и добавляет боль;
//   * перевязка не даёт умереть от кровопотери, без лечения тело умирает;
//   * антисептик снижает infection, без лечения infection растёт, грязь
//     ослабляет антисептик;
//   * операции: осколок извлекается однократно, внутреннее кровотечение
//     останавливается снятием arterial, отказы по индексу/части/severed;
//   * естественное заживление: size/depth уменьшаются, bleeding свёртывается,
//     маленькая рана закрывается ровно один раз;
//   * дефолтный tick() не списывает blood (владелец — body-система), но лечит;
//     списание включается только явным advance_blood_loss = true;
//   * смерть: BloodLoss/Shock/Sepsis/VitalOrgan/Brain и None у здорового,
//     включая vital-орган под отделённым не-vital предком (ancestor-aware);
//   * детерминизм: два одинаковых тела дают побитово одинаковый результат;
//   * лекарства/дебридемент/ампутация/шрамы (M46-MED-01), лихорадка и
//     внешний перегрев выше fever_target_dk, который тик не сбивает;
//   * parity medical::scar_risk ↔ body::leaves_scar и body::scar_severity на
//     сетке depth/size/layer (единственное включение body-зоны — тестовое:
//     бинарник линкует entities_body, см. CMakeLists);
//   * M47-MED-FOLLOWUP: лихорадка падает 1 dK/тик при 20 Гц (3120->3101 за
//     19 тиков), Delayed по температуре проверяется без infection = 0.4;
//     ампутация родителя делает amputate(ребёнок) == Severed.
//
// Тела строятся прямо из контрактных BodyPart; модуль медицины от body-зоны
// независим, а parity-тест шрамов линкует entities_body только в этот
// тестовый бинарник.

#include <cstddef>
#include <cstdint>
#include <vector>

#include "body_factory.hpp"
#include "contracts/core.hpp"
#include "contracts/data.hpp"
#include "contracts/entities.hpp"
#include "medical_system.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

constexpr std::uint32_t bit(nd::BodyFunction function) noexcept {
  return static_cast<std::uint32_t>(function);
}

// Часть тела с `layers` слоями ткани одинаковой доступной толщины.
nd::BodyPart make_part(nd::BodyPartId id, nd::BodyPartId parent, float size,
                       std::uint32_t functions, bool vital, std::uint8_t layers = 3) {
  nd::BodyPart part;
  part.id = id;
  part.parent = parent;
  part.size = size;
  part.functions = functions;
  part.vital = vital;
  part.tissue_count = layers;
  for (std::size_t i = 0; i < layers; ++i) {
    part.tissues[i].thickness_m = 0.002f * static_cast<float>(i + 1);
    part.tissues[i].integrity = 1.0f;
  }
  return part;
}

// Небольшое, но правдоподобное тело: торс, голова (мозг), сердце и конечности.
nd::Body make_body() {
  nd::Body body;
  body.plan = 1;
  body.parts.push_back(make_part(
      1, 0, 0.45f, bit(nd::BodyFunction::Circulation) | bit(nd::BodyFunction::Digestion), true));
  body.parts.push_back(make_part(2, 1, 0.08f,
                                 bit(nd::BodyFunction::Sight) | bit(nd::BodyFunction::Breathing) |
                                     bit(nd::BodyFunction::Speech),
                                 true));
  body.parts.push_back(make_part(3, 1, 0.03f, bit(nd::BodyFunction::Circulation), true));
  body.parts.push_back(make_part(4, 1, 0.07f, bit(nd::BodyFunction::Movement), false));
  body.parts.push_back(make_part(5, 1, 0.07f, bit(nd::BodyFunction::Movement), false));
  body.parts.push_back(make_part(6, 1, 0.12f, bit(nd::BodyFunction::Standing), false));
  body.parts.push_back(make_part(7, 1, 0.12f, bit(nd::BodyFunction::Standing), false));
  body.parts.push_back(make_part(8, 1, 0.05f, 0, false));
  return body;
}

nd::Wound make_wound(nd::BodyPartId part, nd::WoundType type, float depth, float size,
                     float bleeding, float infection, bool arterial = false, bool severed = false) {
  nd::Wound wound;
  wound.type = type;
  wound.part = part;
  wound.depth = depth;
  wound.size = size;
  wound.bleeding = bleeding;
  wound.infection = infection;
  wound.pain = 0.4f;
  wound.created_tick = 1;
  wound.tissue_layer = 0;
  wound.severed = severed;
  wound.arterial = arterial;
  wound.nerve_damage = 0.1f;
  return wound;
}

constexpr float kTickSeconds = 1.0f / static_cast<float>(nd::kBaseTickHz);

} // namespace

TEST_CASE("medical: triage ranks casualties by urgency", "[entities][medical]") {
  const nd::Body body = make_body();
  const nd::medical::MedicalSystem system;

  {
    const nd::Health healthy;
    const nd::medical::TriageResult result = system.triage(body, healthy);
    CHECK(result.priority == nd::medical::TriagePriority::Minimal);
    CHECK(result.score == 0.0f);
    CHECK(result.open_wounds == 0);
    CHECK(result.critical_wounds == 0);
    CHECK(result.worst_wound == nd::medical::kNoWoundIndex);
  }

  {
    nd::Health light;
    light.wounds.push_back(make_wound(4, nd::WoundType::Cut, 0.004f, 0.002f, 1.0e-4f, 0.0f));
    const nd::medical::TriageResult result = system.triage(body, light);
    CHECK(result.priority == nd::medical::TriagePriority::Minimal);
    CHECK(result.open_wounds == 1);
    CHECK(result.critical_wounds == 0);
    CHECK(result.worst_wound == 0);
    CHECK(result.score > 0.0f);
    CHECK(result.score < 0.05f);
  }

  {
    nd::Health immediate;
    immediate.wounds.push_back(make_wound(4, nd::WoundType::Cut, 0.02f, 0.01f, 0.005f, 0.0f, true));
    const nd::medical::TriageResult result = system.triage(body, immediate);
    CHECK(result.priority == nd::medical::TriagePriority::Immediate);
    CHECK(result.critical_wounds == 1);
  }

  {
    nd::Health delayed;
    delayed.wounds.push_back(make_wound(4, nd::WoundType::Stab, 0.01f, 0.002f, 0.0f, 0.5f));
    const nd::medical::TriageResult result = system.triage(body, delayed);
    CHECK(result.priority == nd::medical::TriagePriority::Delayed);
    CHECK(result.critical_wounds == 0);
  }

  {
    nd::Health expectant;
    expectant.blood = 0.2f;
    expectant.wounds.push_back(make_wound(1, nd::WoundType::Cut, 0.02f, 0.01f, 0.005f, 0.0f, true));
    const nd::medical::TriageResult result = system.triage(body, expectant);
    CHECK(result.priority == nd::medical::TriagePriority::Expectant);
  }

  {
    nd::Health two;
    two.wounds.push_back(make_wound(4, nd::WoundType::Cut, 0.004f, 0.002f, 1.0e-4f, 0.0f));
    two.wounds.push_back(make_wound(6, nd::WoundType::Cut, 0.01f, 0.005f, 0.003f, 0.0f));
    const std::size_t wounds_before = two.wounds.size();
    const float blood_before = two.blood;
    const nd::medical::TriageResult result = system.triage(body, two);
    CHECK(result.priority == nd::medical::TriagePriority::Delayed);
    CHECK(result.open_wounds == 2);
    CHECK(result.worst_wound == 1);
    CHECK(two.wounds.size() == wounds_before);
    CHECK(two.blood == blood_before);
  }
}

TEST_CASE("medical: bandage, pressure and tourniquet stop bleeding", "[entities][medical]") {
  const nd::medical::MedicalSystem system;

  {
    nd::Health health;
    health.wounds.push_back(make_wound(4, nd::WoundType::Cut, 0.004f, 0.01f, 0.01f, 0.0f));
    const nd::medical::TreatmentOutcome first = system.bandage(health, 0);
    REQUIRE(first.applied);
    CHECK(first.reject == nd::medical::CareReject::None);
    CHECK(first.wounds_treated == 1);
    CHECK(first.before == 0.01f);
    CHECK(first.after < 0.002f);
    CHECK(first.after > 0.0f);
    CHECK(health.wounds[0].bleeding == first.after);

    // Три бинта подряд закрывают неартериальную рану полностью.
    system.bandage(health, 0);
    const nd::medical::TreatmentOutcome third = system.bandage(health, 0);
    CHECK(third.applied);
    CHECK(health.wounds[0].bleeding == 0.0f);

    const nd::medical::TreatmentOutcome again = system.bandage(health, 0);
    CHECK_FALSE(again.applied);
    CHECK(again.reject == nd::medical::CareReject::NothingToDo);

    const nd::medical::TreatmentOutcome bad = system.bandage(health, 9);
    CHECK_FALSE(bad.applied);
    CHECK(bad.reject == nd::medical::CareReject::BadIndex);
  }

  {
    // Артерию бинт держит хуже давящей повязки.
    nd::Health bound;
    bound.wounds.push_back(make_wound(5, nd::WoundType::Cut, 0.05f, 0.01f, 0.02f, 0.0f, true));
    const nd::medical::TreatmentOutcome bandaged = system.bandage(bound, 0);
    REQUIRE(bandaged.applied);
    CHECK(bound.wounds[0].bleeding > 0.01f);

    nd::Health pressed;
    pressed.wounds.push_back(make_wound(5, nd::WoundType::Cut, 0.05f, 0.01f, 0.02f, 0.0f, true));
    const nd::medical::TreatmentOutcome dressing = system.pressure_dressing(pressed, 0);
    REQUIRE(dressing.applied);
    CHECK(pressed.wounds[0].bleeding < 0.005f);
    CHECK(pressed.wounds[0].bleeding < bound.wounds[0].bleeding);
  }

  {
    nd::Health limbs;
    limbs.wounds.push_back(make_wound(4, nd::WoundType::Cut, 0.004f, 0.01f, 0.01f, 0.0f));
    limbs.wounds.push_back(make_wound(6, nd::WoundType::Cut, 0.004f, 0.01f, 0.008f, 0.0f));
    const float pain_before = limbs.wounds[0].pain;

    const nd::medical::TreatmentOutcome one = system.tourniquet(limbs, 4);
    REQUIRE(one.applied);
    CHECK(one.wounds_treated == 1);
    CHECK(one.before > 0.0f);
    CHECK(one.after == 0.0f);
    CHECK(limbs.wounds[0].bleeding == 0.0f);
    CHECK(limbs.wounds[0].pain > pain_before);
    CHECK(limbs.wounds[1].bleeding > 0.0f);

    const nd::medical::TreatmentOutcome rest = system.tourniquet(limbs);
    REQUIRE(rest.applied);
    CHECK(rest.wounds_treated == 1);
    CHECK(limbs.wounds[1].bleeding == 0.0f);

    const nd::medical::TreatmentOutcome none = system.tourniquet(limbs);
    CHECK_FALSE(none.applied);
    CHECK(none.reject == nd::medical::CareReject::NothingToDo);

    const nd::medical::TreatmentOutcome bad_part = system.tourniquet(limbs, 99);
    CHECK_FALSE(bad_part.applied);
    CHECK(bad_part.reject == nd::medical::CareReject::BadPart);
  }
}

TEST_CASE("medical: dressing prevents blood-loss death", "[entities][medical]") {
  const nd::Body body = make_body();
  // Смерть от кровопотери проверяется автономным медицинским проходом:
  // канонический владелец blood — body-система, поэтому здесь списание крови
  // внутри tick() включается явно.
  nd::medical::MedicalParams params;
  params.advance_blood_loss = true;
  const nd::medical::MedicalSystem system(params);

  {
    nd::Health untreated;
    untreated.wounds.push_back(make_wound(1, nd::WoundType::Cut, 0.05f, 0.01f, 0.05f, 0.0f, true));
    int ticks = 0;
    while (system.death_cause(body, untreated) == nd::medical::DeathCause::None && ticks < 4000) {
      system.tick(body, untreated, kTickSeconds);
      ++ticks;
    }
    REQUIRE(system.death_cause(body, untreated) == nd::medical::DeathCause::BloodLoss);
    CHECK(ticks < 2000);
    CHECK(untreated.blood <= system.params().blood_death_threshold);
  }

  {
    nd::Health treated;
    treated.wounds.push_back(make_wound(1, nd::WoundType::Cut, 0.05f, 0.01f, 0.05f, 0.0f, true));
    const nd::medical::TreatmentOutcome outcome = system.pressure_dressing(treated, 0);
    REQUIRE(outcome.applied);
    CHECK(treated.wounds[0].bleeding < 0.02f);

    for (int i = 0; i < 1000; ++i) {
      REQUIRE_FALSE(system.tick(body, treated, kTickSeconds).dead);
    }
    CHECK_FALSE(system.is_dead(body, treated));
    CHECK(treated.blood > 0.55f);
    CHECK(treated.consciousness > 0.5f);
  }
}

TEST_CASE("medical: antiseptic lowers infection, untreated infection grows",
          "[entities][medical]") {
  const nd::Body body = make_body();
  const nd::medical::MedicalSystem system;

  {
    nd::Health untreated;
    untreated.wounds.push_back(make_wound(4, nd::WoundType::Bite, 0.01f, 0.005f, 0.0f, 0.1f));
    for (int i = 0; i < 500; ++i) {
      system.tick(body, untreated, kTickSeconds);
    }
    CHECK(untreated.wounds[0].infection > 0.1f + 5.0e-4f);
    CHECK(untreated.wounds[0].infection < 0.11f);
  }

  {
    nd::Health treated;
    treated.wounds.push_back(make_wound(4, nd::WoundType::Bite, 0.01f, 0.005f, 0.0f, 0.1f));
    const nd::medical::TreatmentOutcome outcome = system.antiseptic(treated, 0);
    REQUIRE(outcome.applied);
    CHECK(outcome.before == 0.1f);
    CHECK(outcome.after < 0.05f);
    CHECK(treated.wounds[0].infection == outcome.after);
  }

  {
    // Грязь тела ослабляет антисептик: на грязном теле infection остаётся выше.
    nd::Health dirty;
    dirty.grime = 1.0f;
    dirty.wounds.push_back(make_wound(4, nd::WoundType::Bite, 0.01f, 0.005f, 0.0f, 0.1f));
    const nd::medical::TreatmentOutcome outcome = system.antiseptic(dirty, 0);
    REQUIRE(outcome.applied);
    CHECK(outcome.after > 0.05f);
    CHECK(outcome.after < outcome.before);
  }

  {
    nd::Health clean;
    clean.wounds.push_back(make_wound(4, nd::WoundType::Cut, 0.004f, 0.01f, 0.0f, 0.0f));
    const nd::medical::TreatmentOutcome none = system.antiseptic(clean, 0);
    CHECK_FALSE(none.applied);
    CHECK(none.reject == nd::medical::CareReject::NothingToDo);

    const nd::medical::TreatmentOutcome bad = system.antiseptic(clean, 3);
    CHECK_FALSE(bad.applied);
    CHECK(bad.reject == nd::medical::CareReject::BadIndex);
  }
}

TEST_CASE("medical: surgery extracts shards and stops internal bleeding", "[entities][medical]") {
  const nd::Body body = make_body();
  const nd::medical::MedicalSystem system;

  {
    // Торс 0.45 м: осколок на глубине >= 0.35 * size.
    nd::Health health;
    health.wounds.push_back(
        make_wound(1, nd::WoundType::Gunshot, 0.225f, 0.01f, 0.02f, 0.3f, true));
    REQUIRE(system.has_embedded_shard(body, health.wounds[0]));

    const nd::medical::SurgeryOutcome surgery = system.extract_shard(body, health, 0);
    REQUIRE(surgery.performed);
    CHECK(surgery.reject == nd::medical::SurgeryReject::None);
    CHECK(surgery.depth_before == 0.225f);
    CHECK(surgery.depth_after < 0.225f);
    CHECK(surgery.depth_after <= 0.45f * system.params().shard_depth_fraction);
    CHECK(surgery.bleeding_after < surgery.bleeding_before);
    CHECK_FALSE(system.has_embedded_shard(body, health.wounds[0]));

    // Повторно осколок из той же раны не извлекается.
    const nd::medical::SurgeryOutcome again = system.extract_shard(body, health, 0);
    CHECK_FALSE(again.performed);
    CHECK(again.reject == nd::medical::SurgeryReject::NoShard);
  }

  {
    nd::Health health;
    health.wounds.push_back(make_wound(1, nd::WoundType::Cut, 0.05f, 0.01f, 0.04f, 0.1f, true));
    REQUIRE(system.is_internal_bleeding(health.wounds[0]));

    const nd::medical::SurgeryOutcome surgery = system.stop_internal_bleeding(body, health, 0);
    REQUIRE(surgery.performed);
    CHECK(surgery.cleared_arterial);
    CHECK_FALSE(health.wounds[0].arterial);
    CHECK(surgery.bleeding_after < surgery.bleeding_before * 0.5f);
    CHECK_FALSE(system.is_internal_bleeding(health.wounds[0]));

    const nd::medical::SurgeryOutcome again = system.stop_internal_bleeding(body, health, 0);
    CHECK_FALSE(again.performed);
    CHECK(again.reject == nd::medical::SurgeryReject::NoInternalBleeding);
  }

  {
    nd::Health health;
    health.wounds.push_back(make_wound(1, nd::WoundType::Gunshot, 0.225f, 0.01f, 0.01f, 0.0f));
    CHECK_FALSE(system.is_internal_bleeding(health.wounds[0]));
    CHECK(system.extract_shard(body, health, 5).reject == nd::medical::SurgeryReject::BadIndex);

    nd::Health unknown;
    unknown.wounds.push_back(make_wound(99, nd::WoundType::Gunshot, 0.2f, 0.01f, 0.01f, 0.0f));
    CHECK(system.extract_shard(body, unknown, 0).reject == nd::medical::SurgeryReject::NoPart);
    CHECK(system.stop_internal_bleeding(body, unknown, 0).reject ==
          nd::medical::SurgeryReject::NoPart);

    nd::Health severed;
    severed.wounds.push_back(
        make_wound(1, nd::WoundType::Gunshot, 0.3f, 0.01f, 0.01f, 0.0f, false, true));
    CHECK(system.extract_shard(body, severed, 0).reject == nd::medical::SurgeryReject::Severed);
  }
}

TEST_CASE("medical: natural healing shrinks wounds and closes small ones", "[entities][medical]") {
  const nd::Body body = make_body();
  // Кровопотеря включается явно: по умолчанию medical blood не списывает
  // (канонический владелец — entities::body::HealthSystem).
  nd::medical::MedicalParams params;
  params.advance_blood_loss = true;
  const nd::medical::MedicalSystem system(params);

  {
    nd::Health health;
    health.wounds.push_back(make_wound(4, nd::WoundType::Cut, 0.004f, 0.01f, 0.01f, 0.0f));
    const float size_before = health.wounds[0].size;
    const float bleeding_before = health.wounds[0].bleeding;
    const float pain_before = health.wounds[0].pain;
    const float depth_before = health.wounds[0].depth;

    std::uint32_t healed = 0;
    std::uint32_t clotted = 0;
    for (int i = 0; i < 400; ++i) {
      const nd::medical::HealingReport report = system.tick(body, health, kTickSeconds);
      healed += report.wounds_healed;
      clotted += report.wounds_clotted;
    }

    CHECK(healed == 400);
    CHECK(clotted > 0);
    CHECK(health.wounds[0].size < size_before);
    CHECK(health.wounds[0].size > 0.0f);
    CHECK(health.wounds[0].depth < depth_before);
    CHECK(health.wounds[0].bleeding < bleeding_before * 0.9f);
    CHECK(health.wounds[0].pain < pain_before);
    CHECK(health.blood < 1.0f);
    CHECK(health.pain > 0.0f);
  }

  {
    nd::Health health;
    health.wounds.push_back(make_wound(8, nd::WoundType::Cut, 0.001f, 2.0e-5f, 0.0f, 0.0f));
    std::uint32_t closed = 0;
    for (int i = 0; i < 200; ++i) {
      closed += system.tick(body, health, kTickSeconds).wounds_closed;
    }
    CHECK(closed == 1);
    CHECK(health.wounds[0].size == 0.0f);
  }

  {
    // Нулевой/отрицательный dt ничего не делает, но причину смерти сообщает.
    nd::Health health;
    health.wounds.push_back(make_wound(4, nd::WoundType::Cut, 0.004f, 0.01f, 0.01f, 0.0f));
    const nd::medical::HealingReport report = system.tick(body, health, 0.0f);
    CHECK_FALSE(report.dead);
    CHECK(report.cause == nd::medical::DeathCause::None);
    CHECK(report.blood_lost == 0.0f);
    CHECK(report.wounds_healed == 0);
    CHECK(health.wounds[0].bleeding == 0.01f);
  }
}

TEST_CASE("medical: default tick heals without spending blood", "[entities][medical]") {
  const nd::Body body = make_body();
  const nd::medical::MedicalSystem system; // advance_blood_loss = false по умолчанию

  nd::Health health;
  health.wounds.push_back(make_wound(4, nd::WoundType::Cut, 0.004f, 0.01f, 0.01f, 0.2f));
  const float blood_before = health.blood;
  const float bleeding_before = health.wounds[0].bleeding;
  const float size_before = health.wounds[0].size;
  const float infection_before = health.wounds[0].infection;

  float lost = 0.0f;
  for (int i = 0; i < 200; ++i) {
    lost += system.tick(body, health, kTickSeconds).blood_lost;
  }

  CHECK_FALSE(system.params().advance_blood_loss);
  CHECK(lost == 0.0f);
  CHECK(health.blood == blood_before);
  // Лечение и заживление при этом работают: свёртывание, size, инфекция.
  CHECK(health.wounds[0].bleeding < bleeding_before);
  CHECK(health.wounds[0].size < size_before);
  CHECK(health.wounds[0].infection > infection_before);
  CHECK_FALSE(system.is_dead(body, health));
}

TEST_CASE("medical: death causes", "[entities][medical]") {
  const nd::medical::MedicalSystem system;

  {
    const nd::Body body = make_body();
    const nd::Health healthy;
    CHECK(system.death_cause(body, healthy) == nd::medical::DeathCause::None);
    CHECK_FALSE(system.is_dead(body, healthy));
  }

  {
    const nd::Body body = make_body();
    nd::Health health;
    health.blood = 0.34f;
    CHECK(system.death_cause(body, health) == nd::medical::DeathCause::BloodLoss);
    CHECK(system.is_dead(body, health));
  }

  {
    const nd::Body body = make_body();
    nd::Health health;
    health.shock = 0.99f;
    CHECK(system.death_cause(body, health) == nd::medical::DeathCause::Shock);
  }

  {
    const nd::Body body = make_body();
    nd::Health health;
    health.wounds.push_back(make_wound(4, nd::WoundType::Bite, 0.01f, 0.005f, 0.0f, 0.9f));
    CHECK(system.death_cause(body, health) == nd::medical::DeathCause::Sepsis);
  }

  {
    nd::Body body = make_body();
    for (std::size_t i = 0; i < body.parts[1].tissue_count; ++i) {
      body.parts[1].tissues[i].integrity = 0.0f; // голова (мозг)
    }
    CHECK(system.death_cause(body, nd::Health{}) == nd::medical::DeathCause::Brain);
  }

  {
    nd::Body body = make_body();
    for (std::size_t i = 0; i < body.parts[2].tissue_count; ++i) {
      body.parts[2].tissues[i].integrity = 0.0f; // сердце
    }
    CHECK(system.death_cause(body, nd::Health{}) == nd::medical::DeathCause::VitalOrgan);
  }
}

TEST_CASE("medical: identical inputs give identical results", "[entities][medical]") {
  const nd::Body body = make_body();
  const nd::medical::MedicalSystem first;
  const nd::medical::MedicalSystem second;

  nd::Health left;
  left.grime = 0.3f;
  left.wounds.push_back(make_wound(1, nd::WoundType::Gunshot, 0.225f, 0.01f, 0.02f, 0.2f, true));
  left.wounds.push_back(make_wound(4, nd::WoundType::Cut, 0.004f, 0.01f, 0.003f, 0.1f));

  nd::Health right = left;
  REQUIRE(right.wounds.size() == left.wounds.size());

  const nd::medical::TriageResult triage_left = first.triage(body, left);
  const nd::medical::TriageResult triage_right = second.triage(body, right);
  CHECK(triage_left.priority == triage_right.priority);
  CHECK(triage_left.score == triage_right.score);
  CHECK(triage_left.worst_wound == triage_right.worst_wound);
  CHECK(triage_left.critical_wounds == triage_right.critical_wounds);

  const nd::medical::SurgeryOutcome surgery_left = first.extract_shard(body, left, 0);
  const nd::medical::SurgeryOutcome surgery_right = second.extract_shard(body, right, 0);
  CHECK(surgery_left.performed == surgery_right.performed);
  CHECK(surgery_left.bleeding_after == surgery_right.bleeding_after);
  CHECK(surgery_left.depth_after == surgery_right.depth_after);

  const nd::medical::TreatmentOutcome antiseptic_left = first.antiseptic(left, 1);
  const nd::medical::TreatmentOutcome antiseptic_right = second.antiseptic(right, 1);
  CHECK(antiseptic_left.applied == antiseptic_right.applied);
  CHECK(antiseptic_left.after == antiseptic_right.after);

  const nd::medical::TreatmentOutcome bandage_left = first.bandage(left, 1);
  const nd::medical::TreatmentOutcome bandage_right = second.bandage(right, 1);
  CHECK(bandage_left.after == bandage_right.after);

  for (int i = 0; i < 200; ++i) {
    const nd::medical::HealingReport report_left = first.tick(body, left, kTickSeconds);
    const nd::medical::HealingReport report_right = second.tick(body, right, kTickSeconds);
    CHECK(report_left.blood_lost == report_right.blood_lost);
    CHECK(report_left.wounds_healed == report_right.wounds_healed);
    CHECK(report_left.infections_grew == report_right.infections_grew);
    CHECK(report_left.cause == report_right.cause);
  }

  REQUIRE(left.wounds.size() == right.wounds.size());
  for (std::size_t i = 0; i < left.wounds.size(); ++i) {
    CHECK(left.wounds[i].bleeding == right.wounds[i].bleeding);
    CHECK(left.wounds[i].size == right.wounds[i].size);
    CHECK(left.wounds[i].depth == right.wounds[i].depth);
    CHECK(left.wounds[i].infection == right.wounds[i].infection);
    CHECK(left.wounds[i].pain == right.wounds[i].pain);
    CHECK(left.wounds[i].arterial == right.wounds[i].arterial);
  }
  CHECK(left.blood == right.blood);
  CHECK(left.pain == right.pain);
}

TEST_CASE("medical: medications relieve pain, infection and shock", "[entities][medical]") {
  const nd::medical::MedicalSystem system;

  {
    nd::Health health;
    health.pain = 0.8f;
    health.wounds.push_back(make_wound(4, nd::WoundType::Cut, 0.004f, 0.01f, 0.01f, 0.0f));
    const nd::medical::MedicationOutcome out =
        system.administer(health, nd::medical::MedicationKind::Painkiller);
    REQUIRE(out.applied);
    CHECK(out.reject == nd::medical::CareReject::None);
    CHECK(out.kind == nd::medical::MedicationKind::Painkiller);
    CHECK(out.pain_before == 0.8f);
    CHECK(out.pain_after < out.pain_before);
    CHECK(health.wounds[0].pain < 0.4f);
    CHECK(out.wounds_affected == 1);
  }

  {
    // Без боли обезболивающее не нужно.
    nd::Health health;
    health.wounds.push_back(make_wound(4, nd::WoundType::Cut, 0.004f, 0.01f, 0.0f, 0.0f));
    health.wounds[0].pain = 0.0f;
    const nd::medical::MedicationOutcome out =
        system.administer(health, nd::medical::MedicationKind::Painkiller);
    CHECK_FALSE(out.applied);
    CHECK(out.reject == nd::medical::CareReject::NothingToDo);
  }

  {
    nd::Health health;
    health.wounds.push_back(make_wound(4, nd::WoundType::Cut, 0.004f, 0.01f, 0.0f, 0.2f));
    health.wounds.push_back(make_wound(6, nd::WoundType::Bite, 0.01f, 0.005f, 0.0f, 0.6f));
    const nd::medical::MedicationOutcome out =
        system.administer(health, nd::medical::MedicationKind::Antibiotic);
    REQUIRE(out.applied);
    CHECK(out.infection_before == 0.6f);
    CHECK(out.wounds_affected == 2);
    CHECK(health.wounds[0].infection < 0.2f);
    CHECK(health.wounds[1].infection < 0.6f);
    CHECK(out.infection_after == health.wounds[1].infection);
  }

  {
    // Грязь тела ослабляет антибиотик так же, как антисептик.
    nd::Health clean;
    clean.wounds.push_back(make_wound(4, nd::WoundType::Bite, 0.01f, 0.005f, 0.0f, 0.4f));
    nd::Health dirty = clean;
    dirty.grime = 1.0f;
    const nd::medical::MedicationOutcome clean_out =
        system.administer(clean, nd::medical::MedicationKind::Antibiotic);
    const nd::medical::MedicationOutcome dirty_out =
        system.administer(dirty, nd::medical::MedicationKind::Antibiotic);
    REQUIRE(clean_out.applied);
    REQUIRE(dirty_out.applied);
    CHECK(clean.wounds[0].infection < dirty.wounds[0].infection);
  }

  {
    nd::Health clean;
    clean.wounds.push_back(make_wound(4, nd::WoundType::Cut, 0.004f, 0.01f, 0.0f, 0.0f));
    const nd::medical::MedicationOutcome out =
        system.administer(clean, nd::medical::MedicationKind::Antibiotic);
    CHECK_FALSE(out.applied);
    CHECK(out.reject == nd::medical::CareReject::NothingToDo);
  }

  {
    nd::Health health;
    health.shock = 0.8f;
    health.dizziness = 0.5f;
    health.nausea = 0.4f;
    health.consciousness = 0.5f;
    const nd::medical::MedicationOutcome out =
        system.administer(health, nd::medical::MedicationKind::Stimulant);
    REQUIRE(out.applied);
    CHECK(out.consciousness_before == 0.5f);
    CHECK(health.shock < 0.8f);
    CHECK(health.shock > 0.5f);
    CHECK(health.dizziness < 0.5f);
    CHECK(health.nausea < 0.4f);
    CHECK(health.consciousness > out.consciousness_before);
  }

  {
    nd::Health full;
    const nd::medical::MedicationOutcome out =
        system.administer(full, nd::medical::MedicationKind::Stimulant);
    CHECK_FALSE(out.applied);
    CHECK(out.reject == nd::medical::CareReject::NothingToDo);
  }
}

TEST_CASE("medical: fever rises with infection and subsides", "[entities][medical]") {
  const nd::Body body = make_body();
  const nd::medical::MedicalSystem system;

  nd::Health health;
  health.wounds.push_back(make_wound(4, nd::WoundType::Bite, 0.01f, 0.005f, 0.0f, 0.4f));
  REQUIRE(health.temperature_dk == nd::kBodyTemperatureDk);

  bool feverish = false;
  for (int i = 0; i < 40; ++i) {
    feverish = system.tick(body, health, kTickSeconds).feverish || feverish;
  }
  CHECK(feverish);
  CHECK(health.temperature_dk > nd::kBodyTemperatureDk);
  CHECK(health.temperature_dk <= system.params().fever_target_dk);
  // Инфекция 0.4 уже равна triage_delayed_infection, поэтому Delayed здесь
  // не доказывает ветку температуры: она проверяется отдельно ниже, на теле
  // без инфекции и кровотечения.

  // Инфекция ушла -> температура возвращается к норме.
  health.wounds[0].infection = 0.0f;
  for (int i = 0; i < 100; ++i) {
    system.tick(body, health, kTickSeconds);
  }
  CHECK(health.temperature_dk == nd::kBodyTemperatureDk);

  // Медицина не греет остывшее тело: без инфекции температура ниже нормы
  // остаётся делом термальной системы.
  nd::Health cold;
  cold.temperature_dk = 3000;
  system.tick(body, cold, kTickSeconds);
  CHECK(cold.temperature_dk == 3000);

  // Внешний перегрев выше лихорадочного потолка медицинский тик не сбивает:
  // температура принадлежит термальной системе, medical владеет только
  // диапазоном [норма, fever_target_dk].
  nd::Health overheated;
  overheated.temperature_dk = 3500;
  for (int i = 0; i < 100; ++i) {
    system.tick(body, overheated, kTickSeconds);
  }
  CHECK(overheated.temperature_dk == 3500);

  nd::Health hot_infected;
  hot_infected.temperature_dk = 3500;
  hot_infected.wounds.push_back(make_wound(4, nd::WoundType::Bite, 0.01f, 0.005f, 0.0f, 0.6f));
  for (int i = 0; i < 20; ++i) {
    system.tick(body, hot_infected, kTickSeconds);
  }
  CHECK(hot_infected.temperature_dk == 3500);

  // Нормальная температура сама по себе не делает раненого Delayed.
  const nd::Health healthy;
  CHECK(system.triage(body, healthy).priority == nd::medical::TriagePriority::Minimal);

  // Ветка температуры в триаже проверяется отдельно от infection = 0.4:
  // чистый внешний перегрев ровно на пороге даёт Delayed, на 1 dK ниже —
  // Minimal (без ран, кровотечения и инфекции).
  nd::Health threshold;
  threshold.temperature_dk = system.params().triage_delayed_fever_dk;
  CHECK(system.triage(body, threshold).priority == nd::medical::TriagePriority::Delayed);
  nd::Health below;
  below.temperature_dk = static_cast<std::uint16_t>(system.params().triage_delayed_fever_dk - 1);
  CHECK(system.triage(body, below).priority == nd::medical::TriagePriority::Minimal);
}

TEST_CASE("medical: fever owns only [3101, 3120] dK", "[entities][medical]") {
  const nd::Body body = make_body();
  const nd::medical::MedicalSystem system;

  // Внешний перегрев 3200 при infection 0.5: 1000 тиков medical оставляют
  // температуру 3200 (внешний перегрев не сбрасывается).
  nd::Health over;
  over.temperature_dk = 3200;
  over.wounds.push_back(make_wound(4, nd::WoundType::Bite, 0.01f, 0.005f, 0.0f, 0.5f));
  for (int i = 0; i < 1000; ++i) {
    system.tick(body, over, kTickSeconds);
    CHECK(over.temperature_dk == 3200);
  }

  // 3101 при infection 0.8: температура растёт, но не выше 3120 dK.
  nd::Health fever;
  fever.temperature_dk = nd::kBodyTemperatureDk;
  fever.wounds.push_back(make_wound(4, nd::WoundType::Bite, 0.01f, 0.005f, 0.0f, 0.8f));
  bool rose = false;
  for (int i = 0; i < 200; ++i) {
    system.tick(body, fever, kTickSeconds);
    CHECK(fever.temperature_dk >= nd::kBodyTemperatureDk);
    CHECK(fever.temperature_dk <= system.params().fever_target_dk);
    if (fever.temperature_dk > nd::kBodyTemperatureDk) {
      rose = true;
    }
  }
  CHECK(rose);
  CHECK(fever.temperature_dk > nd::kBodyTemperatureDk);

  // После снятия инфекции температура падает до нормы 3101 dK.
  fever.wounds[0].infection = 0.0f;
  for (int i = 0; i < 100; ++i) {
    system.tick(body, fever, kTickSeconds);
    CHECK(fever.temperature_dk >= nd::kBodyTemperatureDk);
    CHECK(fever.temperature_dk <= system.params().fever_target_dk);
  }
  CHECK(fever.temperature_dk == nd::kBodyTemperatureDk);

  // Переохлаждение (< 3101) medical тоже не трогает даже при инфекции.
  nd::Health cold;
  cold.temperature_dk = 3000;
  cold.wounds.push_back(make_wound(4, nd::WoundType::Bite, 0.01f, 0.005f, 0.0f, 0.8f));
  for (int i = 0; i < 100; ++i) {
    system.tick(body, cold, kTickSeconds);
    CHECK(cold.temperature_dk == 3000);
  }
}

TEST_CASE("medical: fever fall is 1 dK per 20 Hz tick", "[entities][medical]") {
  // M47-MED-FOLLOWUP: шаг лихорадки квантуется явно. Дефолт fever_fall_per_s
  // = 20 dK/с при 20 Гц (kBaseTickHz) даёт 1 dK/тик, поэтому 3120 -> 3101
  // (19 dK) занимает ровно 19 тиков, без прежнего принудительного минимума
  // и без зависимости от ручного `step < 1 -> 1`.
  const nd::Body body = make_body();
  const nd::medical::MedicalSystem system;
  REQUIRE(system.params().fever_fall_per_s == 20.0f);
  REQUIRE(nd::kBaseTickHz == 20);

  nd::Health health;
  health.temperature_dk = 3120; // infection нет: цель — норма 3101
  int ticks = 0;
  while (health.temperature_dk > nd::kBodyTemperatureDk && ticks < 100) {
    system.tick(body, health, kTickSeconds);
    ++ticks;
  }
  CHECK(ticks == 19);
  CHECK(health.temperature_dk == nd::kBodyTemperatureDk);
}

TEST_CASE("medical: fever step boundaries for dt 1/25 and 0.1", "[entities][medical]") {
  const nd::Body body = make_body();
  const nd::medical::MedicalSystem system;
  REQUIRE(system.params().fever_fall_per_s == 20.0f);
  REQUIRE(system.params().fever_rise_per_s == 20.0f);

  // При dt = 0.04 с (25 Гц) шаг int(20 * 0.04) = 0: температура не меняется.
  nd::Health slow;
  slow.temperature_dk = 3120;
  system.tick(body, slow, 1.0f / 25.0f);
  CHECK(slow.temperature_dk == 3120);

  // При dt = 0.1 с шаг 2 dK/тик: 3120 -> 3118.
  nd::Health fast;
  fast.temperature_dk = 3120;
  system.tick(body, fast, 0.1f);
  CHECK(fast.temperature_dk == 3118);

  // Подъём 3101 -> 3120 (infection 1.0 — цель fever_target_dk) занимает ровно
  // 19 тиков dt=0.05 (шаг 1 dK/тик).
  nd::Health rising;
  rising.temperature_dk = nd::kBodyTemperatureDk;
  nd::Wound infected = make_wound(1, nd::WoundType::Cut, 0.05f, 0.002f, 0.0f, 0.0f);
  infected.infection = 1.0f;
  rising.wounds.push_back(infected);
  int ticks = 0;
  while (rising.temperature_dk < system.params().fever_target_dk && ticks < 100) {
    system.tick(body, rising, kTickSeconds);
    ++ticks;
  }
  CHECK(ticks == 19);
  CHECK(rising.temperature_dk == system.params().fever_target_dk);
}

TEST_CASE("medical: scar risk and debridement prevent scars", "[entities][medical]") {
  const nd::Body body = make_body();
  const nd::medical::MedicalSystem system;

  {
    const nd::Wound shallow = make_wound(1, nd::WoundType::Cut, 0.05f, 0.002f, 0.0f, 0.0f);
    CHECK_FALSE(system.scar_risk(body, shallow).likely);

    const nd::Wound deep = make_wound(1, nd::WoundType::Cut, 0.225f, 0.01f, 0.0f, 0.0f);
    const nd::medical::ScarRisk risk = system.scar_risk(body, deep);
    CHECK(risk.likely);
    CHECK_FALSE(risk.structural);
    CHECK(risk.severity > system.params().scar_severity_floor);
    CHECK(risk.severity <= 1.0f);

    nd::Wound fracture = make_wound(1, nd::WoundType::Blunt, 0.05f, 0.01f, 0.0f, 0.0f);
    fracture.tissue_layer = 2; // последний слой части (кость)
    const nd::medical::ScarRisk structural = system.scar_risk(body, fracture);
    CHECK(structural.structural);
    CHECK(structural.likely);

    const nd::Wound severed =
        make_wound(4, nd::WoundType::Cut, 0.02f, 0.01f, 0.0f, 0.0f, false, true);
    CHECK_FALSE(system.scar_risk(body, severed).likely);

    const nd::Wound unknown = make_wound(99, nd::WoundType::Cut, 0.2f, 0.01f, 0.0f, 0.0f);
    CHECK_FALSE(system.scar_risk(body, unknown).likely);
  }

  {
    nd::Health health;
    health.wounds.push_back(make_wound(1, nd::WoundType::Stab, 0.225f, 0.05f, 0.01f, 0.3f));
    REQUIRE(system.scar_risk(body, health.wounds[0]).likely);

    const nd::medical::SurgeryOutcome out = system.debride(body, health, 0);
    REQUIRE(out.performed);
    CHECK(out.reject == nd::medical::SurgeryReject::None);
    CHECK(health.wounds[0].infection < 0.3f);
    CHECK(health.wounds[0].bleeding > 0.01f);
    CHECK(out.depth_after < out.depth_before);
    CHECK_FALSE(system.scar_risk(body, health.wounds[0]).likely);
  }

  {
    nd::Health clean;
    clean.wounds.push_back(make_wound(1, nd::WoundType::Cut, 0.05f, 0.002f, 0.0f, 0.0f));
    CHECK(system.debride(body, clean, 0).reject == nd::medical::SurgeryReject::NothingToDo);

    nd::Health fracture;
    fracture.wounds.push_back(make_wound(1, nd::WoundType::Blunt, 0.05f, 0.01f, 0.0f, 0.0f));
    fracture.wounds[0].tissue_layer = 2;
    CHECK(system.debride(body, fracture, 0).reject == nd::medical::SurgeryReject::NothingToDo);

    // Перелом дебридемент не «лечит»: шрам остаётся, но инфекция уходит.
    fracture.wounds[0].infection = 0.4f;
    const nd::medical::SurgeryOutcome out = system.debride(body, fracture, 0);
    REQUIRE(out.performed);
    CHECK(fracture.wounds[0].infection < 0.4f);
    CHECK(system.scar_risk(body, fracture.wounds[0]).likely);

    CHECK(system.debride(body, fracture, 9).reject == nd::medical::SurgeryReject::BadIndex);

    nd::Health unknown;
    unknown.wounds.push_back(make_wound(99, nd::WoundType::Cut, 0.01f, 0.01f, 0.0f, 0.3f));
    CHECK(system.debride(body, unknown, 0).reject == nd::medical::SurgeryReject::NoPart);

    nd::Health severed;
    severed.wounds.push_back(
        make_wound(1, nd::WoundType::Cut, 0.01f, 0.01f, 0.0f, 0.0f, false, true));
    CHECK(system.debride(body, severed, 0).reject == nd::medical::SurgeryReject::Severed);
  }
}

TEST_CASE("medical: amputation severs parts and can be lethal", "[entities][medical]") {
  const nd::Body body = make_body();
  const nd::medical::MedicalSystem system;

  {
    nd::Health health;
    health.wounds.push_back(make_wound(4, nd::WoundType::Cut, 0.004f, 0.01f, 0.01f, 0.0f, true));
    const nd::medical::SurgeryOutcome out = system.amputate(body, health, 4, 77);
    REQUIRE(out.performed);
    CHECK(out.reject == nd::medical::SurgeryReject::None);
    CHECK(out.cleared_arterial);
    CHECK(health.wounds[0].bleeding == 0.0f);
    CHECK_FALSE(health.wounds[0].arterial);
    REQUIRE(health.wounds.size() == 2);
    CHECK(health.wounds[1].severed);
    CHECK(health.wounds[1].part == 4);
    CHECK(health.wounds[1].created_tick == 77);
    CHECK(health.wounds[1].bleeding == 0.0f);
    CHECK(health.wounds[1].tissue_layer == 2); // последний слой части из 3
    CHECK_FALSE(system.is_dead(body, health));

    CHECK(system.amputate(body, health, 4).reject == nd::medical::SurgeryReject::Severed);
    CHECK(system.amputate(body, health, 99).reject == nd::medical::SurgeryReject::NoPart);
  }

  {
    // Отделение головы (vital + Speech) — смерть от повреждения мозга.
    nd::Health health;
    const nd::medical::SurgeryOutcome out = system.amputate(body, health, 2, 1);
    REQUIRE(out.performed);
    CHECK(system.death_cause(body, health) == nd::medical::DeathCause::Brain);
  }

  {
    nd::medical::MedicalParams params;
    params.max_wounds = 1;
    const nd::medical::MedicalSystem limited(params);
    nd::Health health;
    health.wounds.push_back(make_wound(6, nd::WoundType::Cut, 0.004f, 0.01f, 0.0f, 0.0f));
    CHECK(limited.amputate(body, health, 5).reject == nd::medical::SurgeryReject::WoundLimit);
  }
}

TEST_CASE("medical: severing a non-vital ancestor kills a vital child", "[entities][medical]") {
  // План, где сердце (vital) — ребёнок промежуточной не-vital части «грудь».
  // Ампутация груди отделяет сердце через цепочку parent, как в
  // body::part_detached; death_cause обязан увидеть DeathCause::VitalOrgan.
  nd::Body body;
  body.plan = 1;
  body.parts.push_back(make_part(1, 0, 0.45f, bit(nd::BodyFunction::Circulation), true));
  body.parts.push_back(make_part(10, 1, 0.20f, 0, false)); // не-vital предок
  body.parts.push_back(make_part(11, 10, 0.03f, bit(nd::BodyFunction::Circulation), true));
  const nd::medical::MedicalSystem system;

  nd::Health health;
  CHECK(system.death_cause(body, health) == nd::medical::DeathCause::None);

  const nd::medical::SurgeryOutcome out = system.amputate(body, health, 10, 5);
  REQUIRE(out.performed);
  REQUIRE(health.wounds.size() == 1);
  CHECK(health.wounds[0].part == 10);
  CHECK(health.wounds[0].severed);
  // Ампутация предка отделила ребёнка (ancestor-aware part_detached):
  // повторная ампутация ребёнка больше не выполняется и не плодит раны.
  const nd::medical::SurgeryOutcome child = system.amputate(body, health, 11, 6);
  CHECK_FALSE(child.performed);
  CHECK(child.reject == nd::medical::SurgeryReject::Severed);
  CHECK(health.wounds.size() == 1);
  CHECK(system.death_cause(body, health) == nd::medical::DeathCause::VitalOrgan);
  CHECK(system.is_dead(body, health));
  // triage тоже видит смерть: тело уходит в Expectant.
  CHECK(system.triage(body, health).priority == nd::medical::TriagePriority::Expectant);
}

TEST_CASE("medical: scar_risk parity with body::leaves_scar", "[entities][medical]") {
  // Дублированные пороги 0.5/0.25/0.35 (MedicalParams ↔ body::ScarRules)
  // обязаны совпадать на всей сетке depth/size/tissue_layer, иначе
  // enqueue_best зря предложит дебридемент или пропустит шрам.
  nd::Body body = make_body();
  // Часть 1 — 6 слоёв (покрываем tissue_layer 0..5), часть 8 — орган без слоёв.
  body.parts[0].tissue_count = 6;
  for (std::size_t i = 0; i < 6; ++i) {
    body.parts[0].tissues[i].thickness_m = 0.002f * static_cast<float>(i + 1);
    body.parts[0].tissues[i].integrity = 1.0f;
  }
  body.parts[7].tissue_count = 0; // орган без слоёв (часть 8)
  const nd::medical::MedicalSystem system;
  const nd::body::ScarRules rules;

  const std::uint8_t layers[] = {0, 1, 2, 3, 4, 5, nd::kNoTissueLayer};
  const nd::BodyPartId part_ids[] = {1, 8};

  for (const nd::BodyPartId part_id : part_ids) {
    float part_size = 0.0f;
    for (const nd::BodyPart& part : body.parts) {
      if (part.id == part_id) {
        part_size = part.size;
        break;
      }
    }
    // Сетка depth_fraction/size_fraction 0..1 с шагом 0.05.
    for (int depth_step = 0; depth_step <= 20; ++depth_step) {
      const float depth_fraction = 0.05f * static_cast<float>(depth_step);
      for (int size_step = 0; size_step <= 20; ++size_step) {
        const float size_fraction = 0.05f * static_cast<float>(size_step);
        for (const std::uint8_t layer : layers) {
          nd::Wound layered = make_wound(part_id, nd::WoundType::Cut, depth_fraction * part_size,
                                         size_fraction * part_size, 0.0f, 0.0f);
          layered.tissue_layer = layer;
          const nd::medical::ScarRisk risk = system.scar_risk(body, layered);
          const bool expected = nd::body::leaves_scar(body, layered, rules);
          CHECK(risk.likely == expected);
          // Тяжесть шрама — вторая дублированная формула (severity_floor):
          // на той же сетке она обязана совпадать с body::scar_severity.
          const float expected_severity = nd::body::scar_severity(body, layered, rules);
          CHECK(risk.severity == expected_severity);
        }
      }
    }
  }

  // Отделённая часть и неизвестная часть — без шрама в обеих моделях.
  const nd::Wound severed = make_wound(4, nd::WoundType::Cut, 0.2f, 0.05f, 0.0f, 0.0f, false, true);
  CHECK(system.scar_risk(body, severed).likely == nd::body::leaves_scar(body, severed, rules));
  const nd::Wound unknown = make_wound(99, nd::WoundType::Cut, 0.2f, 0.05f, 0.0f, 0.0f);
  CHECK(system.scar_risk(body, unknown).likely == nd::body::leaves_scar(body, unknown, rules));
  CHECK(system.scar_risk(body, unknown).severity == nd::body::scar_severity(body, unknown, rules));
}
