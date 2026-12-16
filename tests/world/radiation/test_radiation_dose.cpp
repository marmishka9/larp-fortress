// tests/world/radiation/test_radiation_dose.cpp — тесты M9-RADIATION-02.
//
// Зона: tests/world/radiation/** (AGENTS.md §2). Покрытие:
//   * доза копится по мощности поля и выводится с полураспадом;
//   * личная защита и материал тайла (стена) режут мощность дозы;
//   * пороги дают стадии None/Mild/Sick/Severe/Lethal, условие и симптомы
//     (dizziness/nausea/consciousness) без ослабления чужих значений;
//   * болезнь — эпизод с гистерезисом: повторное событие только после выхода
//     дозы ниже 80% порога;
//   * 10k тайлов за шаг укладываются в 5 мс Debug.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "contracts/entities.hpp"
#include "contracts/world.hpp"
#include "radiation_system.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

constexpr nd::DefId kLead = 20;
constexpr nd::DefId kRadiationSickness = 77;

bool near(float value, float expected, float tolerance = 1.0e-3f) {
  return std::fabs(value - expected) <= tolerance;
}

// Поле без диффузии и распада, доза без выведения: одна разовая порция
// источника остаётся ровно там, куда её положили. Так дозу жителя можно
// считать точно, а сценарий выведения задаёт свой полураспад явно.
nd::RadiationOptions exact_options() {
  nd::RadiationOptions options;
  options.tick_seconds = 1.0f;
  options.diffusion = 0.0f;
  options.field_decay_per_second = 0.0f;
  options.dose_half_life_s = 0.0f;
  return options;
}

std::uint32_t count_events(const nd::RadiationSystem& radiation, nd::RadiationEventKind kind) {
  std::uint32_t count = 0;
  for (const nd::RadiationEvent& event : radiation.events()) {
    if (event.kind == kind) {
      ++count;
    }
  }
  return count;
}

} // namespace

TEST_CASE("world_radiation: dose accumulates and decays with a half-life", "[world_radiation]") {
  nd::World world;
  world.size = {8, 8, 4};

  nd::RadiationSystem radiation;
  nd::RadiationOptions options = exact_options();
  options.dose_half_life_s = 1.0f; // половина дозы за шаг 1 с
  radiation.set_options(options);

  const nd::Vec3i pos{2, 2, 2};
  const nd::EntityId actor = static_cast<nd::EntityId>(11u);
  REQUIRE(radiation.add_actor(actor, pos, 0.0f));

  // 100 единиц дозы/с на один шаг: поле 100, поглощено 100, после вывода 50.
  REQUIRE(radiation.add_source(pos, 100.0f, 1u));
  radiation.tick(world);
  REQUIRE(near(radiation.dose_rate_at(pos), 100.0f));
  REQUIRE(near(radiation.actor_dose_rate(actor), 100.0f));
  REQUIRE(near(radiation.actor_dose(actor), 50.0f));
  REQUIRE(radiation.absorbed_dose() > 0.0f);

  // Поле осталось, доза снова копится: (50 + 100) / 2 = 75.
  radiation.tick(world);
  REQUIRE(near(radiation.actor_dose(actor), 75.0f));

  // Дезактивация убирает поле: доза больше не растёт, только выводится.
  REQUIRE(radiation.decontaminate_all(world, 1.0f) == 0u);
  REQUIRE(radiation.dose_rate_at(pos) == 0.0f);
  REQUIRE(radiation.actor_dose_rate(actor) == 0.0f);
  radiation.clear_events();
  radiation.tick(world);
  REQUIRE(near(radiation.actor_dose(actor), 37.5f));
  radiation.tick(world);
  REQUIRE(near(radiation.actor_dose(actor), 18.75f));

  // Нулевая доза обнуляется, а не уходит в денормали.
  for (int i = 0; i < 64; ++i) {
    radiation.tick(world);
  }
  REQUIRE(radiation.actor_dose(actor) == 0.0f);
}

