// tests/combat/melee/test_melee.cpp — тесты задачи M7-MELEE-01.
//
// Зона: tests/combat/melee/** (AGENTS.md §2).
//
// Что проверяем (docs/SPEC.md §12.1–12.2):
//   * атака вне reach отклоняется, состояние не меняется; ровно reach — в бою;
//   * один и тот же seed даёт один и тот же исход (нет глобального состояния,
//     в том числе при чередовании с другими атаками);
//   * навык поднимает шанс попадания, усталость и боль защитника — снижают;
//   * уклонение отменяет удар целиком, парирование оставляет долю урона;
//   * попадание создаёт контрактный Wound на части из Body, снижает
//     Health::blood и Health::consciousness;
//   * нулевой урон раны не создаёт, переполнение ран ограничено max_wounds;
//   * атака без тела кладёт рану на fallback_part без слоя ткани.

#include <cmath>
#include <cstddef>
#include <cstdint>

#include "body_factory.hpp"
#include "contracts/core.hpp"
#include "contracts/data.hpp"
#include "contracts/entities.hpp"
#include "melee.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

namespace combat = nd::combat;
using nd::Body;
using nd::BodyFunction;
using nd::BodyPartId;
using nd::Health;
using nd::Wound;
using nd::WoundType;

constexpr std::uint32_t bit(BodyFunction function) noexcept {
  return static_cast<std::uint32_t>(function);
}

// Компактное человекоподобное тело: торс, голова, рука, кисть, нога.
nd::BodyPlanDef make_plan() {
  nd::BodyPlanDef result;
  result.id = 7;
  result.key = "body:melee_test";

  auto add_part = [&result](BodyPartId id, BodyPartId parent, float relative_size,
                            std::uint32_t functions, bool vital) {
    nd::BodyPartDef def;
    def.id = id;
    def.parent = parent;
    def.relative_size = relative_size;
    def.functions = functions;
    def.vital = vital;
    def.has_fast_tissues = true;
    for (float& thickness : def.fast_tissue_thickness_m) {
      thickness = relative_size * 0.01f;
    }
    result.parts.push_back(def);
  };

  add_part(1, 0, 0.45f, bit(BodyFunction::Circulation) | bit(BodyFunction::Digestion), true);
  add_part(2, 1, 0.08f,
           bit(BodyFunction::Sight) | bit(BodyFunction::Hearing) | bit(BodyFunction::Breathing) |
               bit(BodyFunction::Speech),
           true);
  add_part(3, 1, 0.07f, bit(BodyFunction::Movement), false);
  add_part(4, 3, 0.03f, bit(BodyFunction::Grip), false);
  add_part(5, 1, 0.12f, bit(BodyFunction::Standing) | bit(BodyFunction::Movement), false);
  return result;
}

const Body& test_body() {
  static const Body instance = nd::body::build_body(make_plan());
  return instance;
}

combat::MeleeAttack basic_attack() {
  combat::MeleeAttack attack;
  attack.attacker = static_cast<nd::EntityId>(1);
  attack.defender = static_cast<nd::EntityId>(2);
  attack.weapon_damage = 10.0f;
  attack.reach = 2.0f;
  attack.skill = 1.0f;
  attack.fatigue = 0.0f;
  attack.parry = 0.0f;
  attack.dodge = 0.0f;
  return attack;
}

// Свежая пара «тело + здоровье»; wounds резервируются, чтобы тесты не мерили
// аллокации и не зависели от роста вектора.
struct Fixture {
  Health health;

  Fixture() {
    health.wounds.reserve(64);
  }
};

combat::MeleeOutcome strike(Fixture& fixture, const combat::MeleeAttack& attack, float distance_m,
                            std::uint64_t seed, const combat::MeleeConfig& config = {}) {
  return combat::resolve_melee(attack, distance_m, &test_body(), fixture.health, seed, config);
}

std::uint64_t seed_for(int index) {
  return 0x9E3779B97F4A7C15ull + static_cast<std::uint64_t>(index) * 0x100000001B3ull;
}

// Ищет seed, при котором атака попадает (детерминированно, без догадок).
std::uint64_t find_hit_seed(const combat::MeleeAttack& attack, float distance_m, int attempts) {
  for (int i = 0; i < attempts; ++i) {
    const std::uint64_t seed = seed_for(i + 1);
    Health health;
    health.wounds.reserve(8);
    const combat::MeleeOutcome outcome =
        combat::resolve_melee(attack, distance_m, &test_body(), health, seed);
    if (outcome.hit) {
      return seed;
    }
  }
  return 0;
}

