// tests/entities/body/test_body.cpp — тесты задачи M5-BODY-01.
//
// Зона: tests/entities/body/** (AGENTS.md §2).
//
// Что проверяем:
//   * humanoid: 20+ частей, parent-иерархия, 6 слоёв fast path, capacity 8,
//     относительные ткани (3 слоя, сортировка по order), vital-органы;
//   * порез кожи: рана в слое 0, bleeding/pain > 0;
//   * отделение пальца: severed/nerve_damage, функция Grip уменьшается на 1;
//   * перелом (тупая рана до кости) и артериальное кровотечение;
//   * кровопотеря до смерти (BloodLoss), смерть органа и мозга;
//   * лечение: stop_bleeding стабилизирует blood;
//   * OOB tissue_layer и неизвестная часть — no-op без изменения Health;
//   * 1000 тел × 10k тиков: 0 аллокаций в тике, p95 < 1.0 мс на тик в
//     Release (NDEBUG) — бюджет «Раны, кровотечение, медицина» из
//     docs/PERFORMANCE.md §2; в Debug действует отдельный расслабленный порог
//     20 мс, и это явно печатается в выводе (бюджет 1.0 мс доказан только
//     Release-логом); у каждого тела открытая рана, половина тел несёт
//     постоянный шрам (M43-BODY-01/M47-BODY-01: тик с открытыми ранами и
//     шрамами).

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <new>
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

// Счётчик аллокаций только на время перф-прогона. Вне цикла флаг выключен,
// поэтому Catch2/CHECK/REQUIRE могут свободно аллоцировать.
bool g_count_allocations = false;
std::size_t g_allocation_count = 0;

constexpr std::uint32_t bit(nd::BodyFunction function) noexcept {
  return static_cast<std::uint32_t>(function);
}

// Толщины стандартного humanoid fast path как доли relative_size: для торса
// 0.45 они дают ровно data/bodies/humanoid.json (2/5/30/2/2/20 мм).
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

nd::BodyPlanDef humanoid_plan() {
  using nd::BodyFunction;
  using nd::BodyPartDef;

  nd::BodyPlanDef plan;
  plan.id = 7;
  plan.key = "body:test_humanoid";

  const std::uint32_t grip = bit(BodyFunction::Grip);
  const std::uint32_t movement = bit(BodyFunction::Movement);
  const std::uint32_t standing = bit(BodyFunction::Standing);

  plan.parts.push_back(
      part(1, 0, 0.45f, bit(BodyFunction::Circulation) | bit(BodyFunction::Digestion), true));
  plan.parts.push_back(part(2, 1, 0.08f,
                            bit(BodyFunction::Sight) | bit(BodyFunction::Hearing) |
                                bit(BodyFunction::Breathing) | bit(BodyFunction::Speech),
                            true));
  plan.parts.push_back(part(3, 2, 0.03f, bit(BodyFunction::Speech), true));
  plan.parts.push_back(part(4, 2, 0.005f, bit(BodyFunction::Sight), false));
  plan.parts.push_back(part(5, 2, 0.005f, bit(BodyFunction::Sight), false));
  plan.parts.push_back(part(6, 1, 0.07f, movement, false));
  plan.parts.push_back(part(7, 1, 0.07f, movement, false));
  plan.parts.push_back(part(8, 6, 0.03f, grip, false));
  plan.parts.push_back(part(9, 7, 0.03f, grip, false));
  plan.parts.push_back(part(10, 8, 0.005f, grip, false));
  plan.parts.push_back(part(11, 8, 0.005f, grip, false));
  plan.parts.push_back(part(12, 9, 0.005f, grip, false));
  plan.parts.push_back(part(13, 9, 0.005f, grip, false));
  plan.parts.push_back(part(14, 1, 0.12f, standing | movement, false));
  plan.parts.push_back(part(15, 1, 0.12f, standing | movement, false));
  plan.parts.push_back(part(16, 14, 0.04f, standing, false));
  plan.parts.push_back(part(17, 15, 0.04f, standing, false));
  plan.parts.push_back(part(18, 1, 0.01f, bit(BodyFunction::Circulation), true));
  plan.parts.push_back(part(19, 1, 0.02f, bit(BodyFunction::Breathing), true));
  plan.parts.push_back(part(20, 1, 0.02f, bit(BodyFunction::Breathing), true));
  plan.parts.push_back(part(21, 1, 0.03f, bit(BodyFunction::Digestion), true));
  plan.parts.push_back(part(22, 1, 0.005f, 0, true));
  plan.parts.push_back(part(23, 1, 0.005f, 0, true));

  // Позвоночник: не fast path, а относительные ткани. Порядок в векторе
  // нарочно не совпадает с order — фабрика обязана отсортировать снаружи внутрь.
  BodyPartDef spine = part(24, 1, 0.05f, movement, true);
  spine.has_fast_tissues = false;
  nd::TissueTemplateRef bone;
  bone.order = 2;
  bone.thickness_relative = 0.1f;
  nd::TissueTemplateRef skin;
  skin.order = 0;
  skin.thickness_relative = 0.01f;
  nd::TissueTemplateRef muscle;
  muscle.order = 1;
  muscle.thickness_relative = 0.05f;
  spine.tissues.push_back(bone);
  spine.tissues.push_back(skin);
  spine.tissues.push_back(muscle);
  plan.parts.push_back(spine);

  return plan;
}

