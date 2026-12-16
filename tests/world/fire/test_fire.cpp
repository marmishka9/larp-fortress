// tests/world/fire/test_fire.cpp — тесты задачи M9-FIRE-01.
//
// Зона: tests/world/fire/** (AGENTS.md §2). Покрытие:
//   * воспламенение по ignition/flammability: горящий тайл поджигает горючего
//     соседа, камень (ignition_k == 0) не загорается никогда;
//   * выгорание, рост температуры, дым в горящем тайле и у соседей;
//   * вода тушит, тратит уровень жидкости и остужает тайл; мало воды и «не та»
//     жидкость не тушат;
//   * события Ignited/BurnHazard/BurnedOut/Collapsed/Extinguished;
//   * 1 Гц-аккумулятор и ограничение шагов на один update();
//   * 10k активных тайлов за шаг укладываются в бюджет (1 мс Release —
//     docs/PERFORMANCE.md §2 «Огонь и дым», 10 мс Debug); то же с заполненными
//     damp_ (16384 через douse()), hot_ (16384 через douse() по горячим тайлам
//     при cooldown 100 dk/s) и tile_fuel_ (16384 через set_tile_fuel())
//     (M46-FIRE-01, M47-FIRE-01);
//   * повторное создание/уничтожение не течёт (проверяется ASan-сборкой).

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "contracts/world.hpp"
#include "fire_system.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

constexpr nd::DefId kWood = 10;
constexpr nd::DefId kStone = 11;
constexpr nd::DefId kWater = 1;
constexpr nd::DefId kOil = 2;
constexpr nd::DefId kSmoke = 1;

nd::MaterialFireProps make_props(float ignition_k, float fuel, float burn_rate, float heat_dk_per_s,
                                 float flammability) {
  nd::MaterialFireProps props;
  props.ignition_k = ignition_k;
  props.fuel = fuel;
  props.burn_rate = burn_rate;
  props.heat_dk_per_s = heat_dk_per_s;
  props.flammability = flammability;
  return props;
}

std::uint32_t count_events(const nd::FireSystem& fire, nd::FireEventKind kind) {
  std::uint32_t count = 0;
  for (const nd::FireEvent& event : fire.events()) {
    if (event.kind == kind) {
      ++count;
    }
  }
  return count;
}

// Огонь, который не передаётся соседям: моделирует одиночный очаг без шума.
// (FireSystem не копируется и не переносится, поэтому настраиваем по ссылке.)
void configure_isolated_fire(nd::FireSystem& fire) {
  fire.set_seed(0x5EED);
  fire.set_smoke_gas(kSmoke);
  fire.set_material(kWood, make_props(400.0f, 2.0f, 1.0f, 1200.0f, 0.0f));
}

} // namespace

TEST_CASE("world_fire: a burning tile ignites a flammable neighbour, not stone", "[world_fire]") {
  nd::World world;
  world.size = {8, 8, 4};

  nd::FireSystem fire;
  fire.set_seed(1234);
  fire.set_smoke_gas(kSmoke);
  fire.set_material(kWood, make_props(400.0f, 20.0f, 5.0f, 900.0f, 1.0f));

  const nd::Vec3i source{2, 2, 1};
  const nd::Vec3i wood_neighbour{3, 2, 1};
  const nd::Vec3i stone_neighbour{2, 3, 1};
  world.at(source).material = kWood;
  world.at(wood_neighbour).material = kWood;
  world.at(stone_neighbour).material = kStone;

  // Камень не горит: без force ignite() отказывает.
  REQUIRE_FALSE(fire.ignite(world, stone_neighbour));
  REQUIRE(fire.ignite(world, source));
  REQUIRE(fire.burning(source));
  REQUIRE_FALSE(fire.burning(wood_neighbour));
  REQUIRE(fire.active_tiles() == 1u);

  // Огонь сначала прогревает соседа теплопередачей, затем зажигает его.
  int ticks_to_spread = 0;
  for (; ticks_to_spread < 10 && !fire.burning(wood_neighbour); ++ticks_to_spread) {
    fire.tick(world);
  }
  REQUIRE(fire.burning(wood_neighbour));
  REQUIRE(ticks_to_spread >= 2); // не телепорт: сосед должен прогреться
  REQUIRE(world.at(wood_neighbour).temperature_dk > nd::kRoomTemperatureDk);

  // Сосед-камень нагрелся, но так и не загорелся.
  REQUIRE(world.at(stone_neighbour).temperature_dk > nd::kRoomTemperatureDk);
  for (int i = 0; i < 12; ++i) {
    fire.tick(world);
  }
  REQUIRE_FALSE(fire.burning(stone_neighbour));
  REQUIRE(count_events(fire, nd::FireEventKind::Ignited) == 2u);
}