int count_hits(const combat::MeleeAttack& attack, int attempts, float defender_pain) {
  int hits = 0;
  for (int i = 0; i < attempts; ++i) {
    Health health;
    health.pain = defender_pain;
    health.wounds.reserve(8);
    const combat::MeleeOutcome outcome =
        combat::resolve_melee(attack, 1.0f, &test_body(), health, seed_for(i + 1));
    if (outcome.hit) {
      ++hits;
    }
  }
  return hits;
}

bool near(float actual, float expected, float epsilon = 1e-4f) {
  return std::fabs(actual - expected) <= epsilon;
}

} // namespace

TEST_CASE("melee: attack outside reach is rejected without side effects", "[combat][melee]") {
  combat::MeleeAttack attack = basic_attack();
  Fixture fixture;
  const float blood_before = fixture.health.blood;
  const float consciousness_before = fixture.health.consciousness;

  const combat::MeleeOutcome out = strike(fixture, attack, attack.reach + 0.5f, 42u);
  CHECK(out.status == combat::MeleeStatus::OutOfReach);
  CHECK_FALSE(out.hit);
  CHECK(out.damage == 0.0f);
  CHECK(out.wound_part == 0);
  CHECK(fixture.health.wounds.empty());
  CHECK(fixture.health.blood == blood_before);
  CHECK(fixture.health.consciousness == consciousness_before);

  // NaN-дистанция — тоже «вне достижимости».
  const combat::MeleeOutcome nan_out = strike(fixture, attack, std::nanf(""), 42u);
  CHECK(nan_out.status == combat::MeleeStatus::OutOfReach);
  CHECK(fixture.health.wounds.empty());

  // Ровно reach — ещё бой, статус не OutOfReach.
  const combat::MeleeOutcome edge = strike(fixture, attack, attack.reach, 42u);
  CHECK(edge.status != combat::MeleeStatus::OutOfReach);
}

TEST_CASE("melee: same seed always resolves to the same outcome", "[combat][melee]") {
  combat::MeleeAttack attack = basic_attack();
  attack.skill = 0.7f;

  for (int i = 0; i < 16; ++i) {
    const std::uint64_t seed = seed_for(i + 1);

    Fixture first;
    const combat::MeleeOutcome a = strike(first, attack, 1.0f, seed);

    // Чужие атаки между вызовами не должны влиять: состояния нет.
    Fixture noise;
    (void)strike(noise, attack, 1.0f, seed_for(1000 + i));

    Fixture second;
    const combat::MeleeOutcome b = strike(second, attack, 1.0f, seed);

    CHECK(a.status == b.status);
    CHECK(a.hit == b.hit);
    CHECK(a.parried == b.parried);
    CHECK(a.dodged == b.dodged);
    CHECK(a.damage == b.damage);
    CHECK(a.wound_part == b.wound_part);
    CHECK(a.tissue_layer == b.tissue_layer);
    CHECK(first.health.wounds.size() == second.health.wounds.size());
    CHECK(first.health.blood == second.health.blood);
    CHECK(first.health.consciousness == second.health.consciousness);
  }
}

TEST_CASE("melee: skill raises hit rate, fatigue and pain lower it", "[combat][melee]") {
  combat::MeleeAttack rested = basic_attack();
  rested.skill = 0.5f;

  combat::MeleeAttack tired = rested;
  tired.fatigue = 1.0f;

  combat::MeleeAttack rookie = rested;
  rookie.skill = 0.0f;

  const int rested_hits = count_hits(rested, 400, 0.0f);
  const int tired_hits = count_hits(tired, 400, 0.0f);
  const int rookie_hits = count_hits(rookie, 400, 0.0f);

  CHECK(rested_hits > tired_hits);
  CHECK(rested_hits > rookie_hits);
  CHECK(tired_hits < rested_hits / 2); // усталость заметно повышает промах

  CHECK(count_hits(rested, 400, 0.0f) > count_hits(rested, 400, 1.0f));
}

TEST_CASE("melee: dodge cancels the hit and the damage", "[combat][melee]") {
  combat::MeleeAttack attack = basic_attack();
  attack.dodge = 1.0f;

  Fixture fixture;
  const combat::MeleeOutcome out = strike(fixture, attack, 1.0f, 7u);
  CHECK(out.status == combat::MeleeStatus::Dodged);
  CHECK(out.dodged);
  CHECK_FALSE(out.hit);
  CHECK(out.damage == 0.0f);
  CHECK(out.wound_part == 0);
  CHECK(fixture.health.wounds.empty());
  CHECK(fixture.health.blood == 1.0f);
  CHECK(fixture.health.consciousness == 1.0f);

  // Без уклонения флаг не выставляется.
  combat::MeleeAttack plain = basic_attack();
  const std::uint64_t seed = find_hit_seed(plain, 1.0f, 64);
  REQUIRE(seed != 0);
  Fixture again;
  CHECK_FALSE(strike(again, plain, 1.0f, seed).dodged);
}

