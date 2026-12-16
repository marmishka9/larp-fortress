// tests/world/fire/test_fire_suppression.cpp — тесты задачи M46-FIRE-01.
//
// Зона: tests/world/fire/** (AGENTS.md §2). Покрытие четырёх улучшений:
//   * мягкое воспламенение: перегретый сосед зажигается чаще соседа ровно на
//     пороге, но шанс не насыщается единицей при flammability < 1; opt-out
//     ignition_heat_gain/convective_up_gain возвращает базовый шанс M9;
//   * конвекция: вверх огонь идёт при down_factor = 0, вниз — нет; дым
//     поднимается сильнее, чем опускается;
//   * пожарные: douse() тушит горящий тайл, остужает его, создаёт firebreak
//     (мокрый тайл не зажигается), мокрость испаряется и огонь возвращается;
//     douse_with_result() различает причину отказа (Invalid/Disabled/Full/
//     Saturated);
//   * kInvalidTemperatureDk в пути воспламенения нормализуется в комнатную;
//   * ожог: BurnHazard повторяется с заданным интервалом, 0 — прежний режим
//     «один раз за жизнь ячейки».
//
// Детерминизм: сценарии с броском Rng перебирают фиксированный диапазон seed
// и проверяют статистический инвариант/направление вероятности, а не конкретный
// исход одного броска.

#include <algorithm>
#include <cstdint>
#include <cstdio>

#include "contracts/world.hpp"
#include "fire_system.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

constexpr nd::DefId kWood = 10;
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

// Один шаг конвекции: очаг {2,1,3}, сверху {2,1,4}, снизу {2,1,2}.
struct ConvectionRun {
  bool up_burning = false;
  bool down_burning = false;
  std::uint8_t up_smoke = 0;
  std::uint8_t down_smoke = 0;
};

ConvectionRun run_convection() {
  nd::World world;
  world.size = {5, 3, 7};

  nd::FireSystem fire;
  fire.set_seed(5);
  fire.set_smoke_gas(kSmoke);
  fire.set_material(kWood, make_props(200.0f, 1.0e6f, 1.0f, 500.0f, 1.0f));

  nd::FireOptions options = fire.options();
  options.conduction = 0.0f; // температуры соседей задаём сами
  options.convective_up_gain = 1.0f;
  options.convective_down_factor = 0.0f; // вниз огонь не идёт гарантированно
  options.smoke_spread = 10;
  options.smoke_rise_factor = 3.0f;
  options.smoke_sink_factor = 0.5f;
  fire.set_options(options);

  const nd::Vec3i source{2, 1, 3};
  const nd::Vec3i up{2, 1, 4};
  const nd::Vec3i down{2, 1, 2};
  for (const nd::Vec3i pos : {source, up, down}) {
    world.at(pos).material = kWood;
  }

  ConvectionRun result;
  REQUIRE(fire.ignite(world, source));
  fire.tick(world);
  result.up_burning = fire.burning(up);
  result.down_burning = fire.burning(down);
  result.up_smoke = world.at(up).gas_conc;
  result.down_smoke = world.at(down).gas_conc;
  return result;
}

} // namespace