const nd::BodyPlanDef& plan() {
  static const nd::BodyPlanDef instance = humanoid_plan();
  return instance;
}

nd::body::BodyState make_state() {
  nd::body::BodyState state;
  state.body = nd::body::build_body(plan());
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

} // namespace

// --- глобальные замены new/delete: нужны только для счёта аллокаций в тике.
void* operator new(std::size_t size) {
  if (g_count_allocations) {
    ++g_allocation_count;
  }
  void* memory = std::malloc(size == 0 ? 1 : size);
  if (memory == nullptr) {
    throw std::bad_alloc();
  }
  return memory;
}

void operator delete(void* memory) noexcept {
  std::free(memory);
}

void operator delete(void* memory, std::size_t) noexcept {
  std::free(memory);
}

void* operator new[](std::size_t size) {
  return ::operator new(size);
}

void operator delete[](void* memory) noexcept {
  ::operator delete(memory);
}

void operator delete[](void* memory, std::size_t) noexcept {
  ::operator delete(memory);
}

TEST_CASE("body: humanoid has 20+ parts, tissue capacity and vital organs", "[entities][body]") {
  using namespace nd;

  nd::body::BodyBuildReport report;
  const Body body = nd::body::build_body(plan(), &report);

  REQUIRE(report.ok);
  CHECK(report.parts >= 20);
  CHECK(body.parts.size() == 24);
  CHECK(body.parts.size() == report.parts);
  CHECK(body.plan == plan().id);

  int vital = 0;
  for (const BodyPart& part : body.parts) {
    CHECK(part.tissues.size() == kMaxTissueLayers);
    if (part.vital) {
      ++vital;
    }
    if (part.parent != 0) {
      REQUIRE(nd::body::find_part(body, part.parent) != nullptr);
    }
  }
  CHECK(vital >= 7);

  const BodyPart* hand = nd::body::find_part(body, 8);
  REQUIRE(hand != nullptr);
  CHECK(hand->tissue_count == kDefaultTissueLayerCount);
  CHECK(hand->functions == bit(BodyFunction::Grip));
  for (std::size_t i = 0; i < kDefaultTissueLayerCount; ++i) {
    CHECK(hand->tissues[i].thickness_m > 0.0f);
    CHECK(hand->tissues[i].integrity > 0.99f);
  }
  // За живым префиксом ёмкость остаётся неинициализированной по толщине.
  CHECK(hand->tissues[6].thickness_m == 0.0f);

  const BodyPart* spine = nd::body::find_part(body, 24);
  REQUIRE(spine != nullptr);
  CHECK(spine->tissue_count == 3);
  CHECK(spine->tissues[0].thickness_m > 0.0f);
  CHECK(spine->tissues[0].thickness_m < spine->tissues[2].thickness_m);
  // order 0/1/2 из .01/.05/.1 при relative_size 0.05: 0.5/2.5/5 мм.
  CHECK(std::fabs(spine->tissues[2].thickness_m - 0.005f) < 1e-6f);
  CHECK(spine->tissues[3].thickness_m == 0.0f);

  CHECK(nd::body::find_part(body, 999) == nullptr);
  CHECK(nd::body::find_part_index(body, 999) == nd::body::kInvalidPartIndex);
  CHECK(nd::body::find_part_index(body, 10) != nd::body::kInvalidPartIndex);
}