TEST_CASE("world_radiation: personal and wall shielding cut the dose rate", "[world_radiation]") {
  // --- личный костюм --------------------------------------------------------
  nd::World world;
  world.size = {8, 8, 4};

  nd::RadiationSystem radiation;
  radiation.set_options(exact_options()); // вывода дозы нет: видно чистый приток

  const nd::Vec3i pos{2, 2, 2};
  const nd::EntityId bare = static_cast<nd::EntityId>(21u);
  const nd::EntityId suited = static_cast<nd::EntityId>(22u);
  REQUIRE(radiation.add_actor(bare, pos, 0.0f));
  REQUIRE(radiation.add_actor(suited, pos, 0.5f));
  REQUIRE(radiation.add_source(pos, 100.0f, 1u));
  radiation.tick(world);

  REQUIRE(near(radiation.actor_dose(bare), 100.0f));
  REQUIRE(near(radiation.actor_dose(suited), 50.0f));
  REQUIRE(near(radiation.actor_dose_rate(bare), 100.0f));
  REQUIRE(near(radiation.actor_dose_rate(suited), 50.0f));

  // Защиту можно надеть/снять без перерегистрации жителя.
  REQUIRE(radiation.set_actor_shielding(bare, 0.75f));
  REQUIRE(near(radiation.actor_dose_rate(bare), 25.0f));
  REQUIRE(radiation.set_actor_shielding(bare, 2.0f)); // зажимается в 1.0
  REQUIRE(radiation.actor_dose_rate(bare) == 0.0f);
  REQUIRE(radiation.set_actor_shielding(bare, 0.0f));
  REQUIRE_FALSE(radiation.set_actor_shielding(static_cast<nd::EntityId>(999u), 0.5f));

  // --- стена между источником и жителем -------------------------------------
  // Одна и та же сцена в двух мирах: в одном между источником и жителем
  // свинцовая стена, в другом — воздух. Стена режет перенос поля, поэтому
  // доза жителя за ней заметно меньше.
  nd::RadiationOptions scene_options = exact_options();
  scene_options.diffusion = 0.5f;
  scene_options.field_decay_per_second = 0.15f;

  nd::World open_world;
  open_world.size = {18, 8, 8};
  nd::RadiationSystem open;
  open.set_options(scene_options);
  const nd::EntityId open_actor = static_cast<nd::EntityId>(23u);
  REQUIRE(open.add_actor(open_actor, {14, 4, 4}, 0.0f));
  REQUIRE(open.add_source({11, 4, 4}, 300.0f));
  for (int i = 0; i < 80; ++i) {
    open.tick(open_world);
  }

  nd::World walled;
  walled.size = {18, 8, 8};
  for (int y = 0; y < 8; ++y) {
    for (int z = 0; z < 8; ++z) {
      walled.at(nd::Vec3i{13, static_cast<std::int16_t>(y), static_cast<std::int16_t>(z)})
          .material = kLead;
    }
  }
  nd::RadiationSystem shielded;
  shielded.set_options(scene_options);
  shielded.set_material(kLead, nd::RadiationMaterialProps{0.0f, 0.95f});
  const nd::EntityId wall_actor = static_cast<nd::EntityId>(24u);
  REQUIRE(shielded.add_actor(wall_actor, {14, 4, 4}, 0.0f));
  REQUIRE(shielded.add_source({11, 4, 4}, 300.0f));
  for (int i = 0; i < 80; ++i) {
    shielded.tick(walled);
  }

  const float open_dose = open.actor_dose(open_actor);
  const float wall_dose = shielded.actor_dose(wall_actor);
  REQUIRE(open_dose > 0.0f);
  REQUIRE(wall_dose > 0.0f);
  REQUIRE(open_dose > wall_dose * 4.0f);
}