TEST_CASE("world_fire: heat overshoot raises the ignition chance", "[world_fire]") {
  // Порог 300 K (3000 dk) выше комнатной температуры, поэтому «ровно на
  // пороге» и «перегретый» соседи различимы. flammability 0.5: базовый шанс
  // 0.5; перегрев на 1000 dk из диапазона 2000 при gain 2 даёт
  // g = 1, effect = 1/2, chance = 0.5 + 0.5 * 0.5 = 0.75 — оба исхода
  // вероятностны, до 1 шанс не доходит (пожар может заглохнуть).
  int hot_ignitions = 0;
  int cold_ignitions = 0;
  bool saw_cold_failure = false;
  constexpr int kSeeds = 128;
  for (std::uint64_t seed = 1; seed <= kSeeds; ++seed) {
    nd::World world;
    world.size = {7, 3, 3};

    nd::FireSystem fire;
    // Маленькие seed дают один и тот же первый выход PCG32 (нулевой state
    // xorshift'ится в 0), поэтому разводим их гамма-константой splitmix64 —
    // без include src/core/rng/** (межмодульные include запрещены).
    fire.set_seed(seed * 0x9E3779B97F4A7C15ull);
    fire.set_material(kWood, make_props(300.0f, 1.0e6f, 1.0f, 0.0f, 0.5f));

    nd::FireOptions options = fire.options();
    options.conduction = 0.0f; // тепло не меняет заданные температуры до броска
    options.spread_chance = 1.0f;
    fire.set_options(options);

    const nd::Vec3i source{3, 1, 1};
    const nd::Vec3i hot{4, 1, 1};  // +x: перегрев 1000 dk → шанс 0.75
    const nd::Vec3i cold{2, 1, 1}; // -x: ровно порог → шанс 0.5
    for (const nd::Vec3i pos : {source, hot, cold}) {
      world.at(pos).material = kWood;
    }
    world.at(hot).temperature_dk = 4000;
    world.at(cold).temperature_dk = 3000;

    REQUIRE(fire.ignite(world, source));
    fire.tick(world);

    if (fire.burning(hot)) {
      ++hot_ignitions;
    }
    if (fire.burning(cold)) {
      ++cold_ignitions;
    } else {
      saw_cold_failure = true;
    }
  }
  // Перегретый сосед зажигается чаще холодного, но не всегда: шанс не
  // насыщается единицей, поэтому отдельные seed'ы дают отказ.
  REQUIRE(hot_ignitions > cold_ignitions);
  REQUIRE(hot_ignitions >= 64);           // ожидание ~96 из 128
  REQUIRE(hot_ignitions < kSeeds);        // был хотя бы один отказ
  REQUIRE(cold_ignitions <= kSeeds - 16); // ожидание ~64 из 128
  REQUIRE(saw_cold_failure);
}

TEST_CASE("world_fire: convection lifts fire and smoke", "[world_fire]") {
  const ConvectionRun result = run_convection();
  REQUIRE(result.up_burning);
  REQUIRE_FALSE(result.down_burning);
  REQUIRE(result.up_smoke == 30);  // 10 * smoke_rise_factor 3
  REQUIRE(result.down_smoke == 5); // 10 * smoke_sink_factor 0.5
  REQUIRE(result.up_smoke > result.down_smoke);
}

TEST_CASE("world_fire: douse extinguishes a burning tile", "[world_fire]") {
  nd::World world;
  world.size = {6, 4, 3};

  nd::FireSystem fire;
  fire.set_seed(77);
  fire.set_smoke_gas(kSmoke);
  fire.set_material(kWood, make_props(200.0f, 1.0e6f, 1.0f, 800.0f, 1.0f));

  const nd::Vec3i pos{3, 2, 1};
  world.at(pos).material = kWood;
  world.at(pos).temperature_dk = 5000;
  REQUIRE(fire.ignite(world, pos));
  REQUIRE(fire.burning(pos));

  REQUIRE(fire.douse(world, pos, 1.0f));
  REQUIRE_FALSE(fire.burning(pos));
  REQUIRE(fire.damp_water(world, pos) == 0.0f); // вода ушла на струю
  REQUIRE(world.at(pos).temperature_dk < 5000);
  REQUIRE(world.at(pos).temperature_dk >= nd::kRoomTemperatureDk);
  REQUIRE(count_events(fire, nd::FireEventKind::Extinguished) == 1u);

  fire.tick(world);
  REQUIRE(fire.active_tiles() == 0u);

  REQUIRE_FALSE(fire.douse(world, pos, 0.0f));
  REQUIRE_FALSE(fire.douse(world, {-1, 0, 0}, 1.0f));
}