TEST_CASE("world_fire: fuel burns out, temperature rises, smoke spreads", "[world_fire]") {
  nd::World world;
  world.size = {8, 8, 4};

  nd::FireSystem fire;
  configure_isolated_fire(fire);
  const nd::Vec3i pos{1, 1, 1};
  const nd::Vec3i neighbour{2, 1, 1};
  world.at(pos).material = kWood;

  REQUIRE(fire.ignite(world, pos));
  REQUIRE(fire.fuel_at(pos) == 2.0f);
  REQUIRE(count_events(fire, nd::FireEventKind::Ignited) == 1u);

  fire.tick(world);
  REQUIRE(fire.burning(pos));
  REQUIRE(fire.fuel_at(pos) < 2.0f);                              // топливо убыло
  REQUIRE(world.at(pos).temperature_dk > nd::kRoomTemperatureDk); // тайл нагрелся
  REQUIRE(world.at(pos).gas == kSmoke);                           // дым в очаге
  REQUIRE(world.at(pos).gas_conc > 0);
  REQUIRE(world.at(neighbour).gas_conc > 0); // дым ушёл соседу
  REQUIRE(world.at(neighbour).gas == kSmoke);
  REQUIRE(count_events(fire, nd::FireEventKind::BurnHazard) == 1u); // ожог-порог

  const std::uint8_t spread_after_one = world.at(neighbour).gas_conc;
  fire.tick(world);
  REQUIRE(world.at(neighbour).gas_conc > spread_after_one); // дым накапливается

  // Догораем до нуля: ячейка уходит из активного множества.
  for (int i = 0; i < 10 && fire.burning(pos); ++i) {
    fire.tick(world);
  }
  REQUIRE_FALSE(fire.burning(pos));
  REQUIRE(fire.active_tiles() == 0u);
  REQUIRE(fire.fuel_at(pos) < 0.0f);
  REQUIRE(count_events(fire, nd::FireEventKind::BurnedOut) == 1u);
  REQUIRE(count_events(fire, nd::FireEventKind::Collapsed) == 1u); // выгоревшая конструкция
  REQUIRE(fire.burnouts() == 1u);
}

TEST_CASE("world_fire: water extinguishes, low or foreign liquid does not", "[world_fire]") {
  nd::World world;
  world.size = {8, 8, 4};

  nd::FireSystem fire;
  fire.set_smoke_gas(kSmoke);
  fire.set_water_fluid(kWater);
  fire.set_material(kWood, make_props(400.0f, 1000.0f, 1.0f, 100.0f, 0.0f));

  const nd::Vec3i pos{2, 2, 2};
  nd::Tile& tile = world.at(pos);
  tile.material = kWood;
  tile.liquid = static_cast<std::uint8_t>(kWater);
  tile.liquid_level = 7;
  tile.temperature_dk = 5000;

  REQUIRE(fire.ignite(world, pos));
  fire.tick(world);
  REQUIRE_FALSE(fire.burning(pos));
  REQUIRE(fire.active_tiles() == 0u);
  REQUIRE(tile.liquid_level == 6u);    // вода потратилась
  REQUIRE(tile.temperature_dk < 5000); // и остудила тайл
  REQUIRE(tile.temperature_dk >= nd::kRoomTemperatureDk);
  REQUIRE(count_events(fire, nd::FireEventKind::Extinguished) == 1u);
  REQUIRE(fire.extinguishments() == 1u);

  // Мало воды (ниже порога) не тушит.
  tile.liquid_level = 1;
  tile.temperature_dk = nd::kRoomTemperatureDk;
  REQUIRE(fire.ignite(world, pos));
  fire.tick(world);
  REQUIRE(fire.burning(pos));

  // «Не та» жидкость не тушит, пока задан конкретный water_fluid.
  tile.liquid = static_cast<std::uint8_t>(kOil);
  tile.liquid_level = 7;
  fire.tick(world);
  REQUIRE(fire.burning(pos));

  // water_fluid == 0 — тушит любая жидкость (единственная в контенте — вода).
  fire.set_water_fluid(0);
  fire.tick(world);
  REQUIRE_FALSE(fire.burning(pos));
}

