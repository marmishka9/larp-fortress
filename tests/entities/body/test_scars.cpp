// tests/entities/body/test_scars.cpp — тесты задачи M43-BODY-01.
//
// Зона: tests/entities/body/** (AGENTS.md §2).
//
// Что проверяем:
//   * заживление глубокой раны (heal) создаёт ровно один постоянный шрам с
//     part/severity/tissue_layer; повторный heal его не дублирует и не снимает;
//   * поверхностная рана закрывается без шрама;
//   * перелом (рана до структурного слоя) оставляет шрам;
//   * инфицированная и ещё кровоточащая рана не закрывается (deferred);
//   * severed-рана не закрывается и шрама не оставляет;
//   * heal по одной части закрывает только её раны;
//   * шрам снижает эффективность функций части, но не убивает: death_cause
//     остаётся None, effective_functions теряет функцию только при полной
//     потере эффективности;
//   * один шрам на часть: add_scar усиливает существующий (severity кап 1.0);
//   * мёртвое тело heal не трогает;
//   * медицинская эрозия раны (depth/size уменьшены/обнулены до закрытия) не
//     стирает шрам и не занижает severity: решение считается по геометрии на
//     момент ранения (BodyState::wound_origins);
//   * естественное свёртывание до порога min_bleeding считается остановкой
//     кровотечения: heal закрывает рану без stop_bleeding;
//   * порог part_destroyed со шрамами по умолчанию совпадает с
//     effective_functions (kScarFunctionLostEfficiency).

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>

#include "body_factory.hpp"
#include "contracts/combat.hpp"
#include "contracts/core.hpp"
#include "contracts/entities.hpp"
#include "health_system.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

constexpr std::uint32_t bit(nd::BodyFunction function) noexcept {
  return static_cast<std::uint32_t>(function);
}

// Те же доли толщин, что в test_body.cpp: humanoid fast path.
constexpr std::array<float, 6> kTissueRatios{0.0044f, 0.011f, 0.067f, 0.0044f, 0.0044f, 0.044f};

nd::BodyPartDef part(nd::BodyPartId id, nd::BodyPartId parent, float relative_size,
                     std::uint32_t functions, bool vital) {
  nd::BodyPartDef def;
  def.id = id;
  def.parent = parent;
  def.relative_size = relative_size;
  def.functions = functions;
  def.vital = vital;
  def.has_fast_tissues = true;
  for (std::size_t i = 0; i < kTissueRatios.size(); ++i) {
    def.fast_tissue_thickness_m[i] = relative_size * kTissueRatios[i];
  }
  return def;
}

// Маленькое тело: торс (vital), сердце (vital, отделяемая часть), две руки.
// Две руки нужны, чтобы проверить, что шрам на одной не отнимает функцию у
// тела целиком.
nd::BodyPlanDef small_plan(bool two_arms = true) {
  using nd::BodyFunction;

  nd::BodyPlanDef plan;
  plan.id = 11;
  plan.key = "body:test_scars";
  plan.parts.push_back(part(1, 0, 0.45f, bit(BodyFunction::Circulation), true));
  plan.parts.push_back(part(2, 1, 0.1f, bit(BodyFunction::Grip), false));
  if (two_arms) {
    plan.parts.push_back(part(3, 1, 0.1f, bit(BodyFunction::Grip), false));
  }
  plan.parts.push_back(part(4, 1, 0.01f, bit(BodyFunction::Circulation), true));
  return plan;
}

// Одна рука с толстыми тканями (по 1 см на слой): глубокая резаная рана
// доходит до 5-го слоя (не структурного), т.е. шрам решает доля depth/size,
// а не сам факт перелома. Так эрозия глубины/ширины реально переключает
// leaves_scar.
nd::BodyPlanDef thick_tissue_plan() {
  nd::BodyPlanDef plan;
  plan.id = 12;
  plan.key = "body:test_scars_thick";
  nd::BodyPartDef arm;
  arm.id = 2;
  arm.parent = 0;
  arm.relative_size = 0.1f;
  arm.functions = bit(nd::BodyFunction::Grip);
  arm.has_fast_tissues = true;
  for (std::size_t i = 0; i < 6; ++i) {
    arm.fast_tissue_thickness_m[i] = 0.01f;
  }
  plan.parts.push_back(arm);
  return plan;
}