TEST_CASE("health: skin cut bleeds and hurts", "[entities][body]") {
  nd::body::HealthSystem system;
  nd::body::BodyState state = make_state();

  const auto outcome =
      system.apply_damage(state, make_damage(8, nd::WoundType::Cut, 20.0f, 0.01f, 0));
  REQUIRE(outcome.applied);
  CHECK(outcome.reject == nd::body::DamageReject::None);
  REQUIRE(outcome.wound_index < state.health.wounds.size());

  const nd::Wound& wound = state.health.wounds[outcome.wound_index];
  CHECK(wound.part == 8);
  CHECK(wound.type == nd::WoundType::Cut);
  CHECK(wound.tissue_layer == 0);
  CHECK(wound.depth > 0.0f);
  CHECK(wound.size > 0.0f);
  CHECK(wound.bleeding > 0.0f);
  CHECK(wound.pain > 0.0f);
  CHECK_FALSE(wound.severed);
  CHECK_FALSE(wound.arterial);
  CHECK(state.health.pain > 0.0f);
  CHECK(state.health.consciousness <= 1.0f);

  const float blood_before = state.health.blood;
  for (int i = 0; i < 100; ++i) {
    CHECK(system.tick(state));
  }
  CHECK(state.health.blood < blood_before);
  CHECK_FALSE(state.dead);
}

TEST_CASE("health: severed finger costs one grip", "[entities][body]") {
  nd::body::HealthSystem system;
  nd::body::BodyState state = make_state();

  const int grip_before =
      nd::body::function_count(state.body, state.health, nd::BodyFunction::Grip);
  REQUIRE(grip_before == 6);

  const auto outcome =
      system.apply_damage(state, make_damage(10, nd::WoundType::Cut, 150.0f, 1.0f, 5));
  REQUIRE(outcome.applied);
  REQUIRE(outcome.wound_index < state.health.wounds.size());

  const nd::Wound& wound = state.health.wounds[outcome.wound_index];
  CHECK(wound.severed);
  CHECK(wound.nerve_damage == 1.0f);
  CHECK(nd::body::part_severed(state.health, 10));
  CHECK(nd::body::part_detached(state.body, state.health, 10));

  CHECK(nd::body::function_count(state.body, state.health, nd::BodyFunction::Grip) ==
        grip_before - 1);
  // Две руки и остальные пальцы продолжают работать.
  CHECK((nd::body::effective_functions(state.body, state.health) & bit(nd::BodyFunction::Grip)) !=
        0u);

  // Повторный удар по отделённой части не создаёт новую рану.
  const auto again =
      system.apply_damage(state, make_damage(10, nd::WoundType::Cut, 150.0f, 1.0f, 5));
  CHECK_FALSE(again.applied);
  CHECK(again.reject == nd::body::DamageReject::DetachedPart);
}

TEST_CASE("health: fracture and arterial bleeding", "[entities][body]") {
  nd::body::HealthSystem system;

  {
    nd::body::BodyState state = make_state();
    const auto outcome =
        system.apply_damage(state, make_damage(14, nd::WoundType::Blunt, 120.0f, 0.9f, 5));
    REQUIRE(outcome.applied);
    CHECK(nd::body::has_fracture(state.body, state.health, 14));
    CHECK_FALSE(state.health.wounds[outcome.wound_index].severed);
    CHECK(nd::body::part_destroyed(state.body, state.health, 14));
  }

  {
    nd::body::BodyState arterial = make_state();
    const auto deep =
        system.apply_damage(arterial, make_damage(1, nd::WoundType::Cut, 60.0f, 0.5f, 2));
    REQUIRE(deep.applied);
    const nd::Wound& deep_wound = arterial.health.wounds[deep.wound_index];
    CHECK(deep_wound.arterial);
    CHECK_FALSE(deep_wound.severed);

    nd::body::BodyState shallow = make_state();
    const auto skin =
        system.apply_damage(shallow, make_damage(8, nd::WoundType::Cut, 20.0f, 0.01f, 0));
    REQUIRE(skin.applied);
    CHECK(deep_wound.bleeding > shallow.health.wounds[skin.wound_index].bleeding * 5.0f);
  }
}

TEST_CASE("health: blood loss kills, treatment stabilises", "[entities][body]") {
  nd::body::HealthSystem system;

  {
    nd::body::BodyState state = make_state();
    const auto outcome =
        system.apply_damage(state, make_damage(1, nd::WoundType::Cut, 60.0f, 0.5f, 2));
    REQUIRE(outcome.applied);
    REQUIRE_FALSE(state.dead);

    int ticks = 0;
    while (!state.dead && ticks < 4000) {
      system.tick(state);
      ++ticks;
    }
    REQUIRE(state.dead);
    CHECK(state.cause == nd::body::DeathCause::BloodLoss);
    CHECK(ticks < 4000);
    CHECK(state.health.blood <= system.params().blood_death_threshold + 1e-4f);
  }

  {
    nd::body::BodyState state = make_state();
    system.apply_damage(state, make_damage(1, nd::WoundType::Cut, 60.0f, 0.5f, 2));
    for (int i = 0; i < 40; ++i) {
      REQUIRE(system.tick(state));
    }
    const float blood = state.health.blood;
    REQUIRE(blood < 1.0f);

    const std::uint32_t treated = system.stop_bleeding(state);
    CHECK(treated >= 1);
    for (int i = 0; i < 200; ++i) {
      REQUIRE(system.tick(state));
    }
    CHECK_FALSE(state.dead);
    CHECK(std::fabs(state.health.blood - blood) < 1e-6f);
    CHECK(state.health.consciousness > 0.5f);
  }
}