TEST_CASE("world_fire: douse_then_ignite_same_tile", "[world_fire]") {
  nd::World world;
  world.size = {5, 3, 2};

  nd::FireSystem fire;
  fire.set_seed(11);
  fire.set_smoke_gas(kSmoke);
  fire.set_material(kWood, make_props(200.0f, 1.0e6f, 1.0f, 800.0f, 0.0f));
  nd::FireOptions options = fire.options();
  options.damp_evaporation_per_tick = 0.0f; // мокрость не сохнет в этом тесте
  fire.set_options(options);

  const nd::Vec3i pos{2, 1, 1};
  world.at(pos).material = kWood;
  world.at(pos).temperature_dk = 4000;

  REQUIRE(fire.ignite(world, pos));
  // Воды ровно на струю: тайл тушится, мокрость не остаётся.
  REQUIRE(fire.douse(world, pos, 1.0f));
  REQUIRE_FALSE(fire.burning(pos));
  REQUIRE(fire.damp_water(world, pos) == 0.0f);
  REQUIRE(fire.active_tiles() == 0u); // мёртвая ячейка убрана сразу

  // Без tick(): окна «потушен, но не поджечь» больше нет.
  REQUIRE(fire.ignite(world, pos));
  REQUIRE(fire.burning(pos));
  REQUIRE(fire.active_tiles() == 1u);

  // Если после тушения осталась мокрость, ignite без force блокирует именно
  // firebreak, а не занятый мёртвой ячейкой слот.
  REQUIRE(fire.douse(world, pos, 2.0f)); // 1.0 на струю, 1.0 остаётся мокростью
  REQUIRE_FALSE(fire.burning(pos));
  REQUIRE(fire.damp_water(world, pos) > 0.0f);
  REQUIRE(fire.active_tiles() == 0u);
  REQUIRE_FALSE(fire.ignite(world, pos));
  REQUIRE(fire.ignite(world, pos, true));
  REQUIRE(fire.burning(pos));
}

TEST_CASE("world_fire: invalid_temperature_tile_does_not_auto_ignite", "[world_fire]") {
  nd::World world;
  world.size = {5, 3, 3};

  nd::FireSystem fire;
  fire.set_seed(3);
  fire.set_material(kWood, make_props(400.0f, 1.0e6f, 1.0f, 100.0f, 0.5f));
  nd::FireOptions options = fire.options();
  options.conduction = 0.0f; // сосед не прогревается — проверяем только порог
  fire.set_options(options);

  const nd::Vec3i source{2, 1, 1};
  const nd::Vec3i neighbour{3, 1, 1};
  world.at(source).material = kWood;
  world.at(neighbour).material = kWood;
  world.at(neighbour).temperature_dk = nd::kInvalidTemperatureDk;

  REQUIRE(fire.ignite(world, source));
  for (int i = 0; i < 8; ++i) {
    fire.tick(world);
  }
  // 0xFFFF («not tracked») читается как комнатная температура, а не 6553 K,
  // поэтому сосед не проходит порог 4000 dk и не загорается без прогрева.
  REQUIRE_FALSE(fire.burning(neighbour));
  REQUIRE(world.at(neighbour).temperature_dk == nd::kInvalidTemperatureDk);
}