nd::body::BodyState make_state(const nd::BodyPlanDef& plan) {
  nd::body::BodyState state;
  state.body = nd::body::build_body(plan);
  return state;
}

nd::DamageEvent make_damage(nd::BodyPartId part_id, nd::WoundType type, float energy_j,
                            float penetration, std::uint8_t tissue_layer) {
  nd::DamageEvent event;
  event.part = part_id;
  event.type = type;
  event.energy_j = energy_j;
  event.penetration = penetration;
  event.tissue_layer = tissue_layer;
  return event;
}

// Глубокая резаная рана руки: depth 0.8 * size, доходит до кости, но не
// отрывает часть (penetration < sever_penetration).
nd::body::DamageOutcome deep_arm_wound(nd::body::BodyState& state,
                                       const nd::body::HealthSystem& system,
                                       nd::BodyPartId part_id) {
  return system.apply_damage(
      state, make_damage(part_id, nd::WoundType::Cut, 60.0f, 0.8f, nd::kNoTissueLayer));
}

} // namespace

TEST_CASE("scar: deep wound heals into one permanent scar", "[entities][body][scar]") {
  const nd::BodyPlanDef plan = small_plan();
  nd::body::HealthSystem system;
  nd::body::BodyState state = make_state(plan);

  const auto outcome = deep_arm_wound(state, system, 2);
  REQUIRE(outcome.applied);
  REQUIRE(outcome.wound_index < state.health.wounds.size());
  const nd::Wound& wound = state.health.wounds[outcome.wound_index];
  CHECK_FALSE(wound.severed);
  CHECK(wound.bleeding > 0.0f);
  CHECK(wound.tissue_layer == 5); // кость: рука прострелена насквозь
  REQUIRE(state.scars.empty());

  REQUIRE(system.stop_bleeding(state) >= 1);
  const nd::body::HealOutcome healed = system.heal(state);
  CHECK(healed.closed == 1);
  CHECK(healed.deferred == 0);
  CHECK(healed.new_scars == 1);
  CHECK(healed.worsened_scars == 0);
  CHECK(state.health.wounds.empty());

  REQUIRE(state.scars.size() == 1);
  const nd::body::Scar& scar = state.scars[0];
  CHECK(scar.part == 2);
  CHECK(scar.permanent);
  CHECK(scar.source == nd::WoundType::Cut);
  CHECK(scar.tissue_layer == 5);
  CHECK(scar.severity > 0.5f);
  CHECK(scar.severity <= 1.0f);
  CHECK(nd::body::find_scar(state.scars, 2) == &scar);
  CHECK(nd::body::find_scar(state.scars, 3) == nullptr);
  CHECK(std::fabs(nd::body::scar_penalty(state.scars, 2) - scar.severity) < 1e-6f);

  // Функция руки просела, но не исчезла: шрам не убивает и не калечит целиком.
  const float efficiency = nd::body::part_efficiency(state.body, state.health, state.scars, 2);
  CHECK(efficiency < 1.0f);
  CHECK(efficiency > nd::body::kScarFunctionLostEfficiency);
  CHECK((nd::body::effective_functions(state.body, state.health, state.scars) &
         bit(nd::BodyFunction::Grip)) != 0u);
  CHECK(system.death_cause(state.body, state.health) == nd::body::DeathCause::None);
  CHECK_FALSE(state.dead);

  // Шрам не лечится: повторный heal/stop_bleeding/тики его не трогают.
  CHECK(system.stop_bleeding(state) == 0);
  const nd::body::HealOutcome again = system.heal(state);
  CHECK(again.closed == 0);
  CHECK(again.new_scars == 0);
  REQUIRE(state.scars.size() == 1);
  CHECK(state.scars[0].severity == scar.severity);
  for (int i = 0; i < 100; ++i) {
    CHECK(system.tick(state));
  }
  REQUIRE(state.scars.size() == 1);
  CHECK(state.scars[0].part == 2);
  CHECK_FALSE(state.dead);
}