TEST_CASE("health: vital organ and brain death", "[entities][body]") {
  nd::body::HealthSystem system;

  {
    nd::body::BodyState state = make_state();
    const auto outcome =
        system.apply_damage(state, make_damage(18, nd::WoundType::Cut, 200.0f, 1.0f, 2));
    REQUIRE(outcome.applied);
    CHECK(outcome.lethal);
    CHECK(state.dead);
    CHECK(state.cause == nd::body::DeathCause::VitalOrgan);
  }

  {
    nd::body::BodyState state = make_state();
    const auto outcome =
        system.apply_damage(state, make_damage(3, nd::WoundType::Cut, 200.0f, 1.0f, 2));
    REQUIRE(outcome.applied);
    CHECK(outcome.lethal);
    CHECK(state.cause == nd::body::DeathCause::Brain);
  }
}

TEST_CASE("health: OOB tissue layer is a no-op", "[entities][body]") {
  nd::body::HealthSystem system;
  nd::body::BodyState state = make_state();

  const auto bad_layer =
      system.apply_damage(state, make_damage(8, nd::WoundType::Cut, 100.0f, 1.0f, 6));
  CHECK_FALSE(bad_layer.applied);
  CHECK(bad_layer.reject == nd::body::DamageReject::BadLayer);
  CHECK(state.health.wounds.empty());
  CHECK(state.health.blood == 1.0f);
  const nd::BodyPart* hand = nd::body::find_part(state.body, 8);
  REQUIRE(hand != nullptr);
  for (std::size_t i = 0; i < hand->tissue_count; ++i) {
    CHECK(hand->tissues[i].integrity > 0.99f);
  }

  const auto huge_layer =
      system.apply_damage(state, make_damage(8, nd::WoundType::Cut, 100.0f, 1.0f, 200));
  CHECK_FALSE(huge_layer.applied);
  CHECK(huge_layer.reject == nd::body::DamageReject::BadLayer);
  CHECK(state.health.wounds.empty());

  const auto no_part =
      system.apply_damage(state, make_damage(999, nd::WoundType::Cut, 100.0f, 1.0f, 0));
  CHECK_FALSE(no_part.applied);
  CHECK(no_part.reject == nd::body::DamageReject::NoPart);
  CHECK(state.health.wounds.empty());
}