TEST_CASE("world_fire: douse reports limit and saturation results", "[world_fire]") {
  nd::World world;
  world.size = {4, 4, 2};

  nd::FireSystem fire;
  fire.set_material(kWood, make_props(200.0f, 100.0f, 1.0f, 100.0f, 0.0f));
  REQUIRE(fire.douse_with_result(world, {0, 0, 0}, 0.0f) == nd::DouseResult::Invalid);
  REQUIRE(fire.douse_with_result(world, {-1, 0, 0}, 1.0f) == nd::DouseResult::Invalid);

  nd::FireOptions options = fire.options();
  options.damp_evaporation_per_tick = 0.0f;
  options.douse_max_water = 0.0f;
  fire.set_options(options);
  REQUIRE(fire.douse_with_result(world, {0, 0, 0}, 1.0f) == nd::DouseResult::Disabled);

  // Потолок мокрости: до douse_max_water, дальше Saturated и false.
  options.douse_max_water = 4.0f;
  fire.set_options(options);
  const nd::Vec3i full{1, 1, 0};
  REQUIRE(fire.douse_with_result(world, full, 3.0f) == nd::DouseResult::Ok);
  REQUIRE(fire.douse_with_result(world, full, 3.0f) == nd::DouseResult::Ok);
  REQUIRE(fire.damp_water(world, full) == 4.0f);
  REQUIRE(fire.douse_with_result(world, full, 1.0f) == nd::DouseResult::Saturated);
  REQUIRE_FALSE(fire.douse(world, full, 1.0f));
  REQUIRE(fire.damp_tiles() == 1u);

  // Лимит числа мокрых тайлов: сверх max_damp_tiles — Full (не молчаливый
  // false), после испарения место освобождается.
  options.max_damp_tiles = 2;
  options.douse_max_water = 8.0f;
  options.damp_evaporation_per_tick = 1.0f;
  fire.set_options(options);
  fire.reset();
  REQUIRE(fire.douse_with_result(world, {0, 0, 0}, 1.0f) == nd::DouseResult::Ok);
  REQUIRE(fire.douse_with_result(world, {1, 0, 0}, 1.0f) == nd::DouseResult::Ok);
  REQUIRE(fire.douse_with_result(world, {2, 0, 0}, 1.0f) == nd::DouseResult::Full);
  REQUIRE_FALSE(fire.douse(world, {2, 0, 0}, 1.0f));
  REQUIRE(fire.damp_tiles() == 2u);
  fire.tick(world); // испарение 1.0 за шаг
  REQUIRE(fire.damp_tiles() == 0u);
  REQUIRE(fire.douse_with_result(world, {2, 0, 0}, 1.0f) == nd::DouseResult::Ok);
}

TEST_CASE("world_fire: opt-out multipliers restore the M9 spread behaviour", "[world_fire]") {
  // ignition_heat_gain = 0 и convective_up_gain = 0 должны вернуть базовый
  // шанс flammability (0.5) независимо от температуры и вертикали. Если бы
  // надбавки игнорировали opt-out, перегретый/верхний сосед зажигались бы
  // всегда (chance >= 1) на всех seed'ах.
  int east_ignitions = 0;
  int up_ignitions = 0;
  constexpr int kSeeds = 128;
  for (std::uint64_t seed = 1; seed <= kSeeds; ++seed) {
    nd::World world;
    world.size = {5, 3, 4};

    nd::FireSystem fire;
    fire.set_seed(seed * 0x9E3779B97F4A7C15ull);
    fire.set_material(kWood, make_props(300.0f, 1.0e6f, 1.0f, 0.0f, 0.5f));
    nd::FireOptions options = fire.options();
    options.conduction = 0.0f;
    options.spread_chance = 1.0f;
    options.ignition_heat_gain = 0.0f;
    options.convective_up_gain = 0.0f;
    options.convective_down_factor = 1.0f;
    fire.set_options(options);

    const nd::Vec3i source{2, 1, 2};
    const nd::Vec3i east{3, 1, 2};
    const nd::Vec3i up{2, 1, 3};
    for (const nd::Vec3i pos : {source, east, up}) {
      world.at(pos).material = kWood;
    }
    world.at(east).temperature_dk = 60000; // максимальный перегрев
    world.at(up).temperature_dk = 3000;    // ровно порог 300 K

    REQUIRE(fire.ignite(world, source));
    fire.tick(world);
    if (fire.burning(east)) {
      ++east_ignitions;
    }
    if (fire.burning(up)) {
      ++up_ignitions;
    }
  }
  REQUIRE(east_ignitions > 16);
  REQUIRE(east_ignitions <= 96); // ожидание ~64; chance = 1 дал бы 128
  REQUIRE(up_ignitions > 16);
  REQUIRE(up_ignitions <= 96);
}