TEST_CASE("scar: shallow wound heals without a scar", "[entities][body][scar]") {
  const nd::BodyPlanDef plan = small_plan();
  nd::body::HealthSystem system;
  nd::body::BodyState state = make_state(plan);

  const auto outcome = system.apply_damage(
      state, make_damage(2, nd::WoundType::Cut, 20.0f, 0.01f, nd::kNoTissueLayer));
  REQUIRE(outcome.applied);
  REQUIRE_FALSE(state.health.wounds[outcome.wound_index].severed);

  REQUIRE(system.stop_bleeding(state) >= 1);
  const nd::body::HealOutcome healed = system.heal(state);
  CHECK(healed.closed == 1);
  CHECK(healed.new_scars == 0);
  CHECK(state.health.wounds.empty());
  CHECK(state.scars.empty());
  CHECK(nd::body::part_efficiency(state.body, state.health, state.scars, 2) == 1.0f);
}

TEST_CASE("scar: fracture leaves a scar on the structural layer", "[entities][body][scar]") {
  const nd::BodyPlanDef plan = small_plan();
  nd::body::HealthSystem system;
  nd::body::BodyState state = make_state(plan);

  // Тупая рана, дошедшая до кости (слой 5), но не разрушившая торс.
  const auto outcome =
      system.apply_damage(state, make_damage(1, nd::WoundType::Blunt, 40.0f, 0.2f, 5));
  REQUIRE(outcome.applied);
  CHECK(nd::body::has_fracture(state.body, state.health, 1));
  CHECK_FALSE(nd::body::part_destroyed(state.body, state.health, 1));
  REQUIRE_FALSE(state.dead);

  REQUIRE(system.stop_bleeding(state) >= 1);
  const nd::body::HealOutcome healed = system.heal(state);
  CHECK(healed.closed == 1);
  CHECK(healed.new_scars == 1);
  REQUIRE(state.scars.size() == 1);
  CHECK(state.scars[0].part == 1);
  CHECK(state.scars[0].tissue_layer == 5);
  CHECK(state.scars[0].severity > 0.0f);
  CHECK(nd::body::part_efficiency(state.body, state.health, state.scars, 1) < 1.0f);
  CHECK_FALSE(state.dead);
}

TEST_CASE("scar: one scar per part, efficiency can reach zero", "[entities][body][scar]") {
  const nd::BodyPlanDef plan = small_plan();
  nd::body::HealthSystem system;
  nd::body::BodyState state = make_state(plan);

  REQUIRE(state.scars.empty());
  CHECK(nd::body::add_scar(state.scars, 2, 0.5f, nd::WoundType::Cut, 5));
  CHECK_FALSE(nd::body::add_scar(state.scars, 2, 0.3f, nd::WoundType::Cut, 3));
  REQUIRE(state.scars.size() == 1);
  CHECK(std::fabs(state.scars[0].severity - 0.8f) < 1e-6f);
  // Самый глубокий слой сохраняется, поверхностная рана его не понижает.
  CHECK(state.scars[0].tissue_layer == 5);

  CHECK_FALSE(nd::body::add_scar(state.scars, 2, 0.5f, nd::WoundType::Stab, 4));
  REQUIRE(state.scars.size() == 1);
  CHECK(state.scars[0].severity == 1.0f); // кап: суммарная потеря не больше 1
  CHECK(nd::body::part_efficiency(state.body, state.health, state.scars, 2) == 0.0f);

  // Рука потеряла функцию, но вторая рука работает: тело не калечит целиком.
  const std::uint32_t without = nd::body::effective_functions(state.body, state.health);
  const std::uint32_t with = nd::body::effective_functions(state.body, state.health, state.scars);
  CHECK((without & bit(nd::BodyFunction::Grip)) != 0u);
  CHECK((with & bit(nd::BodyFunction::Grip)) != 0u);
  CHECK(nd::body::function_count(state.body, state.health, nd::BodyFunction::Grip) == 2);
  CHECK(nd::body::function_count(state.body, state.health, state.scars, nd::BodyFunction::Grip) ==
        1);
  CHECK(nd::body::function_efficiency(state.body, state.health, state.scars,
                                      nd::BodyFunction::Grip) == 1.0f);

  // Функционально потерянная часть — «разрушена» только в версии со шрамами;
  // смерть считается без шрамов, поэтому шрам сам по себе не убивает.
  CHECK_FALSE(nd::body::part_destroyed(state.body, state.health, 2));
  CHECK(nd::body::part_destroyed(state.body, state.health, state.scars, 2));
  CHECK(system.death_cause(state.body, state.health) == nd::body::DeathCause::None);
  CHECK_FALSE(state.dead);
}