TEST_CASE("world_radiation: thresholds produce stages, condition and symptoms",
          "[world_radiation]") {
  nd::World world;
  world.size = {8, 8, 4};

  nd::RadiationSystem radiation;
  nd::RadiationOptions options = exact_options();
  options.dose_half_life_s = 0.0f; // вывод выключен: доза = ровно приток
  options.mild_dose = 10.0f;
  options.sickness_threshold = 50.0f;
  options.severe_dose = 100.0f;
  options.lethal_dose = 200.0f;
  radiation.set_options(options);
  radiation.set_sickness_condition(kRadiationSickness);

  // Чистая функция порогов: границы стадий.
  REQUIRE(radiation.stage_for_dose(0.0f) == nd::RadiationDoseStage::None);
  REQUIRE(radiation.stage_for_dose(9.9f) == nd::RadiationDoseStage::None);
  REQUIRE(radiation.stage_for_dose(10.0f) == nd::RadiationDoseStage::Mild);
  REQUIRE(radiation.stage_for_dose(49.9f) == nd::RadiationDoseStage::Mild);
  REQUIRE(radiation.stage_for_dose(50.0f) == nd::RadiationDoseStage::Sick);
  REQUIRE(radiation.stage_for_dose(99.9f) == nd::RadiationDoseStage::Sick);
  REQUIRE(radiation.stage_for_dose(100.0f) == nd::RadiationDoseStage::Severe);
  REQUIRE(radiation.stage_for_dose(200.0f) == nd::RadiationDoseStage::Lethal);
  REQUIRE(radiation.stage_for_dose(1.0e6f) == nd::RadiationDoseStage::Lethal);

  // Симптомы: до порога болезни — только головокружение.
  const nd::RadiationSymptoms none = radiation.symptoms_for_dose(0.0f);
  REQUIRE(none.dizziness == 0.0f);
  REQUIRE(none.nausea == 0.0f);
  REQUIRE(none.consciousness_loss == 0.0f);

  const nd::RadiationSymptoms mild = radiation.symptoms_for_dose(30.0f);
  REQUIRE(mild.dizziness > 0.0f);
  REQUIRE(mild.dizziness < 1.0f);
  REQUIRE(mild.nausea == 0.0f);
  REQUIRE(mild.consciousness_loss == 0.0f);

  const nd::RadiationSymptoms severe = radiation.symptoms_for_dose(150.0f);
  REQUIRE(severe.dizziness > mild.dizziness);
  REQUIRE(severe.nausea > 0.0f);
  REQUIRE(severe.consciousness_loss > 0.0f);

  const nd::RadiationSymptoms lethal = radiation.symptoms_for_dose(200.0f);
  REQUIRE(lethal.consciousness_loss == 1.0f);
  REQUIRE(lethal.nausea == 1.0f);

  // Житель: 60 единиц дозы -> Sick, условие и симптомы в Health.
  const nd::Vec3i pos{2, 2, 2};
  const nd::EntityId actor = static_cast<nd::EntityId>(31u);
  REQUIRE(radiation.add_actor(actor, pos, 0.0f));
  REQUIRE(radiation.add_source(pos, 60.0f, 1u));
  radiation.tick(world);

  REQUIRE(near(radiation.actor_dose(actor), 60.0f));
  REQUIRE(radiation.actor_stage(actor) == nd::RadiationDoseStage::Sick);
  REQUIRE(radiation.is_sick(actor));
  REQUIRE(count_events(radiation, nd::RadiationEventKind::Sickness) == 1u);
  REQUIRE(radiation.actor_symptoms(actor).nausea > 0.0f);

  nd::Health health;
  REQUIRE(radiation.sync_health(actor, health));
  REQUIRE(health.conditions.size() == 1u);
  REQUIRE(health.conditions[0].id == kRadiationSickness);
  REQUIRE(health.conditions[0].severity > 0.0f);
  REQUIRE(health.conditions[0].severity <= 1.0f);

  REQUIRE(radiation.apply_symptoms(actor, health));
  const float dizziness = health.dizziness;
  const float nausea = health.nausea;
  REQUIRE(dizziness > 0.0f);
  REQUIRE(nausea > 0.0f);
  REQUIRE(health.consciousness == 1.0f); // Sick без потери сознания

  // Идемпотентность: чужие (большие) симптомы не ослабляются.
  health.dizziness = 1.0f;
  REQUIRE(radiation.apply_symptoms(actor, health));
  REQUIRE(health.dizziness == 1.0f);
  REQUIRE(health.nausea == nausea);

  // Неизвестный житель: ни условия, ни симптомов.
  const nd::EntityId unknown = static_cast<nd::EntityId>(999u);
  REQUIRE_FALSE(radiation.apply_symptoms(unknown, health));
  REQUIRE_FALSE(radiation.sync_health(unknown, health));
  REQUIRE(radiation.actor_stage(unknown) == nd::RadiationDoseStage::None);
}