TEST_CASE("world_fire: damp tiles are a firebreak until they dry out", "[world_fire]") {
  nd::World world;
  world.size = {7, 4, 3};

  nd::FireSystem fire;
  fire.set_seed(7);
  fire.set_smoke_gas(kSmoke);
  fire.set_material(kWood, make_props(200.0f, 1.0e6f, 1.0f, 800.0f, 1.0f));

  nd::FireOptions options = fire.options();
  options.damp_evaporation_per_tick = 0.5f;
  fire.set_options(options);

  const nd::Vec3i source{1, 1, 1};
  const nd::Vec3i target{2, 1, 1};
  world.at(source).material = kWood;
  world.at(target).material = kWood;

  REQUIRE(fire.douse(world, target, 2.0f));
  REQUIRE(fire.damp_water(world, target) == 2.0f);
  REQUIRE(fire.damp_tiles() == 1u);

  REQUIRE(fire.ignite(world, source));
  for (int i = 0; i < 3; ++i) {
    fire.tick(world);
  }
  REQUIRE(fire.damp_water(world, target) > 0.0f); // 2 - 3*0.5 = 0.5
  REQUIRE_FALSE(fire.burning(target));            // мокрый тайл не зажигается

  // Мокрость испарилась — firebreak кончился, огонь снова проходит.
  for (int i = 0; i < 10 && !fire.burning(target); ++i) {
    fire.tick(world);
  }
  REQUIRE(fire.burning(target));
  REQUIRE(fire.damp_water(world, target) == 0.0f);
  REQUIRE(fire.damp_tiles() == 0u);
}

TEST_CASE("world_fire: damp tile refuses manual ignition, force overrides", "[world_fire]") {
  nd::World world;
  world.size = {4, 4, 2};

  nd::FireSystem fire;
  fire.set_material(kWood, make_props(200.0f, 100.0f, 1.0f, 100.0f, 0.0f));
  nd::FireOptions options = fire.options();
  options.damp_evaporation_per_tick = 0.0f; // мокрость не сохнет в этом тесте
  fire.set_options(options);

  const nd::Vec3i pos{1, 1, 1};
  world.at(pos).material = kWood;
  REQUIRE(fire.douse(world, pos, 1.0f));
  REQUIRE_FALSE(fire.ignite(world, pos));
  REQUIRE(fire.ignite(world, pos, true));
  REQUIRE(fire.burning(pos));

  // Смена размера мира сбрасывает мокрость вместе с активным множеством.
  world.size = {3, 3, 1};
  fire.tick(world);
  REQUIRE(fire.active_tiles() == 0u);
  REQUIRE(fire.damp_tiles() == 0u);
}

TEST_CASE("world_fire: burn hazard repeats while the tile stays hot", "[world_fire]") {
  nd::World world;
  world.size = {4, 4, 2};
  const nd::Vec3i pos{1, 1, 1};
  world.at(pos).material = kWood;

  nd::FireSystem fire;
  fire.set_material(kWood, make_props(200.0f, 1.0e6f, 1.0f, 2000.0f, 0.0f));

  nd::FireOptions options = fire.options();
  options.burn_hazard_repeat_ticks = 3;
  fire.set_options(options);
  REQUIRE(fire.ignite(world, pos));
  for (int i = 0; i < 10; ++i) {
    fire.tick(world);
  }
  // Тики 1, 4, 7, 10: первый сразу, дальше каждые 3 шага.
  REQUIRE(count_events(fire, nd::FireEventKind::BurnHazard) == 4u);

  // 0 — прежний режим: одно событие за жизнь ячейки.
  fire.reset();
  options.burn_hazard_repeat_ticks = 0;
  fire.set_options(options);
  REQUIRE(fire.ignite(world, pos));
  for (int i = 0; i < 10; ++i) {
    fire.tick(world);
  }
  REQUIRE(count_events(fire, nd::FireEventKind::BurnHazard) == 1u);
}