TEST_CASE("scar: efficiency of the only limb drops with its scar", "[entities][body][scar]") {
  const nd::BodyPlanDef plan = small_plan(false); // одна рука
  nd::body::HealthSystem system;
  nd::body::BodyState state = make_state(plan);

  const auto outcome = deep_arm_wound(state, system, 2);
  REQUIRE(outcome.applied);
  REQUIRE(system.stop_bleeding(state) >= 1);
  const nd::body::HealOutcome healed = system.heal(state);
  REQUIRE(healed.new_scars == 1);
  REQUIRE(state.scars.size() == 1);

  const float efficiency =
      nd::body::function_efficiency(state.body, state.health, state.scars, nd::BodyFunction::Grip);
  CHECK(efficiency < 1.0f);
  CHECK(efficiency > 0.0f);
  CHECK(efficiency == nd::body::part_efficiency(state.body, state.health, state.scars, 2));
  CHECK(nd::body::part_efficiency(state.body, state.health, state.scars, 999) == 0.0f);
  CHECK_FALSE(state.dead);
}

TEST_CASE("scar: severed part is not healed and leaves no scar", "[entities][body][scar]") {
  const nd::BodyPlanDef plan = small_plan();
  nd::body::HealthSystem system;
  nd::body::BodyState state = make_state(plan);

  const auto outcome =
      system.apply_damage(state, make_damage(2, nd::WoundType::Cut, 150.0f, 1.0f, 5));
  REQUIRE(outcome.applied);
  REQUIRE(state.health.wounds[outcome.wound_index].severed);
  CHECK(nd::body::part_detached(state.body, state.health, 2));

  REQUIRE(system.stop_bleeding(state) >= 1);
  const nd::body::HealOutcome healed = system.heal(state);
  CHECK(healed.closed == 0);
  CHECK(healed.new_scars == 0);
  CHECK(healed.deferred == 0); // severed — не «отложенная» рана, а отсутствие части
  REQUIRE(state.health.wounds.size() == 1);
  CHECK(state.health.wounds[0].severed);
  CHECK(state.scars.empty());
  CHECK(nd::body::part_detached(state.body, state.health, 2));
}

TEST_CASE("scar: bleeding or infected wound is not closed yet", "[entities][body][scar]") {
  const nd::BodyPlanDef plan = small_plan();
  nd::body::HealthSystem system;
  nd::body::BodyState state = make_state(plan);

  const auto outcome = deep_arm_wound(state, system, 2);
  REQUIRE(outcome.applied);

  const nd::body::HealOutcome bleeding = system.heal(state);
  CHECK(bleeding.closed == 0);
  CHECK(bleeding.deferred == 1);
  CHECK(bleeding.new_scars == 0);
  REQUIRE(state.health.wounds.size() == 1);
  CHECK(state.scars.empty());

  REQUIRE(system.stop_bleeding(state) >= 1);
  state.health.wounds[0].infection = 0.8f;
  const nd::body::HealOutcome infected = system.heal(state);
  CHECK(infected.closed == 0);
  CHECK(infected.deferred == 1);
  CHECK(state.scars.empty());

  state.health.wounds[0].infection = 0.0f;
  const nd::body::HealOutcome healed = system.heal(state);
  CHECK(healed.closed == 1);
  CHECK(healed.new_scars == 1);
  CHECK(state.health.wounds.empty());
  REQUIRE(state.scars.size() == 1);
}