TEST_CASE("melee: parry reduces damage but the hit still wounds", "[combat][melee]") {
  combat::MeleeAttack attack = basic_attack();
  const std::uint64_t seed = find_hit_seed(attack, 1.0f, 256);
  REQUIRE(seed != 0);

  Fixture plain;
  const combat::MeleeOutcome normal = strike(plain, attack, 1.0f, seed);
  REQUIRE(normal.status == combat::MeleeStatus::Hit);

  combat::MeleeAttack guarded = attack;
  guarded.parry = 1.0f;
  Fixture defender;
  const combat::MeleeOutcome parried = strike(defender, guarded, 1.0f, seed);

  CHECK(parried.status == combat::MeleeStatus::Parried);
  CHECK(parried.parried);
  CHECK(parried.hit);
  CHECK(parried.damage < normal.damage);
  CHECK(parried.damage > 0.0f);
  CHECK(near(parried.damage, normal.damage * 0.2f));
  CHECK(parried.raw_damage == normal.raw_damage);

  REQUIRE(plain.health.wounds.size() == 1);
  REQUIRE(defender.health.wounds.size() == 1);
  CHECK(defender.health.wounds[0].pain < plain.health.wounds[0].pain);
  CHECK(defender.health.blood > plain.health.blood); // меньше кровопотери
}

TEST_CASE("melee: a hit creates a Wound and hurts blood/consciousness", "[combat][melee]") {
  combat::MeleeAttack attack = basic_attack();
  const std::uint64_t seed = find_hit_seed(attack, 1.0f, 256);
  REQUIRE(seed != 0);

  Fixture fixture;
  const combat::MeleeOutcome out = strike(fixture, attack, 1.0f, seed);
  REQUIRE(out.hit);
  REQUIRE(out.status == combat::MeleeStatus::Hit);
  REQUIRE(fixture.health.wounds.size() == 1);

  const Wound& wound = fixture.health.wounds[out.wound_index];
  CHECK(wound.part == out.wound_part);
  CHECK(wound.part != 0);
  CHECK(wound.type == WoundType::Blunt);
  CHECK(wound.depth > 0.0f);
  CHECK(wound.size > 0.0f);
  CHECK(wound.pain > 0.0f);
  CHECK(wound.bleeding > 0.0f);
  CHECK(wound.tissue_layer != nd::kNoTissueLayer);
  CHECK(wound.tissue_layer == out.tissue_layer);
  CHECK(out.damage > 0.0f);

  // Часть действительно из переданного тела.
  bool part_found = false;
  for (const nd::BodyPart& part : test_body().parts) {
    if (part.id == wound.part) {
      part_found = true;
    }
  }
  CHECK(part_found);

  CHECK(fixture.health.pain > 0.0f);
  CHECK(fixture.health.blood < 1.0f);
  CHECK(fixture.health.consciousness < 1.0f);
}

TEST_CASE("melee: zero damage and wound cap are safe", "[combat][melee]") {
  combat::MeleeAttack empty = basic_attack();
  empty.weapon_damage = 0.0f;
  Fixture fixture;
  const combat::MeleeOutcome out = strike(fixture, empty, 1.0f, 3u);
  CHECK(out.status == combat::MeleeStatus::Miss);
  CHECK_FALSE(out.hit);
  CHECK(fixture.health.wounds.empty());

  combat::MeleeConfig config;
  config.max_wounds = 2;
  combat::MeleeAttack attack = basic_attack();
  Health health;
  health.wounds.reserve(config.max_wounds);
  for (int i = 0; i < 200; ++i) {
    (void)combat::resolve_melee(attack, 1.0f, &test_body(), health, seed_for(i + 1), config);
  }
  CHECK(health.wounds.size() == 2);
}

TEST_CASE("melee: no body uses the fallback part without a tissue layer", "[combat][melee]") {
  combat::MeleeAttack attack = basic_attack();
  const std::uint64_t seed = find_hit_seed(attack, 1.0f, 256);
  REQUIRE(seed != 0);

  combat::MeleeConfig config;
  config.fallback_part = 42;
  Health health;
  health.wounds.reserve(config.max_wounds);
  const combat::MeleeOutcome out = combat::resolve_melee(attack, 1.0f, health, seed, config);

  REQUIRE(out.hit);
  REQUIRE(health.wounds.size() == 1);
  CHECK(out.wound_part == 42);
  CHECK(out.tissue_layer == nd::kNoTissueLayer);
  CHECK(health.wounds[0].part == 42);
  CHECK(health.wounds[0].tissue_layer == nd::kNoTissueLayer);
}