TEST_CASE("world_fire: hazard_repeat_does_not_starve_event_queue", "[world_fire]") {
  nd::World world;
  world.size = {128, 128, 4};

  nd::FireSystem fire;
  fire.set_seed(4242);
  // Топливо практически бесконечно, flammability 0: держим 10k активных
  // ячеек и измеряем только поток событий. Нагрев 2000 dk/s поднимает тайл
  // выше порога ожога на первом же шаге.
  fire.set_material(kWood, make_props(300.0f, 1.0e6f, 1.0f, 2000.0f, 0.0f));
  // Периодический ожог — opt-in; по умолчанию 0 (один раз за жизнь ячейки).
  REQUIRE(fire.options().burn_hazard_repeat_ticks == 0u);

  constexpr int kSide = 100; // 100 * 100 = 10 000 тайлов
  constexpr int kEarlyBurn = 8;
  for (int y = 0; y < kSide; ++y) {
    for (int x = 0; x < kSide; ++x) {
      const nd::Vec3i pos{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y), 1};
      world.at(pos).material = kWood;
      if (x == 0 && y < kEarlyBurn) {
        // Горсть тайлов выгорает на первом шаге: BurnedOut/Collapsed должны
        // остаться в очереди наравне с Ignited.
        fire.set_tile_fuel(world, pos, 1.0f);
      }
      REQUIRE(fire.ignite(world, pos));
    }
  }
  REQUIRE(fire.active_tiles() == 10'000u);

  for (int t = 0; t < 600; ++t) {
    fire.tick(world);
  }

  REQUIRE(fire.dropped_events() == 0u);
  REQUIRE(count_events(fire, nd::FireEventKind::Ignited) == 10'000u);
  REQUIRE(count_events(fire, nd::FireEventKind::BurnedOut) ==
          static_cast<std::uint32_t>(kEarlyBurn));
  REQUIRE(count_events(fire, nd::FireEventKind::Collapsed) ==
          static_cast<std::uint32_t>(kEarlyBurn));
  // Один BurnHazard на ячейку за жизнь (восемь ранних сгорели до порога).
  REQUIRE(count_events(fire, nd::FireEventKind::BurnHazard) == 10'000u - kEarlyBurn);
  REQUIRE(fire.active_tiles() == 10'000u - kEarlyBurn);
}

TEST_CASE("world_fire: repeat hazard queue keeps 10k burned-out events (M47-FIRE-01)",
          "[world_fire]") {
  nd::World world;
  world.size = {128, 128, 4};

  nd::FireSystem fire;
  fire.set_seed(4242);
  // Короткое топливо (выгорает за ~7 шагов) и периодический ожог каждые 4
  // шага: 10k ячеек дают 1–2 BurnHazard каждая, поток событий укладывается в
  // kFireMaxQueuedEvents без вытеснения Ignited/BurnedOut/Collapsed.
  fire.set_material(kWood, make_props(300.0f, 4.0f, 1.0f, 2000.0f, 0.0f));
  nd::FireOptions options = fire.options();
  options.burn_hazard_repeat_ticks = 4;
  fire.set_options(options);

  constexpr int kSide = 100; // 100 * 100 = 10 000 тайлов
  for (int y = 0; y < kSide; ++y) {
    for (int x = 0; x < kSide; ++x) {
      const nd::Vec3i pos{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y), 1};
      world.at(pos).material = kWood;
      REQUIRE(fire.ignite(world, pos));
    }
  }
  REQUIRE(fire.active_tiles() == 10'000u);

  for (int t = 0; t < 600; ++t) {
    fire.tick(world);
  }

  REQUIRE(fire.dropped_events() == 0u);
  REQUIRE(count_events(fire, nd::FireEventKind::Ignited) == 10'000u);
  REQUIRE(count_events(fire, nd::FireEventKind::BurnedOut) == 10'000u);
  REQUIRE(count_events(fire, nd::FireEventKind::Collapsed) == 10'000u);
  REQUIRE(fire.active_tiles() == 0u);
}