TEST_CASE("scar: heal scope and dead body boundaries", "[entities][body][scar]") {
  const nd::BodyPlanDef plan = small_plan();
  nd::body::HealthSystem system;
  nd::body::BodyState state = make_state(plan);

  REQUIRE(deep_arm_wound(state, system, 2).applied);
  REQUIRE(deep_arm_wound(state, system, 3).applied);
  REQUIRE(system.stop_bleeding(state) >= 2);

  const nd::body::HealOutcome scoped = system.heal(state, 2);
  CHECK(scoped.closed == 1);
  CHECK(scoped.new_scars == 1);
  REQUIRE(state.health.wounds.size() == 1);
  CHECK(state.health.wounds[0].part == 3);
  REQUIRE(state.scars.size() == 1);
  CHECK(state.scars[0].part == 2);

  const nd::body::HealOutcome unknown = system.heal(state, 999);
  CHECK(unknown.closed == 0);
  CHECK(unknown.deferred == 0);
  REQUIRE(state.health.wounds.size() == 1);

  const nd::body::HealOutcome rest = system.heal(state);
  CHECK(rest.closed == 1);
  CHECK(rest.new_scars == 1);
  CHECK(state.health.wounds.empty());
  REQUIRE(state.scars.size() == 2);

  // Мёртвое тело: heal ничего не делает и шрамов не добавляет.
  nd::body::BodyState dead = make_state(plan);
  REQUIRE(deep_arm_wound(dead, system, 2).applied);
  REQUIRE(system.stop_bleeding(dead) >= 1);
  const auto lethal =
      system.apply_damage(dead, make_damage(4, nd::WoundType::Cut, 200.0f, 1.0f, 5));
  REQUIRE(lethal.applied);
  REQUIRE(dead.dead);
  const nd::body::HealOutcome after_death = system.heal(dead);
  CHECK(after_death.closed == 0);
  CHECK(after_death.new_scars == 0);
  CHECK(dead.scars.empty());
  CHECK(dead.health.wounds.size() == 2); // обе раны остались как были
}

TEST_CASE("scar: medical erosion before heal does not erase the scar", "[entities][body][scar]") {
  // Рана глубокая (depth 0.55 части), но не до структурного слоя: шрам
  // держится на доле depth/size. MedicalSystem::tick эродирует depth/size
  // прямо в Health::wounds и обнуляет size закрывшейся раны — после этого
  // leaves_scar по текущей геометрии сказал бы «нет». Снимок на момент
  // ранения обязан сохранить шрам и ту же severity.
  const nd::BodyPlanDef plan = thick_tissue_plan();
  nd::body::HealthSystem system;

  nd::body::BodyState control = make_state(plan);
  const auto control_hit = system.apply_damage(
      control, make_damage(2, nd::WoundType::Cut, 60.0f, 0.55f, nd::kNoTissueLayer));
  REQUIRE(control_hit.applied);
  REQUIRE(system.stop_bleeding(control) >= 1);
  const nd::body::HealOutcome control_healed = system.heal(control);
  CHECK(control_healed.closed == 1);
  REQUIRE(control_healed.new_scars == 1);
  REQUIRE(control.scars.size() == 1);
  CHECK(control.scars[0].part == 2);
  CHECK(control.scars[0].severity > 0.5f);

  nd::body::BodyState eroded = make_state(plan);
  const auto eroded_hit = system.apply_damage(
      eroded, make_damage(2, nd::WoundType::Cut, 60.0f, 0.55f, nd::kNoTissueLayer));
  REQUIRE(eroded_hit.applied);
  REQUIRE(eroded_hit.wound_index < eroded.health.wounds.size());
  const nd::Wound& wound = eroded.health.wounds[eroded_hit.wound_index];
  const float origin_depth = wound.depth;
  const float origin_size = wound.size;
  CHECK(origin_depth > 0.0f);
  CHECK(origin_size > 0.0f);
  CHECK_FALSE(wound.severed);
  // Не структурный слой: шрам решает только доля глубины/ширины.
  const std::uint8_t origin_layer = wound.tissue_layer;
  CHECK(origin_layer != 5);

  // Эмуляция медицинского заживления: depth/size уменьшены до нуля, size
  // обнулён (closed_wound_size_m), кровотечение остановлено.
  eroded.health.wounds[0].depth = 0.0f;
  eroded.health.wounds[0].size = 0.0f;
  eroded.health.wounds[0].bleeding = 0.0f;
  // Контроль: по эродированной геометрии leaves_scar действительно false.
  CHECK_FALSE(nd::body::leaves_scar(eroded.body, eroded.health.wounds[0], {}));

  const nd::body::HealOutcome healed = system.heal(eroded);
  CHECK(healed.closed == 1);
  CHECK(healed.deferred == 0);
  CHECK(healed.new_scars == 1);
  CHECK(healed.worsened_scars == 0);
  CHECK(eroded.health.wounds.empty());
  REQUIRE(eroded.scars.size() == 1);
  const nd::body::Scar& scar = eroded.scars[0];
  CHECK(scar.part == 2);
  CHECK(scar.permanent);
  CHECK(scar.source == nd::WoundType::Cut);
  CHECK(scar.tissue_layer == origin_layer);
  CHECK(scar.severity > 0.5f);
  CHECK(scar.severity <= 1.0f);
  // Та же тяжесть, что у неэродированной раны: часть и severity верные.
  CHECK(std::fabs(scar.severity - control.scars[0].severity) < 1e-6f);
  const float efficiency = nd::body::part_efficiency(eroded.body, eroded.health, eroded.scars, 2);
  CHECK(efficiency < 1.0f);
  CHECK(efficiency > nd::body::kScarFunctionLostEfficiency);
  CHECK(system.death_cause(eroded.body, eroded.health) == nd::body::DeathCause::None);
  CHECK_FALSE(eroded.dead);
}