TEST_CASE("world_radiation: sickness is an episode with hysteresis", "[world_radiation]") {
  nd::World world;
  world.size = {8, 8, 4};

  nd::RadiationSystem radiation;
  nd::RadiationOptions options = exact_options();
  options.dose_half_life_s = 1.0f; // половина дозы за шаг
  options.mild_dose = 10.0f;
  options.sickness_threshold = 50.0f;
  options.severe_dose = 100.0f;
  options.lethal_dose = 200.0f;
  radiation.set_options(options);
  radiation.set_sickness_condition(kRadiationSickness);

  const nd::Vec3i pos{2, 2, 2};
  const nd::EntityId actor = static_cast<nd::EntityId>(41u);
  REQUIRE(radiation.add_actor(actor, pos, 0.0f));

  // 100 притока -> после вывода ровно 50: граница порога, эпизод открыт.
  REQUIRE(radiation.add_source(pos, 100.0f, 1u));
  radiation.tick(world);
  REQUIRE(near(radiation.actor_dose(actor), 50.0f));
  REQUIRE(radiation.is_sick(actor));
  REQUIRE(count_events(radiation, nd::RadiationEventKind::Sickness) == 1u);
  nd::Health health;
  REQUIRE(radiation.sync_health(actor, health));

  // Поле убрано: доза падает ниже 80% порога, эпизод закрыт, условие снимает
  // уже sim/entities — система только перестаёт считать жителя больным.
  REQUIRE(radiation.decontaminate_all(world, 1.0f) == 0u);
  radiation.tick(world);
  REQUIRE(near(radiation.actor_dose(actor), 25.0f));
  REQUIRE_FALSE(radiation.is_sick(actor));
  REQUIRE_FALSE(radiation.sync_health(actor, health));
  REQUIRE(health.conditions.size() == 1u); // система условия не удаляет

  // Новый приток: доза (25+100)/2 = 62.5 -> новый эпизод, второе событие.
  REQUIRE(radiation.add_source(pos, 100.0f, 1u));
  radiation.tick(world);
  REQUIRE(radiation.actor_dose(actor) >= 50.0f);
  REQUIRE(radiation.is_sick(actor));
  REQUIRE(count_events(radiation, nd::RadiationEventKind::Sickness) == 2u);
}

TEST_CASE("world_radiation: 10k tiles with doses fit the 5 ms Debug budget", "[world_radiation]") {
  nd::World world;
  world.size = {128, 128, 4};

  nd::RadiationSystem radiation;
  nd::RadiationOptions options;
  options.diffusion = 0.25f;
  options.field_decay_per_second = 10.0f; // держит активное множество на 10k
  options.detect_hazards = false;
  radiation.set_options(options);

  constexpr int kSide = 100; // 100 * 100 = 10 000 источников
  for (int y = 0; y < kSide; ++y) {
    for (int x = 0; x < kSide; ++x) {
      const nd::Vec3i pos{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y), 1};
      REQUIRE(radiation.add_source(pos, 1.0f));
    }
  }
  REQUIRE(radiation.source_count() == 10'000u);

  radiation.tick(world); // прогрев
  REQUIRE(radiation.active_tiles() == 10'000u);
  radiation.clear_events();

  constexpr int kTicks = 30;
  std::vector<double> samples;
  samples.reserve(kTicks);
  for (int t = 0; t < kTicks; ++t) {
    const auto start = std::chrono::steady_clock::now();
    radiation.tick(world);
    const auto end = std::chrono::steady_clock::now();
    samples.push_back(std::chrono::duration<double, std::milli>(end - start).count());
  }

  std::sort(samples.begin(), samples.end());
  double sum = 0.0;
  for (const double value : samples) {
    sum += value;
  }
  const double avg_ms = sum / static_cast<double>(samples.size());
  const double p95_ms = samples[static_cast<std::size_t>(samples.size() * 95 / 100)];

#if defined(ASAN_ENABLED) || defined(UBSAN_ENABLED) || defined(TSAN_ENABLED)
  constexpr double kBudgetMs = 100.0;
#elif defined(NDEBUG)
  constexpr double kBudgetMs = 2.0;
#else
  constexpr double kBudgetMs = 5.0; // acceptance M9-RADIATION-02: Debug < 5 мс
#endif

  std::printf("world_radiation_dose: 10k tiles avg %.3f ms, p95 %.3f ms (budget %.1f ms)\n", avg_ms,
              p95_ms, kBudgetMs);

  REQUIRE(avg_ms < kBudgetMs);
  REQUIRE(p95_ms < kBudgetMs);
  REQUIRE(radiation.active_tiles() == 10'000u);
}