TEST_CASE("health: 1000 bodies x 10k ticks, no allocations, < 1 ms per tick", "[entities][body]") {
  constexpr int kBodies = 1000;
  constexpr int kTicks = 10000;
  constexpr int kRuns = 1;

  nd::body::HealthSystem system;

  std::vector<nd::body::BodyState> states;
  states.reserve(kBodies);
  for (int i = 0; i < kBodies; ++i) {
    nd::body::BodyState state;
    state.body = nd::body::build_body(plan());
    states.push_back(std::move(state));
  }

  // M43-BODY-01 / M47-BODY-01: у каждого тела — открытая рана (кровь
  // сворачивается естественно, heal не зовётся), у половины тел ещё и
  // постоянный шрам от закрытой глубокой раны. Тик не должен ни лечить
  // рану/шрам, ни аллоцировать под них.
  for (std::size_t i = 0; i < states.size(); ++i) {
    if (i % 2 == 0) {
      REQUIRE(system.apply_damage(states[i], make_damage(1, nd::WoundType::Cut, 60.0f, 0.5f, 2))
                  .applied);
      REQUIRE(system.stop_bleeding(states[i]) >= 1);
      const nd::body::HealOutcome healed = system.heal(states[i]);
      REQUIRE(healed.closed == 1);
      REQUIRE(healed.new_scars == 1);
      REQUIRE(states[i].scars.size() == 1);
      REQUIRE(states[i].health.wounds.empty());
    }
    // Лёгкая резаная рана ноги (часть 6, Movement): остаётся открытой все
    // 10 000 тиков, кровь сворачивается естественно, тело не умирает.
    REQUIRE(system
                .apply_damage(states[i],
                              make_damage(6, nd::WoundType::Cut, 20.0f, 0.1f, nd::kNoTissueLayer))
                .applied);
    REQUIRE(states[i].health.wounds.size() == 1);
  }

  // Вектор сэмплов выделяется до замера: в цикле тиков аллокаций быть не
  // должно, поэтому пишем по индексу, а не push_back.
  std::vector<double> samples(static_cast<std::size_t>(kRuns) * kTicks, 0.0);
  std::size_t sample_count = 0;
  bool allocations_ok = true;

  for (int run = 0; run < kRuns; ++run) {
    g_allocation_count = 0;
    g_count_allocations = true;
    for (int tick = 0; tick < kTicks; ++tick) {
      const auto start = std::chrono::steady_clock::now();
      for (nd::body::BodyState& state : states) {
        system.tick(state);
      }
      const auto finish = std::chrono::steady_clock::now();
      samples[sample_count++] = std::chrono::duration<double, std::milli>(finish - start).count();
    }
    const std::size_t allocations = g_allocation_count;
    g_count_allocations = false;
    if (allocations != 0) {
      allocations_ok = false;
    }
  }

  CHECK(allocations_ok);
  REQUIRE(sample_count == samples.size());

  std::sort(samples.begin(), samples.end());
  const double p50_ms = samples[samples.size() * 50 / 100];
  const double p95_ms = samples[samples.size() * 95 / 100];
#ifdef NDEBUG
  // docs/PERFORMANCE.md §2: «Раны, кровотечение, медицина» — 1.0 мс на тик.
  constexpr const char* kBuildConfig = "Release(NDEBUG)";
  constexpr double kBodyBudgetMs = 1.0;
  constexpr bool kDebugRelaxed = false;
#else
  // Debug-сборка не доказывает бюджет 1.0 мс: отдельный расслабленный порог
  // только для отладки, с явной пометкой в выводе.
  constexpr const char* kBuildConfig = "Debug(no-NDEBUG)";
  constexpr double kBodyBudgetMs = 20.0;
  constexpr bool kDebugRelaxed = true;
#endif
  std::printf("[body][bench] bodies=%d ticks=%d config=%s p50_ms=%.4f p95_ms=%.4f "
              "budget_ms=%.3f debug_relaxed=%s budget_source=docs/PERFORMANCE.md:38\n",
              kBodies, kTicks, kBuildConfig, p50_ms, p95_ms, kBodyBudgetMs,
              kDebugRelaxed ? "true" : "false");
  std::fflush(stdout);
  CHECK(p95_ms < kBodyBudgetMs);

  // heal(BodyState&) компактизирует снимки геометрии ран на месте: при
  // согласованном состоянии и уже существующем шраме аллокаций быть не должно.
  {
    nd::body::HealthSystem heal_system;
    nd::body::BodyState heal_state = make_state();
    REQUIRE(nd::body::add_scar(heal_state.scars, 1, 0.1f, nd::WoundType::Cut, 2));
    REQUIRE(heal_system.apply_damage(heal_state, make_damage(1, nd::WoundType::Cut, 60.0f, 0.5f, 2))
                .applied);
    REQUIRE(heal_system.stop_bleeding(heal_state) >= 1);
    g_allocation_count = 0;
    g_count_allocations = true;
    const nd::body::HealOutcome healed = heal_system.heal(heal_state);
    g_count_allocations = false;
    CHECK(healed.closed == 1);
    CHECK(g_allocation_count == 0);
    CHECK(heal_state.wound_origins.empty());
  }

  // Тик не портит тела и не плодит раны: открытая рана и шрам переживают
  // 10k тиков; половина тел дополнительно несёт постоянный шрам.
  for (std::size_t i = 0; i < states.size(); ++i) {
    const nd::body::BodyState& state = states[i];
    REQUIRE(state.body.parts.size() == 24);
    REQUIRE(state.health.wounds.size() == 1);
    CHECK(state.health.wounds[0].part == 6);
    REQUIRE_FALSE(state.dead);
    if (i % 2 == 0) {
      REQUIRE(state.scars.size() == 1);
      CHECK(state.scars[0].part == 1);
      CHECK(state.scars[0].permanent);
      CHECK(nd::body::part_efficiency(state.body, state.health, state.scars, 1) ==
            1.0f - nd::body::kScarMaxPenalty);
    } else {
      REQUIRE(state.scars.empty());
    }
  }
}