TEST_CASE("world_fire: 1 Hz accumulator and bounded catch-up steps", "[world_fire]") {
  nd::World world;
  world.size = {4, 4, 2};

  nd::FireSystem fire;
  fire.set_material(kWood, make_props(400.0f, 10.0f, 0.5f, 100.0f, 0.0f));
  world.at({1, 1, 1}).material = kWood;
  REQUIRE(fire.ignite(world, {1, 1, 1}));

  fire.update(world, 0.4f);
  REQUIRE(fire.ticks() == 0u);
  fire.update(world, 0.7f); // 1.1 c — ровно один шаг 1 Гц
  REQUIRE(fire.ticks() == 1u);

  // Огромный dt не крутит бесконечный цикл: не больше kFireMaxStepsPerUpdate.
  fire.update(world, 100.0f);
  REQUIRE(fire.ticks() == static_cast<std::uint64_t>(1 + nd::kFireMaxStepsPerUpdate));

  REQUIRE(fire.active_tiles() == 1u);
  fire.reset();
  REQUIRE(fire.active_tiles() == 0u);
  REQUIRE(fire.ticks() == 0u);
  REQUIRE(fire.events().empty());

  // После reset конфигурация материалов сохраняется.
  REQUIRE(fire.ignite(world, {1, 1, 1}));
}