TEST_CASE("scar: naturally clotted bleeding counts as stopped", "[entities][body][scar]") {
  // В чистом HealthSystem::advance кровотечение убывает асимптотически и до
  // ровного нуля не доходит. Ниже min_bleeding оно обязано считаться
  // остановленным, иначе heal() без stop_bleeding вечно уходит в deferred.
  const nd::BodyPlanDef plan = small_plan();
  nd::body::HealthParams params;
  params.natural_clot_per_s = 0.5f; // быстрый естественный тромбоз для теста
  nd::body::HealthSystem system(params);
  nd::body::BodyState state = make_state(plan);

  const auto outcome = system.apply_damage(
      state, make_damage(2, nd::WoundType::Cut, 20.0f, 0.01f, nd::kNoTissueLayer));
  REQUIRE(outcome.applied);
  REQUIRE_FALSE(state.health.wounds[0].severed);
  REQUIRE(state.health.wounds[0].bleeding > params.min_bleeding);

  // Пока кровь ещё течёт выше порога — рана отложена.
  const nd::body::HealOutcome early = system.heal(state);
  CHECK(early.closed == 0);
  CHECK(early.deferred == 1);
  REQUIRE(state.health.wounds.size() == 1);

  int ticks = 0;
  while (state.health.wounds[0].bleeding > 0.0f && ticks < 5000) {
    REQUIRE(system.tick(state));
    ++ticks;
  }
  CHECK(ticks < 5000);
  CHECK(state.health.wounds[0].bleeding == 0.0f);
  CHECK_FALSE(state.dead);

  const nd::body::HealOutcome healed = system.heal(state);
  CHECK(healed.closed == 1);
  CHECK(healed.deferred == 0);
  CHECK(state.health.wounds.empty());
}

TEST_CASE("scar: default destroyed threshold matches lost-function threshold",
          "[entities][body][scar]") {
  const nd::BodyPlanDef plan = small_plan();
  nd::body::BodyState state = make_state(plan);
  nd::body::HealthSystem system;

  // efficiency 0.25 (выше порога 0.2): функция ещё есть, часть не destroyed.
  REQUIRE(nd::body::add_scar(state.scars, 2, 0.75f, nd::WoundType::Cut, 4));
  const float above_threshold = nd::body::part_efficiency(state.body, state.health, state.scars, 2);
  CHECK(above_threshold > nd::body::kScarFunctionLostEfficiency);
  CHECK_FALSE(nd::body::part_destroyed(state.body, state.health, state.scars, 2));
  CHECK((nd::body::effective_functions(state.body, state.health, state.scars) &
         bit(nd::BodyFunction::Grip)) != 0u);
  CHECK(nd::body::function_count(state.body, state.health, state.scars, nd::BodyFunction::Grip) ==
        2);

  // efficiency 0.1 (ниже порога): функция потеряна, и part_destroyed по
  // умолчанию это видит — согласовано с effective_functions.
  REQUIRE_FALSE(nd::body::add_scar(state.scars, 2, 0.15f, nd::WoundType::Cut, 4));
  CHECK(nd::body::part_efficiency(state.body, state.health, state.scars, 2) <
        nd::body::kScarFunctionLostEfficiency);
  CHECK(nd::body::part_destroyed(state.body, state.health, state.scars, 2));
  CHECK(nd::body::function_count(state.body, state.health, state.scars, nd::BodyFunction::Grip) ==
        1);
  CHECK(nd::body::function_count(state.body, state.health, nd::BodyFunction::Grip) == 2);
  CHECK(system.death_cause(state.body, state.health) == nd::body::DeathCause::None);
}
