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
//     остаётся None; сумма шрамов капается в kScarMaxPenalty = 0.5 (D-015),
//     поэтому живая неотделённая часть сохраняет part_efficiency >= 0.5 >
//     kScarFunctionLostEfficiency (D-004: полная потеря функции — только
//     ампутация/некроз, не сумма шрамов);
//   * один шрам на часть: add_scar усиливает существующий (severity кап 0.5);
//   * мёртвое тело heal/close_wound не трогают;
//   * медицинская эрозия раны (depth/size уменьшены/обнулены до закрытия) не
//     стирает шрам и не занижает severity: решение считается по геометрии на
//     момент ранения (BodyState::wound_origins);
//   * внешний push/удаление/подмена health.wounds (medical::amputate, загрузка
//     сейва, прямой push) не обнуляет чужие снимки: origin сопоставляется по
//     стабильному ключу created_tick+part+type+severed;
//   * merge в занятый слот max_wounds после эрозии сохраняет исходную
//     геометрию снимка;
//   * естественное свёртывание до порога min_bleeding считается остановкой
//     кровотечения: heal закрывает рану без stop_bleeding;
//   * шрамы никогда не опускают живую часть до нуля/порога потери функции:
//     нулевую эффективность дают только отделение (ампутация) и некроз
//     (разрушение всех слоёв);
//   * M47-BODY-01: close_wound(BodyState&, wound_index) закрывает ровно одну
//     созревшую рану (не severed, bleeding <= min_bleeding, infection < 0.5,
//     size <= closed_wound_size_m = 1e-5 м), считает шрам по снимку WoundOrigin
//     (fallback по текущей геометрии для старых сейвов / captured=false),
//     удаляет снимок закрытой раны и компактизирует wound_origins, не сбрасывая
//     чужие снимки после внешнего push (amputate); закрытие восстанавливает
//     integrity задетых слоёв части (follow-up M43-BODY-01), кроме
//     отделённой/разрушенной части;
//   * add_scar/scar_penalty не превышают 0.5: сумма 0.5+0.5+0.5 даёт 0.5;
//   * heal(BodyState&) без снимков (раны из v2–v13) не падает и использует
//     текущую геометрию; повторный heal шрам не удаляет и не уменьшает.

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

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
nd::BodyPlanDef thick_tissue_plan(bool two_arms = false) {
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
  if (two_arms) {
    nd::BodyPartDef second = arm;
    second.id = 3;
    plan.parts.push_back(second);
  }
  return plan;
}