TEST_CASE("world_fire: 10k burning tiles fit the 1 Hz budget", "[world_fire]") {
  nd::World world;
  world.size = {128, 128, 4};

  nd::FireSystem fire;
  fire.set_seed(42);
  // Очень много топлива и нулевая flammability: держим ровно 10k ячеек, меряем
  // чистую стоимость шага, без роста активного множества.
  fire.set_material(kWood, make_props(500.0f, 1.0e6f, 1.0f, 100.0f, 0.0f));

  constexpr int kSide = 100; // 100 * 100 = 10 000 тайлов
  for (int y = 0; y < kSide; ++y) {
    for (int x = 0; x < kSide; ++x) {
      const nd::Vec3i pos{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y), 1};
      world.at(pos).material = kWood;
      REQUIRE(fire.ignite(world, pos));
    }
  }
  REQUIRE(fire.active_tiles() == 10'000u);
  fire.clear_events();

  constexpr int kTicks = 30;
  std::vector<double> samples;
  samples.reserve(kTicks);
  for (int t = 0; t < kTicks; ++t) {
    const auto start = std::chrono::steady_clock::now();
    fire.tick(world);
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
  // Санитайзеры замедляют код в разы: бюджет проверяется в обычной сборке.
  constexpr double kBudgetMs = 100.0;
#elif defined(NDEBUG)
  // docs/PERFORMANCE.md §2: огонь и дым — 1,0 мс на тик.
  constexpr double kBudgetMs = 1.0;
#else
  // Debug: тот же бюджет 10 мс, что в header и acceptance M46-FIRE-01.
  constexpr double kBudgetMs = 10.0;
#endif

  std::printf("world_fire: 10k tiles avg %.3f ms, p95 %.3f ms (budget %.1f ms)\n", avg_ms, p95_ms,
              kBudgetMs);

  REQUIRE(avg_ms < kBudgetMs);
  REQUIRE(p95_ms < kBudgetMs);
  REQUIRE(fire.active_tiles() == 10'000u); // ни одна ячейка не потерялась
}

TEST_CASE("world_fire: 10k burning with filled damp, hot and fuel fit 10 ms Debug",
          "[world_fire]") {
  nd::World world;
  world.size = {128, 128, 4};

  nd::FireSystem fire;
  fire.set_seed(42);
  fire.set_smoke_gas(kSmoke);
  // Flammability 0 держит ровно 10k ячеек; ignition_k ниже комнатной, чтобы
  // каждый незанятый сосед доходил до проверки firebreak (damp_water_at) в
  // hot path, а не отсекался порогом материала.
  fire.set_material(kWood, make_props(200.0f, 1.0e6f, 1.0f, 100.0f, 0.0f));
  nd::FireOptions options = fire.options();
  options.damp_evaporation_per_tick = 0.0f; // мокрость живёт все 30 тиков
  options.cooldown_dk_per_s = 100.0f;       // горячие тайлы остывают каждый шаг
  fire.set_options(options);

  // 16384 переопределения топлива: весь слой z=0, ровно предел списка.
  for (int y = 0; y < 128; ++y) {
    for (int x = 0; x < 128; ++x) {
      const nd::Vec3i pos{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y), 0};
      world.at(pos).material = kWood;
      fire.set_tile_fuel(world, pos, 50.0f);
    }
  }
  REQUIRE(fire.tile_fuel_overrides() == 16384u);

  // 16384 мокрых тайла через реальные вызовы douse() — тот же слой z=0.
  // Тайлы заранее раскалены: douse() регистрирует их в hot_ (ровно 16384);
  // за 30 шагов при 100 dk/s они остаются выше комнаты, так что список не
  // пустеет и охлаждение реально проходит по всем 16384 записям каждый шаг.
  for (int y = 0; y < 128; ++y) {
    for (int x = 0; x < 128; ++x) {
      const nd::Vec3i pos{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y), 0};
      world.at(pos).temperature_dk = 60000;
      REQUIRE(fire.douse(world, pos, 2.0f));
    }
  }
  REQUIRE(fire.damp_tiles() == 16384u);
  REQUIRE(fire.hot_tiles() == 16384u);
  REQUIRE(fire.damp_water(world, {50, 50, 0}) == 2.0f);
  REQUIRE(fire.tile_fuel(world, {50, 50, 0}) == 50.0f);

  constexpr int kSide = 100; // 100 * 100 = 10 000 тайлов
  for (int y = 0; y < kSide; ++y) {
    for (int x = 0; x < kSide; ++x) {
      const nd::Vec3i pos{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y), 1};
      world.at(pos).material = kWood;
      REQUIRE(fire.ignite(world, pos));
    }
  }
  REQUIRE(fire.active_tiles() == 10'000u);
  fire.clear_events();

  constexpr int kTicks = 30;
  std::vector<double> samples;
  samples.reserve(kTicks);
  for (int t = 0; t < kTicks; ++t) {
    const auto start = std::chrono::steady_clock::now();
    fire.tick(world);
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
  // Санитайзеры замедляют код в разы: бюджет проверяется в обычной сборке.
  constexpr double kBudgetMs = 100.0;
#elif defined(NDEBUG)
  // docs/PERFORMANCE.md §2: огонь и дым — 1,0 мс на тик.
  constexpr double kBudgetMs = 1.0;
#else
  // Debug — acceptance M46-FIRE-01: 10 мс.
  constexpr double kBudgetMs = 10.0;
#endif

  std::printf("world_fire: 10k filled damp+hot+fuel avg %.3f ms, p95 %.3f ms (budget %.1f ms)\n",
              avg_ms, p95_ms, kBudgetMs);

  REQUIRE(avg_ms < kBudgetMs);
  REQUIRE(p95_ms < kBudgetMs);
  REQUIRE(fire.active_tiles() == 10'000u);
  REQUIRE(fire.damp_tiles() == 16384u);          // ни один мокрый тайл не испарился
  REQUIRE(fire.hot_tiles() == 16384u);           // горячий список заполнен и цел
  REQUIRE(fire.tile_fuel_overrides() == 16384u); // переопределения топлива целы
}

TEST_CASE("world_fire: repeated create/destroy and resize do not leak", "[world_fire]") {
  for (int iteration = 0; iteration < 16; ++iteration) {
    nd::World world;
    world.size = {16, 16, 4};
    nd::FireSystem fire;
    fire.set_smoke_gas(kSmoke);
    fire.set_material(kWood, make_props(400.0f, 5.0f, 1.0f, 300.0f, 0.5f));
    for (int y = 0; y < 4; ++y) {
      for (int x = 0; x < 4; ++x) {
        const nd::Vec3i pos{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y), 1};
        world.at(pos).material = kWood;
        REQUIRE(fire.ignite(world, pos));
      }
    }
    for (int t = 0; t < 3; ++t) {
      fire.tick(world);
    }
    // Смена размера мира сбрасывает активное множество, а не оставляет
    // висящие индексы за пределами нового индекса.
    world.size = {8, 8, 2};
    fire.tick(world);
    REQUIRE(fire.active_tiles() == 0u);
    REQUIRE_FALSE(fire.burning({0, 0, 1}));
  }
}