// Конечности (части 2 и 3, parent 0), по size = 0.1 м, шесть слоёв заданной
// толщины. first_functions — функции части 2; вторая часть добавляется, только
// если second_functions != 0.
nd::BodyPlanDef limb_plan(std::uint32_t first_functions, std::uint32_t second_functions,
                          float layer_thickness_m) {
  nd::BodyPlanDef plan;
  plan.id = 13;
  plan.key = "body:test_scars_limbs";
  nd::BodyPartDef limb;
  limb.parent = 0;
  limb.relative_size = 0.1f;
  limb.functions = first_functions;
  limb.has_fast_tissues = true;
  for (std::size_t i = 0; i < 6; ++i) {
    limb.fast_tissue_thickness_m[i] = layer_thickness_m;
  }
  limb.id = 2;
  plan.parts.push_back(limb);
  if (second_functions != 0) {
    limb.id = 3;
    limb.functions = second_functions;
    plan.parts.push_back(limb);
  }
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
  CHECK(scar.severity > 0.0f);
  CHECK(scar.severity == nd::body::kScarMaxPenalty); // кап 0.5 (D-015)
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

TEST_CASE("scar: one scar per part, cap 0.5 keeps stacked scars above lost-function",
          "[entities][body][scar]") {
  const nd::BodyPlanDef plan = small_plan();
  nd::body::HealthSystem system;
  nd::body::BodyState state = make_state(plan);

  REQUIRE(state.scars.empty());
  CHECK(nd::body::add_scar(state.scars, 2, 0.5f, nd::WoundType::Cut, 5));
  CHECK_FALSE(nd::body::add_scar(state.scars, 2, 0.3f, nd::WoundType::Cut, 3));
  REQUIRE(state.scars.size() == 1);
  // Кап шрамов 0.5 (D-015): 0.5 + 0.3 капается в 0.5.
  CHECK(state.scars[0].severity == nd::body::kScarMaxPenalty);
  // Самый глубокий слой сохраняется, поверхностная рана его не понижает.
  CHECK(state.scars[0].tissue_layer == 5);

  CHECK_FALSE(nd::body::add_scar(state.scars, 2, 0.5f, nd::WoundType::Stab, 4));
  REQUIRE(state.scars.size() == 1);
  CHECK(state.scars[0].severity == nd::body::kScarMaxPenalty);
  // 0.5 + 0.5 + 0.5 → scar_penalty == 0.5 (add_scar и scar_penalty не выше 0.5).
  std::vector<nd::body::Scar> three;
  for (int i = 0; i < 3; ++i) {
    three.push_back(nd::body::Scar{2, 0.5f, 5, nd::WoundType::Cut, true});
  }
  CHECK(nd::body::scar_penalty(three, 2) == nd::body::kScarMaxPenalty);
  CHECK(nd::body::scar_penalty(state.scars, 2) == nd::body::kScarMaxPenalty);
  // D-004/D-015: сумма шрамов не опускает живую руку до нуля и не отнимает
  // функцию: пол эффективности 1 - 0.5 = 0.5, выше порога потери функции.
  const float efficiency = nd::body::part_efficiency(state.body, state.health, state.scars, 2);
  CHECK(efficiency == 1.0f - nd::body::kScarMaxPenalty);
  CHECK(efficiency == 0.5f);
  CHECK(efficiency > nd::body::kScarFunctionLostEfficiency);

  const std::uint32_t without = nd::body::effective_functions(state.body, state.health);
  const std::uint32_t with = nd::body::effective_functions(state.body, state.health, state.scars);
  CHECK((without & bit(nd::BodyFunction::Grip)) != 0u);
  CHECK((with & bit(nd::BodyFunction::Grip)) != 0u);
  CHECK(nd::body::function_count(state.body, state.health, nd::BodyFunction::Grip) == 2);
  CHECK(nd::body::function_count(state.body, state.health, state.scars, nd::BodyFunction::Grip) ==
        2);
  CHECK(nd::body::function_efficiency(state.body, state.health, state.scars,
                                      nd::BodyFunction::Grip) == 1.0f);

  // Шрам сам по себе не «разрушает» часть и не убивает.
  CHECK_FALSE(nd::body::part_destroyed(state.body, state.health, 2));
  CHECK_FALSE(nd::body::part_destroyed(state.body, state.health, state.scars, 2));
  CHECK(system.death_cause(state.body, state.health) == nd::body::DeathCause::None);
  CHECK_FALSE(state.dead);
}

TEST_CASE("scar: two deep wounds of one arm do not remove grip", "[entities][body][scar]") {
  // Сценарий из D-004/D-015: боец получает две глубокие раны в одну руку (с
  // заживлением между ними). Каждая оставляет/усиливает шрам до капа 0.5, но
  // их сумма не должна отнимать Grip навсегда. integrity слоёв после первой
  // раны восстанавливает heal (M47-BODY-01): без ручного сброса в тесте.
  const nd::BodyPlanDef plan = small_plan(false); // одна рука
  nd::body::HealthSystem system;
  nd::body::BodyState state = make_state(plan);

  const auto first = deep_arm_wound(state, system, 2);
  REQUIRE(first.applied);
  REQUIRE(system.stop_bleeding(state) >= 1);
  const nd::body::HealOutcome first_healed = system.heal(state);
  CHECK(first_healed.closed == 1);
  CHECK(first_healed.new_scars == 1);
  REQUIRE(state.scars.size() == 1);
  REQUIRE(state.health.wounds.empty());

  // Рука зажила: heal восстановил integrity слоёв, шрам остался.
  const nd::BodyPart* arm = nd::body::find_part(state.body, 2);
  REQUIRE(arm != nullptr);
  for (std::size_t i = 0; i < arm->tissue_count; ++i) {
    CHECK(arm->tissues[i].integrity == 1.0f);
  }
  CHECK_FALSE(nd::body::part_destroyed(state.body, state.health, 2));

  const auto second = deep_arm_wound(state, system, 2);
  REQUIRE(second.applied);
  REQUIRE(system.stop_bleeding(state) >= 1);
  const nd::body::HealOutcome healed = system.heal(state);
  CHECK(healed.closed == 1);
  CHECK(healed.deferred == 0);
  CHECK(healed.new_scars == 0);
  CHECK(healed.worsened_scars == 1);
  CHECK(state.health.wounds.empty());
  REQUIRE(state.scars.size() == 1);
  CHECK(state.scars[0].part == 2);
  CHECK(state.scars[0].severity == nd::body::kScarMaxPenalty); // кап суммы двух шрамов 0.5
  REQUIRE(state.wound_origins.empty());

  const float efficiency = nd::body::part_efficiency(state.body, state.health, state.scars, 2);
  CHECK(efficiency == 1.0f - nd::body::kScarMaxPenalty);
  CHECK(efficiency == 0.5f);
  CHECK(efficiency > nd::body::kScarFunctionLostEfficiency);
  CHECK((nd::body::effective_functions(state.body, state.health, state.scars) &
         bit(nd::BodyFunction::Grip)) != 0u);
  CHECK(nd::body::function_count(state.body, state.health, state.scars, nd::BodyFunction::Grip) ==
        1);
  CHECK_FALSE(nd::body::part_destroyed(state.body, state.health, state.scars, 2));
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
  CHECK(control.scars[0].severity == nd::body::kScarMaxPenalty);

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
  CHECK(scar.severity > 0.0f);
  CHECK(scar.severity == nd::body::kScarMaxPenalty);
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

TEST_CASE("scar: zero efficiency comes only from amputation or necrosis",
          "[entities][body][scar]") {
  const nd::BodyPlanDef plan = small_plan(false); // одна рука
  nd::body::BodyState state = make_state(plan);
  nd::body::HealthSystem system;

  // Максимальный шрам (кап 0.5) всё равно оставляет руку живой: эффективность
  // 0.5 > kScarFunctionLostEfficiency, функция Grip не потеряна.
  REQUIRE(nd::body::add_scar(state.scars, 2, 0.9f, nd::WoundType::Cut, 4));
  CHECK(state.scars[0].severity == nd::body::kScarMaxPenalty); // кап 0.5 (D-015)
  const float efficiency = nd::body::part_efficiency(state.body, state.health, state.scars, 2);
  CHECK(efficiency == 1.0f - nd::body::kScarMaxPenalty);
  CHECK(efficiency == 0.5f);
  CHECK(efficiency > nd::body::kScarFunctionLostEfficiency);
  CHECK_FALSE(nd::body::part_destroyed(state.body, state.health, state.scars, 2));
  CHECK((nd::body::effective_functions(state.body, state.health, state.scars) &
         bit(nd::BodyFunction::Grip)) != 0u);
  CHECK(nd::body::function_count(state.body, state.health, state.scars, nd::BodyFunction::Grip) ==
        1);
  CHECK(system.death_cause(state.body, state.health) == nd::body::DeathCause::None);

  // Кастомный порог выше капа шрамов (0.6 > 0.5) видит, что часть ниже него:
  // это только настройка запроса, сам шрам ничего не разрушает.
  CHECK(nd::body::part_destroyed(state.body, state.health, state.scars, 2,
                                 nd::body::kLayerDestroyedIntegrity,
                                 nd::body::kScarMaxPenalty + 0.1f));

  // Ампутация: severed-рана даёт эффективность 0 и отнимает функцию.
  nd::body::BodyState amputated = make_state(plan);
  const auto severed =
      system.apply_damage(amputated, make_damage(2, nd::WoundType::Cut, 150.0f, 1.0f, 5));
  REQUIRE(severed.applied);
  REQUIRE(nd::body::part_detached(amputated.body, amputated.health, 2));
  CHECK(nd::body::part_efficiency(amputated.body, amputated.health, amputated.scars, 2) == 0.0f);
  CHECK(nd::body::part_destroyed(amputated.body, amputated.health, amputated.scars, 2));
  CHECK((nd::body::effective_functions(amputated.body, amputated.health, amputated.scars) &
         bit(nd::BodyFunction::Grip)) == 0u);
  CHECK(nd::body::function_count(amputated.body, amputated.health, amputated.scars,
                                 nd::BodyFunction::Grip) == 0);

  // Некроз: все слои части разрушены — эффективность 0, функция потеряна.
  nd::body::BodyState necrotic = make_state(plan);
  nd::BodyPart* arm = nd::body::find_part(necrotic.body, 2);
  REQUIRE(arm != nullptr);
  for (std::size_t i = 0; i < arm->tissue_count; ++i) {
    arm->tissues[i].integrity = 0.0f;
  }
  CHECK(nd::body::part_destroyed(necrotic.body, necrotic.health, 2));
  CHECK(nd::body::part_efficiency(necrotic.body, necrotic.health, necrotic.scars, 2) == 0.0f);
  CHECK(nd::body::part_destroyed(necrotic.body, necrotic.health, necrotic.scars, 2));
  CHECK((nd::body::effective_functions(necrotic.body, necrotic.health, necrotic.scars) &
         bit(nd::BodyFunction::Grip)) == 0u);
  CHECK(nd::body::function_count(necrotic.body, necrotic.health, necrotic.scars,
                                 nd::BodyFunction::Grip) == 0);

  // Закрытие раны на уже разрушенной (некротической) части не «оживляет» её:
  // восстановление integrity пропускается, шрам добавляется, эффективность
  // остаётся 0 — некроз остаётся полной потерей функции.
  nd::body::BodyState necrotic_closed = make_state(plan);
  nd::BodyPart* dead_arm = nd::body::find_part(necrotic_closed.body, 2);
  REQUIRE(dead_arm != nullptr);
  for (std::size_t i = 0; i < dead_arm->tissue_count; ++i) {
    dead_arm->tissues[i].integrity = 0.0f;
  }
  REQUIRE(system
              .apply_damage(necrotic_closed,
                            make_damage(2, nd::WoundType::Cut, 60.0f, 0.55f, nd::kNoTissueLayer))
              .applied);
  REQUIRE(necrotic_closed.health.wounds.size() == 1);
  necrotic_closed.health.wounds[0].bleeding = 0.0f;
  necrotic_closed.health.wounds[0].size = 0.0f;
  necrotic_closed.health.wounds[0].infection = 0.2f;
  CHECK(nd::body::close_wound(necrotic_closed, 0));
  CHECK(necrotic_closed.health.wounds.empty());
  REQUIRE(necrotic_closed.scars.size() == 1);
  CHECK(nd::body::part_destroyed(necrotic_closed.body, necrotic_closed.health, 2));
  CHECK(nd::body::part_efficiency(necrotic_closed.body, necrotic_closed.health,
                                  necrotic_closed.scars, 2) == 0.0f);
}

TEST_CASE("scar: external wound push does not drop other wound origin", "[entities][body][scar]") {
  // Интеграционный сценарий: у раны уже есть снимок, medical::amputate делает
  // health.wounds.push_back в обход BodyState. Размеры расходятся — снимок
  // чужой раны обязан пережить это (сопоставление по ключу, не по индексу).
  const nd::BodyPlanDef plan = thick_tissue_plan(true); // две руки
  nd::body::HealthSystem system;

  nd::body::BodyState control = make_state(plan);
  REQUIRE(system
              .apply_damage(control,
                            make_damage(2, nd::WoundType::Cut, 60.0f, 0.55f, nd::kNoTissueLayer))
              .applied);
  REQUIRE(system.stop_bleeding(control) >= 1);
  const nd::body::HealOutcome control_healed = system.heal(control);
  REQUIRE(control_healed.closed == 1);
  REQUIRE(control_healed.new_scars == 1);
  REQUIRE(control.scars.size() == 1);

  nd::body::BodyState state = make_state(plan);
  const auto hit = system.apply_damage(
      state, make_damage(2, nd::WoundType::Cut, 60.0f, 0.55f, nd::kNoTissueLayer));
  REQUIRE(hit.applied);
  REQUIRE(state.wound_origins.size() == 1);
  // Медицинская эрозия обнулила геометрию раны до заживления.
  state.health.wounds[hit.wound_index].depth = 0.0f;
  state.health.wounds[hit.wound_index].size = 0.0f;
  state.health.wounds[hit.wound_index].bleeding = 0.0f;

  // Внешний push (как medical::amputate): новая severed-рана на другой руке.
  nd::Wound external;
  external.type = nd::WoundType::Cut;
  external.part = 3;
  external.depth = 0.1f;
  external.size = 0.1f;
  external.created_tick = 7;
  external.tissue_layer = 5;
  external.severed = true;
  state.health.wounds.push_back(external);
  REQUIRE(state.health.wounds.size() == 2);
  REQUIRE(state.wound_origins.size() == 1); // рассинхрон размера — не clear

  const nd::body::HealOutcome healed = system.heal(state);
  CHECK(healed.closed == 1); // глубокая рана руки 2; severed-рана руки 3 не закрывается
  CHECK(healed.deferred == 0);
  CHECK(healed.new_scars == 1);
  CHECK(healed.worsened_scars == 0);
  REQUIRE(state.health.wounds.size() == 1);
  CHECK(state.health.wounds[0].part == 3);
  CHECK(state.health.wounds[0].severed);
  REQUIRE(state.scars.size() == 1);
  // Шрам от эродированной раны сохранён по снимку: те же глубина/слой/слой.
  CHECK(state.scars[0].part == 2);
  CHECK(state.scars[0].tissue_layer == control.scars[0].tissue_layer);
  CHECK(std::fabs(state.scars[0].severity - control.scars[0].severity) < 1e-6f);
  // Снимок закрытой раны убран, состояние снова согласовано.
  CHECK(state.wound_origins.empty());
}

TEST_CASE("scar: merge into max_wounds slot keeps origin geometry", "[entities][body][scar]") {
  // max_wounds == 1: вторая рана вливается в существующий слот. После
  // медицинской эрозии слот хранит геометрию только входящей раны; снимок
  // обязан сохранить максимум с геометрией на момент первого ранения.
  const nd::BodyPlanDef plan = thick_tissue_plan();
  nd::body::HealthParams params;
  params.max_wounds = 1;
  nd::body::HealthSystem system(params);

  nd::body::BodyState control = make_state(plan);
  REQUIRE(system
              .apply_damage(control,
                            make_damage(2, nd::WoundType::Cut, 60.0f, 0.55f, nd::kNoTissueLayer))
              .applied);
  REQUIRE(system.stop_bleeding(control) >= 1);
  REQUIRE(system.heal(control).new_scars == 1);
  REQUIRE(control.scars.size() == 1);

  nd::body::BodyState state = make_state(plan);
  const auto first = system.apply_damage(
      state, make_damage(2, nd::WoundType::Cut, 60.0f, 0.55f, nd::kNoTissueLayer));
  REQUIRE(first.applied);
  REQUIRE(state.wound_origins.size() == 1);
  REQUIRE(state.wound_origins[0].captured);
  // Эрозия глубины/ширины до нуля.
  state.health.wounds[0].depth = 0.0f;
  state.health.wounds[0].size = 0.0f;
  state.health.wounds[0].bleeding = 0.0f;

  // Вторая, более слабая рана другого типа вливается в слот 0: текущая
  // геометрия слота ниже порога шрама, а снимок должен помнить первую.
  const auto second =
      system.apply_damage(state, make_damage(2, nd::WoundType::Stab, 30.0f, 0.2f, 3));
  REQUIRE(second.applied);
  REQUIRE(second.wound_index == 0);
  REQUIRE(state.health.wounds.size() == 1);
  REQUIRE(state.wound_origins.size() == 1);
  CHECK(state.wound_origins[0].captured);

  REQUIRE(system.stop_bleeding(state) >= 1);
  const nd::body::HealOutcome healed = system.heal(state);
  CHECK(healed.closed == 1);
  CHECK(healed.new_scars == 1);
  CHECK(healed.worsened_scars == 0);
  CHECK(state.health.wounds.empty());
  REQUIRE(state.scars.size() == 1);
  CHECK(state.scars[0].part == 2);
  CHECK(state.scars[0].tissue_layer == control.scars[0].tissue_layer);
  CHECK(std::fabs(state.scars[0].severity - control.scars[0].severity) < 1e-6f);
  CHECK(state.scars[0].source == nd::WoundType::Stab); // тип слитой раны
}

TEST_CASE("scar: missing origins (save/load) fall back to current geometry",
          "[entities][body][scar]") {
  const nd::BodyPlanDef plan = thick_tissue_plan();
  nd::body::HealthSystem system;

  nd::body::BodyState control = make_state(plan);
  REQUIRE(system
              .apply_damage(control,
                            make_damage(2, nd::WoundType::Cut, 60.0f, 0.55f, nd::kNoTissueLayer))
              .applied);
  REQUIRE(system.stop_bleeding(control) >= 1);
  REQUIRE(system.heal(control).new_scars == 1);
  REQUIRE(control.scars.size() == 1);

  // Сейв не хранит sidecar-снимки: после загрузки origins пуст, а рана есть.
  nd::body::BodyState loaded = make_state(plan);
  REQUIRE(system
              .apply_damage(loaded,
                            make_damage(2, nd::WoundType::Cut, 60.0f, 0.55f, nd::kNoTissueLayer))
              .applied);
  REQUIRE(system.stop_bleeding(loaded) >= 1);
  loaded.wound_origins.clear();
  REQUIRE(loaded.wound_origins.empty());

  const nd::body::HealOutcome healed = system.heal(loaded);
  CHECK(healed.closed == 1);
  CHECK(healed.new_scars == 1);
  CHECK(loaded.health.wounds.empty());
  REQUIRE(loaded.scars.size() == 1);
  CHECK(loaded.scars[0].part == 2);
  CHECK(std::fabs(loaded.scars[0].severity - control.scars[0].severity) < 1e-6f);

  // Повторный heal шрам не удаляет и не уменьшает (шрам постоянный).
  const float severity = loaded.scars[0].severity;
  const std::uint8_t layer = loaded.scars[0].tissue_layer;
  const nd::body::HealOutcome again = system.heal(loaded);
  CHECK(again.closed == 0);
  CHECK(again.new_scars == 0);
  CHECK(again.worsened_scars == 0);
  REQUIRE(loaded.scars.size() == 1);
  CHECK(loaded.scars[0].part == 2);
  CHECK(loaded.scars[0].permanent);
  CHECK(loaded.scars[0].severity == severity);
  CHECK(loaded.scars[0].tissue_layer == layer);
  CHECK_FALSE(loaded.dead);
}

TEST_CASE("close_wound: closes one mature wound, compacts origins, restores tissues",
          "[entities][body][scar]") {
  const nd::BodyPlanDef plan =
      limb_plan(bit(nd::BodyFunction::Grip), bit(nd::BodyFunction::Grip), 0.01f);
  nd::body::HealthSystem system;
  nd::body::BodyState state = make_state(plan);

  REQUIRE(
      system
          .apply_damage(state, make_damage(2, nd::WoundType::Cut, 60.0f, 0.55f, nd::kNoTissueLayer))
          .applied);
  REQUIRE(
      system
          .apply_damage(state, make_damage(3, nd::WoundType::Cut, 60.0f, 0.55f, nd::kNoTissueLayer))
          .applied);
  REQUIRE(state.health.wounds.size() == 2);
  REQUIRE(state.wound_origins.size() == 2);
  REQUIRE(state.wound_origins[0].captured);
  REQUIRE(state.wound_origins[1].captured);
  REQUIRE(state.wound_origins[0].part == 2);
  REQUIRE(state.wound_origins[1].part == 3);
  const std::uint8_t origin_layer_first = state.wound_origins[0].tissue_layer;
  REQUIRE(system.stop_bleeding(state) >= 2);

  // Медицинская эрозия: depth/size обнулены, инфекция 0.2 — раны созрели.
  for (nd::Wound& wound : state.health.wounds) {
    wound.depth = 0.0f;
    wound.size = 0.0f;
    wound.bleeding = 0.0f;
    wound.infection = 0.2f;
  }

  // Закрывается ровно одна рана (первая): вторая остаётся открытой.
  CHECK(nd::body::close_wound(state, 0));
  REQUIRE(state.health.wounds.size() == 1);
  CHECK(state.health.wounds[0].part == 3);
  // Снимок закрытой раны удалён; снимок второй компактизирован и цел.
  REQUIRE(state.wound_origins.size() == 1);
  CHECK(state.wound_origins[0].captured);
  CHECK(state.wound_origins[0].part == 3);
  CHECK(state.wound_origins[0].created_tick == state.health.wounds[0].created_tick);
  CHECK(state.wound_origins[0].match_index == nd::body::kInvalidWoundIndex);
  REQUIRE(state.scars.size() == 1);
  CHECK(state.scars[0].part == 2);
  CHECK(state.scars[0].tissue_layer == origin_layer_first);
  CHECK(state.scars[0].severity == nd::body::kScarMaxPenalty);

  // Ткани части 2 восстановлены закрытием раны: шрам есть, некроза нет.
  const nd::BodyPart* limb_two = nd::body::find_part(state.body, 2);
  REQUIRE(limb_two != nullptr);
  for (std::size_t i = 0; i < limb_two->tissue_count; ++i) {
    CHECK(limb_two->tissues[i].integrity == 1.0f);
  }
  CHECK_FALSE(nd::body::part_destroyed(state.body, state.health, 2));

  // Вторая созревшая рана закрывается следующим вызовом; снимков не остаётся.
  CHECK(nd::body::close_wound(state, 0));
  CHECK(state.health.wounds.empty());
  CHECK(state.wound_origins.empty());
  REQUIRE(state.scars.size() == 2);
  CHECK(state.scars[1].part == 3);
  CHECK(state.scars[1].severity == nd::body::kScarMaxPenalty);

  // Индекс вне диапазона — false, состояние не меняется.
  CHECK_FALSE(nd::body::close_wound(state, 0));
  CHECK_FALSE(nd::body::close_wound(state, 99));
  REQUIRE(state.scars.size() == 2);
}

TEST_CASE("close_wound: immature wound, severed and dead body are rejected",
          "[entities][body][scar]") {
  const nd::BodyPlanDef plan = limb_plan(bit(nd::BodyFunction::Grip), 0, 0.01f);
  nd::body::HealthSystem system;
  nd::body::BodyState state = make_state(plan);

  REQUIRE(
      system
          .apply_damage(state, make_damage(2, nd::WoundType::Cut, 60.0f, 0.55f, nd::kNoTissueLayer))
          .applied);
  REQUIRE(state.health.wounds.size() == 1);
  REQUIRE(state.wound_origins.size() == 1);
  REQUIRE(state.wound_origins[0].captured);

  // Кровь ещё течёт, size > closed_wound_size_m — не созрела.
  CHECK_FALSE(nd::body::close_wound(state, 0));
  CHECK(state.health.wounds.size() == 1);
  CHECK(state.wound_origins.size() == 1);
  CHECK(state.scars.empty());

  // Кровь остановлена, но size ещё выше closed_wound_size_m.
  REQUIRE(system.stop_bleeding(state) >= 1);
  CHECK_FALSE(nd::body::close_wound(state, 0));
  CHECK(state.health.wounds.size() == 1);

  // Size обнулён, но инфекция на пороге heal_max_infection (0.5) — не < 0.5.
  state.health.wounds[0].size = 0.0f;
  state.health.wounds[0].infection = 0.5f;
  CHECK_FALSE(nd::body::close_wound(state, 0));
  CHECK(state.health.wounds.size() == 1);
  CHECK(state.scars.empty());

  // Инфекция ниже порога, но кровотечение снова выше min_bleeding.
  state.health.wounds[0].infection = 0.2f;
  state.health.wounds[0].bleeding = 1.0e-3f;
  CHECK_FALSE(nd::body::close_wound(state, 0));
  CHECK(state.health.wounds.size() == 1);

  // Мёртвое тело: close_wound — no-op false.
  state.health.wounds[0].bleeding = 0.0f;
  nd::body::BodyState dead = make_state(plan);
  REQUIRE(
      system
          .apply_damage(dead, make_damage(2, nd::WoundType::Cut, 60.0f, 0.55f, nd::kNoTissueLayer))
          .applied);
  REQUIRE(system.stop_bleeding(dead) >= 1);
  dead.health.wounds[0].size = 0.0f;
  dead.health.wounds[0].infection = 0.2f;
  dead.dead = true;
  CHECK_FALSE(nd::body::close_wound(dead, 0));
  CHECK(dead.health.wounds.size() == 1);
  CHECK(dead.scars.empty());

  // Живое тело с теми же условиями закрывает рану.
  CHECK(nd::body::close_wound(state, 0));
  CHECK(state.health.wounds.empty());
  REQUIRE(state.scars.size() == 1);
  CHECK(state.scars[0].part == 2);

  // Severed-рана (ампутация) не закрывается даже при прочих созревших полях.
  nd::body::BodyState severed_state = make_state(plan);
  nd::Wound severed;
  severed.type = nd::WoundType::Cut;
  severed.part = 2;
  severed.depth = 0.1f;
  severed.size = 0.0f;
  severed.bleeding = 0.0f;
  severed.infection = 0.0f;
  severed.created_tick = 9;
  severed.tissue_layer = 5;
  severed.severed = true;
  severed_state.health.wounds.push_back(severed);
  CHECK_FALSE(nd::body::close_wound(severed_state, 0));
  CHECK(severed_state.health.wounds.size() == 1);
  CHECK(severed_state.scars.empty());
}

TEST_CASE("close_wound: eroded deep wound keeps origin layer and severity",
          "[entities][body][scar]") {
  // §7 Body: глубокая резаная рана (depth 0.8×size части, size 0.4×size
  // части) после медицинской эрозии (depth/size обнулены, bleeding остановлен,
  // infection 0.2): close_wound создаёт ровно 1 шрам с part/tissue_layer
  // исходной раны и severity по снимку (не 0), хотя текущая геометрия — нули.
  const nd::BodyPlanDef plan = limb_plan(bit(nd::BodyFunction::Grip), 0, 0.02f);
  nd::body::HealthSystem system;
  nd::body::BodyState state = make_state(plan);

  const auto hit = system.apply_damage(
      state, make_damage(2, nd::WoundType::Cut, 100.0f, 0.8f, nd::kNoTissueLayer));
  REQUIRE(hit.applied);
  REQUIRE(hit.wound_index == 0);
  REQUIRE(state.health.wounds.size() == 1);
  const nd::Wound& wound = state.health.wounds[0];
  CHECK_FALSE(wound.severed);
  // depth = 0.8 × size части (0.08 м), size = 0.4 × size части (0.04 м).
  CHECK(std::fabs(wound.depth - 0.08f) < 1e-6f);
  CHECK(std::fabs(wound.size - 0.04f) < 1e-6f);
  const std::uint8_t origin_layer = wound.tissue_layer;
  CHECK(origin_layer != nd::kNoTissueLayer);
  CHECK(origin_layer != 5); // не структурный слой: шрам решает доля depth/size
  REQUIRE(state.wound_origins.size() == 1);
  CHECK(state.wound_origins[0].captured);
  REQUIRE(system.stop_bleeding(state) >= 1);

  // Медицинская эрозия обнулила depth/size; кровь остановлена, infection 0.2.
  state.health.wounds[0].depth = 0.0f;
  state.health.wounds[0].size = 0.0f;
  state.health.wounds[0].bleeding = 0.0f;
  state.health.wounds[0].infection = 0.2f;

  // Контроль: по текущей (эродированной) геометрии шрама не было бы.
  CHECK_FALSE(nd::body::leaves_scar(state.body, state.health.wounds[0], {}));

  CHECK(nd::body::close_wound(state, 0));
  CHECK(state.health.wounds.empty());
  CHECK(state.wound_origins.empty());
  REQUIRE(state.scars.size() == 1);
  const nd::body::Scar& scar = state.scars[0];
  CHECK(scar.part == 2);
  CHECK(scar.permanent);
  CHECK(scar.source == nd::WoundType::Cut);
  CHECK(scar.tissue_layer == origin_layer);
  CHECK(scar.severity > 0.0f);
  CHECK(scar.severity == nd::body::kScarMaxPenalty);
  // Заживление восстановило integrity задетых слоёв (0..origin_layer):
  // часть жива, некроза нет — эффективность 0.5 от шрама, а не 0.
  const nd::BodyPart* limb = nd::body::find_part(state.body, 2);
  REQUIRE(limb != nullptr);
  for (std::size_t i = 0; i < limb->tissue_count; ++i) {
    CHECK(limb->tissues[i].integrity == 1.0f);
  }
  CHECK_FALSE(nd::body::part_destroyed(state.body, state.health, 2));
  CHECK(nd::body::part_efficiency(state.body, state.health, state.scars, 2) == 0.5f);
}

TEST_CASE("close_wound: amputate-style push keeps captured origin of other wound",
          "[entities][body][scar]") {
  // §7 Body / ADR-0017: медицинский amputate добавляет severed-рану внешним
  // push. Снимки остальных ран не сбрасываются; недостающий снимок severed-
  // раны трактуется как captured=false; close_wound закрывает старую рану по
  // origin и компактизирует wound_origins.
  const nd::BodyPlanDef plan =
      limb_plan(bit(nd::BodyFunction::Grip), bit(nd::BodyFunction::Grip), 0.01f);
  nd::body::HealthSystem system;

  nd::body::BodyState control = make_state(plan);
  REQUIRE(system
              .apply_damage(control,
                            make_damage(2, nd::WoundType::Cut, 60.0f, 0.55f, nd::kNoTissueLayer))
              .applied);
  REQUIRE(system.stop_bleeding(control) >= 1);
  const nd::body::HealOutcome control_healed = system.heal(control);
  REQUIRE(control_healed.closed == 1);
  REQUIRE(control_healed.new_scars == 1);
  REQUIRE(control.scars.size() == 1);

  nd::body::BodyState state = make_state(plan);
  const auto hit = system.apply_damage(
      state, make_damage(2, nd::WoundType::Cut, 60.0f, 0.55f, nd::kNoTissueLayer));
  REQUIRE(hit.applied);
  REQUIRE(state.wound_origins.size() == 1);
  REQUIRE(state.wound_origins[0].captured);
  state.health.wounds[hit.wound_index].depth = 0.0f;
  state.health.wounds[hit.wound_index].size = 0.0f;
  state.health.wounds[hit.wound_index].bleeding = 0.0f;
  state.health.wounds[hit.wound_index].infection = 0.2f;

  // Внешний push, как medical::amputate: severed-рана на другой конечности без
  // снимка (captured=false по умолчанию).
  nd::Wound external;
  external.type = nd::WoundType::Cut;
  external.part = 3;
  external.depth = 0.1f;
  external.size = 0.1f;
  external.bleeding = 0.0f;
  external.pain = 0.7f;
  external.infection = 0.0f;
  external.created_tick = 7;
  external.tissue_layer = 5;
  external.severed = true;
  external.nerve_damage = 1.0f;
  state.health.wounds.push_back(external);
  REQUIRE(state.health.wounds.size() == 2);
  REQUIRE(state.wound_origins.size() == 1); // чужой снимок не сброшен/не добавлен

  // Severed-рана не закрывается: индекс 1 (часть 3) — false, no-op.
  CHECK_FALSE(nd::body::close_wound(state, 1));
  CHECK(state.health.wounds.size() == 2);
  CHECK(state.scars.empty());

  // Старая созревшая рана части 2 закрывается по снимку.
  CHECK(nd::body::close_wound(state, 0));
  REQUIRE(state.health.wounds.size() == 1);
  CHECK(state.health.wounds[0].part == 3);
  CHECK(state.health.wounds[0].severed);
  CHECK(state.wound_origins.empty()); // снимок закрытой раны удалён; severed — captured=false
  REQUIRE(state.scars.size() == 1);
  CHECK(state.scars[0].part == 2);
  CHECK(state.scars[0].tissue_layer == control.scars[0].tissue_layer);
  CHECK(std::fabs(state.scars[0].severity - control.scars[0].severity) < 1e-6f);
  CHECK(nd::body::part_detached(state.body, state.health, 3));

  // Повторный close_wound по индексу severed-раны — снова false, состояние цело.
  CHECK_FALSE(nd::body::close_wound(state, 0));
  CHECK(state.health.wounds.size() == 1);
  CHECK(state.wound_origins.empty());
  CHECK(state.scars.size() == 1);
}

TEST_CASE("scar: two deep scars cap at 0.5 and keep grip and movement", "[entities][body][scar]") {
  // §7 Body: два глубоких шрама на одной части дают part_efficiency == 0.5
  // (кап scar_max_penalty01 = 0.5), effective_functions/function_count для
  // Grip и Movement не теряют функцию. Раны закрываются close_wound после
  // эрозии, integrity восстанавливается заживлением (без ручного сброса).
  const nd::BodyPlanDef plan =
      limb_plan(bit(nd::BodyFunction::Grip), bit(nd::BodyFunction::Movement), 0.01f);
  nd::body::HealthSystem system;
  nd::body::BodyState state = make_state(plan);

  for (int round = 0; round < 2; ++round) {
    for (const nd::BodyPartId limb : std::array<nd::BodyPartId, 2>{2, 3}) {
      const auto hit = system.apply_damage(
          state, make_damage(limb, nd::WoundType::Cut, 60.0f, 0.55f, nd::kNoTissueLayer));
      REQUIRE(hit.applied);
      REQUIRE(hit.wound_index < state.health.wounds.size());
      nd::Wound& wound = state.health.wounds[hit.wound_index];
      // Медицинская эрозия до зрелости: depth/size обнулены, кровь
      // остановлена, инфекция 0.2 (< heal_max_infection).
      wound.depth = 0.0f;
      wound.size = 0.0f;
      wound.bleeding = 0.0f;
      wound.infection = 0.2f;
      REQUIRE(nd::body::close_wound(state, hit.wound_index));
      REQUIRE(state.health.wounds.empty());
    }
  }

  REQUIRE(state.scars.size() == 2);
  for (const nd::BodyPartId limb : std::array<nd::BodyPartId, 2>{2, 3}) {
    CHECK(nd::body::part_efficiency(state.body, state.health, state.scars, limb) == 0.5f);
    CHECK(nd::body::part_efficiency(state.body, state.health, state.scars, limb) ==
          1.0f - nd::body::kScarMaxPenalty);
    CHECK_FALSE(nd::body::part_detached(state.body, state.health, limb));
    CHECK_FALSE(nd::body::part_destroyed(state.body, state.health, limb));
    CHECK_FALSE(nd::body::part_destroyed(state.body, state.health, state.scars, limb));
  }

  const std::uint32_t with_scars =
      nd::body::effective_functions(state.body, state.health, state.scars);
  CHECK((with_scars & bit(nd::BodyFunction::Grip)) != 0u);
  CHECK((with_scars & bit(nd::BodyFunction::Movement)) != 0u);
  CHECK(nd::body::function_count(state.body, state.health, state.scars, nd::BodyFunction::Grip) ==
        1);
  CHECK(nd::body::function_count(state.body, state.health, state.scars,
                                 nd::BodyFunction::Movement) == 1);
  CHECK(nd::body::function_count(state.body, state.health, nd::BodyFunction::Grip) == 1);
  CHECK(nd::body::function_count(state.body, state.health, nd::BodyFunction::Movement) == 1);
  CHECK(system.death_cause(state.body, state.health) == nd::body::DeathCause::None);
  CHECK_FALSE(state.dead);
}
