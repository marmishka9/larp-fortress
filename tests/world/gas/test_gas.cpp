// tests/world/gas/test_gas.cpp — тесты задачи M9-GAS-01.
//
// Зона: tests/world/gas/** (AGENTS.md §2). Покрытие:
//   * диффузия из источника по 6-соседству: концентрация источника падает,
//     газ уходит соседям, суммарная концентрация сохраняется;
//   * замкнутая комната (непроницаемые стены) держит газ, наружу не утекает;
//   * вентиляция вытягивает газ и держит свой тайл пустым;
//   * источники добавляют газ за шаг и исчерпываются по счётчику;
//   * метан рядом с источником огня даёт событие Explosive один раз;
//   * 10k активных тайлов за шаг укладываются в бюджет (2 мс Release, 10 мс
//     Debug — docs/PERFORMANCE.md §2, acceptance M9-GAS-01);
//   * повторное создание/уничтожение и смена размера мира не текут
//     (проверяется ASan-сборкой).

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "contracts/world.hpp"
#include "gas_system.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

constexpr nd::DefId kSmoke = 1;
constexpr nd::DefId kMethane = 2;

nd::GasProps make_props(float diffusion, float ignition_k = 0.0f, bool explosive = false,
                        std::uint8_t explosive_conc = 96) {
  nd::GasProps props;
  props.diffusion = diffusion;
  props.ignition_k = ignition_k;
  props.explosive = explosive;
  props.explosive_conc = explosive_conc;
  return props;
}

void block_tile(nd::World& world, nd::Vec3i pos) {
  world.at(pos).flags = static_cast<std::uint16_t>(world.at(pos).flags | nd::kGasTileFlagBlocking);
}

// Комната 3x3x1 в мире 7x7x3: стены x=1/5, y=1/5 и z=0/2, интерьер 2..4.
void make_room(nd::World& world) {
  for (int y = 1; y <= 5; ++y) {
    for (int x = 1; x <= 5; ++x) {
      block_tile(world, {static_cast<std::int16_t>(x), static_cast<std::int16_t>(y), 0});
      block_tile(world, {static_cast<std::int16_t>(x), static_cast<std::int16_t>(y), 2});
    }
  }
  for (int y = 1; y <= 5; ++y) {
    for (int z = 0; z <= 2; ++z) {
      block_tile(world, {1, static_cast<std::int16_t>(y), static_cast<std::int16_t>(z)});
      block_tile(world, {5, static_cast<std::int16_t>(y), static_cast<std::int16_t>(z)});
    }
  }
  for (int x = 1; x <= 5; ++x) {
    for (int z = 0; z <= 2; ++z) {
      block_tile(world, {static_cast<std::int16_t>(x), 1, static_cast<std::int16_t>(z)});
      block_tile(world, {static_cast<std::int16_t>(x), 5, static_cast<std::int16_t>(z)});
    }
  }
}

bool inside_room(nd::Vec3i p) {
  return p.x >= 2 && p.x <= 4 && p.y >= 2 && p.y <= 4 && p.z == 1;
}

std::uint32_t count_events(const nd::GasSystem& gas, nd::GasEventKind kind) {
  std::uint32_t count = 0;
  for (const nd::GasEvent& event : gas.events()) {
    if (event.kind == kind) {
      ++count;
    }
  }
  return count;
}

// Сумма газа внутри комнаты: если она меньше общего итога, газ утёк в стены.
std::uint64_t room_total(const nd::GasSystem& gas) {
  std::uint64_t total = 0;
  for (int y = 2; y <= 4; ++y) {
    for (int x = 2; x <= 4; ++x) {
      total +=
          gas.total_concentration({static_cast<std::int16_t>(x), static_cast<std::int16_t>(y), 1});
    }
  }
  return total;
}

} // namespace

TEST_CASE("world_gas: gas diffuses from a source and its concentration falls", "[world_gas]") {
  nd::World world;
  world.size = {5, 5, 1};

  nd::GasSystem gas;
  REQUIRE(gas.set_gas(kSmoke, make_props(0.25f)));

  REQUIRE(gas.emit(world, {2, 2, 0}, kSmoke, 200));
  REQUIRE(gas.active_tiles() == 1u);
  REQUIRE(gas.concentration({2, 2, 0}, kSmoke) == 200u);
  REQUIRE(gas.total_concentration() == 200u);

  gas.tick(world);

  // Источник отдал часть газа соседям, но не исчез.
  REQUIRE(gas.concentration({2, 2, 0}, kSmoke) < 200u);
  REQUIRE(gas.concentration({2, 2, 0}, kSmoke) > 0u);
  // Плоский слой: центр + 4 соседа по осям (z — граница мира).
  REQUIRE(gas.active_tiles() == 5u);
  std::uint32_t neighbour_gas = 0;
  neighbour_gas += gas.concentration({1, 2, 0}, kSmoke);
  neighbour_gas += gas.concentration({3, 2, 0}, kSmoke);
  neighbour_gas += gas.concentration({2, 1, 0}, kSmoke);
  neighbour_gas += gas.concentration({2, 3, 0}, kSmoke);
  REQUIRE(neighbour_gas > 0u);
  // Диффузия консервативна.
  REQUIRE(gas.total_concentration() == 200u);

  // Tile::gas/gas_conc — доминирующий газ тайла (сейв и оверлей).
  REQUIRE(world.at({2, 2, 0}).gas == kSmoke);
  REQUIRE(world.at({2, 2, 0}).gas_conc == gas.concentration({2, 2, 0}, kSmoke));
}

TEST_CASE("world_gas: a closed room holds its gas", "[world_gas]") {
  nd::World world;
  world.size = {7, 7, 3};
  make_room(world);

  nd::GasSystem gas;
  REQUIRE(gas.set_gas(kSmoke, make_props(0.25f)));
  REQUIRE_FALSE(gas.emit(world, {1, 3, 1}, kSmoke, 10)); // стена непроницаема
  REQUIRE(gas.emit(world, {3, 3, 1}, kSmoke, 200));

  const std::uint64_t before = gas.total_concentration();
  REQUIRE(before == 200u);

  for (int tick = 0; tick < 30; ++tick) {
    gas.tick(world);
  }

  REQUIRE(gas.total_concentration() == before);       // ничего не потеряно
  REQUIRE(room_total(gas) == before);                 // и не утекло сквозь стены
  REQUIRE(gas.concentration({2, 2, 1}, kSmoke) > 0u); // газ разошёлся по комнате

  // Вне комнаты газа нет.
  for (int y = 0; y < 7; ++y) {
    for (int x = 0; x < 7; ++x) {
      const nd::Vec3i pos{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y), 1};
      if (!inside_room(pos)) {
        REQUIRE(gas.total_concentration(pos) == 0u);
      }
    }
  }
}

TEST_CASE("world_gas: ventilation extracts gas and clears its tile", "[world_gas]") {
  nd::World world;
  world.size = {7, 7, 3};
  make_room(world);

  nd::GasSystem gas;
  REQUIRE(gas.set_gas(kSmoke, make_props(0.25f)));
  REQUIRE(gas.set_vent({3, 3, 1}, 32));
  REQUIRE(gas.vent_rate({3, 3, 1}) == 32u);
  REQUIRE(gas.vent_count() == 1u);
  REQUIRE(gas.emit(world, {3, 3, 1}, kSmoke, 200));

  for (int tick = 0; tick < 60; ++tick) {
    gas.tick(world);
  }

  REQUIRE(gas.total_concentration() < 50u); // вытянуто почти всё
  REQUIRE(gas.extracted_units() > 0u);
  REQUIRE(gas.concentration({3, 3, 1}, kSmoke) <= 1u); // вент-тайл практически пуст

  // Вентиляция — сток, который можно снять.
  REQUIRE(gas.clear_vent({3, 3, 1}));
  REQUIRE(gas.vent_count() == 0u);
  REQUIRE(gas.vent_rate({3, 3, 1}) == 0u);
}

TEST_CASE("world_gas: a source adds gas each step and expires", "[world_gas]") {
  nd::World world;
  world.size = {3, 3, 1};

  nd::GasSystem gas;
  // Диффузия выключена: проверяем только поведение источника.
  REQUIRE(gas.set_gas(kSmoke, make_props(0.0f)));
  REQUIRE(gas.add_source({1, 1, 0}, kSmoke, 5, 3));
  REQUIRE(gas.source_count() == 1u);

  gas.tick(world);
  REQUIRE(gas.concentration({1, 1, 0}, kSmoke) == 5u);

  gas.tick(world);
  gas.tick(world);
  REQUIRE(gas.concentration({1, 1, 0}, kSmoke) == 15u);

  // Источник исчерпан по счётчику шагов.
  gas.tick(world);
  REQUIRE(gas.concentration({1, 1, 0}, kSmoke) == 15u);
  REQUIRE(gas.source_count() == 0u);
  REQUIRE(gas.clear_sources({1, 1, 0}) == 0u);

  // Бесконечный источник: растёт, пока есть место в тайле.
  REQUIRE(gas.add_source({2, 1, 0}, kSmoke, 100));
  for (int tick = 0; tick < 5; ++tick) {
    gas.tick(world);
  }
  REQUIRE(gas.concentration({2, 1, 0}, kSmoke) <= static_cast<std::uint8_t>(nd::kGasMaxConc));
  REQUIRE(gas.clear_sources({2, 1, 0}) == 1u);
}

TEST_CASE("world_gas: methane next to an ignition source raises one hazard event", "[world_gas]") {
  nd::World world;
  world.size = {4, 4, 2};

  nd::GasSystem gas;
  // Метан: воспламеняется при 810 K, взрывоопасный порог 32.
  REQUIRE(gas.set_gas(kMethane, make_props(0.0f, 810.0f, true, 32)));
  REQUIRE(gas.emit(world, {1, 1, 1}, kMethane, 200));
  REQUIRE(count_events(gas, nd::GasEventKind::Explosive) == 0u);

  gas.tick(world); // источника огня нет — события нет
  REQUIRE(count_events(gas, nd::GasEventKind::Explosive) == 0u);

  // Сосед стал источником огня: 900 K > ignition_k метана.
  world.at({2, 1, 1}).temperature_dk = 9000;
  gas.clear_events();
  gas.tick(world);
  REQUIRE(count_events(gas, nd::GasEventKind::Explosive) == 1u);
  REQUIRE(gas.events().front().pos.x == 1);
  REQUIRE(gas.events().front().gas == kMethane);

  // Повторно не спамим: флаг уже стоит.
  gas.clear_events();
  gas.tick(world);
  REQUIRE(count_events(gas, nd::GasEventKind::Explosive) == 0u);

  // Убрали огонь — флаг сбрасывается, новых событий нет.
  world.at({2, 1, 1}).temperature_dk = nd::kRoomTemperatureDk;
  gas.clear_events();
  gas.tick(world);
  REQUIRE(count_events(gas, nd::GasEventKind::Explosive) == 0u);
}

TEST_CASE("world_gas: 10k active tiles fit the 1 Hz budget", "[world_gas]") {
  nd::World world;
  // Ровно 100x100x1: у краевых тайлов соседей за границей нет, а внутри
  // плоскости концентрация одинакова, поэтому переносов нет и активное
  // множество остаётся ровно 10k — меряем стоимость шага, а не его рост.
  world.size = {100, 100, 1};

  nd::GasSystem gas;
  REQUIRE(gas.set_gas(kSmoke, make_props(0.25f)));

  constexpr int kSide = 100; // 100 * 100 = 10 000 тайлов
  for (int y = 0; y < kSide; ++y) {
    for (int x = 0; x < kSide; ++x) {
      const nd::Vec3i pos{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y), 0};
      REQUIRE(gas.emit(world, pos, kSmoke, 200));
    }
  }
  REQUIRE(gas.active_tiles() == 10'000u);
  gas.clear_events();

  constexpr int kTicks = 30;
  std::vector<double> samples;
  samples.reserve(kTicks);
  for (int tick = 0; tick < kTicks; ++tick) {
    const auto start = std::chrono::steady_clock::now();
    gas.tick(world);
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
  constexpr double kBudgetMs = 2.0;
#else
  constexpr double kBudgetMs = 5.0; // acceptance M9-GAS-02: 10k тайлов < 5 мс Debug
#endif

  std::printf("world_gas: 10k tiles avg %.3f ms, p95 %.3f ms (budget %.1f ms)\n", avg_ms, p95_ms,
              kBudgetMs);

  REQUIRE(avg_ms < kBudgetMs);
  REQUIRE(p95_ms < kBudgetMs);
  REQUIRE(gas.active_tiles() == 10'000u); // ни один тайл не потерялся
}

TEST_CASE("world_gas: repeated create/destroy and resize do not leak", "[world_gas]") {
  for (int iteration = 0; iteration < 16; ++iteration) {
    nd::World world;
    world.size = {16, 16, 4};

    nd::GasSystem gas;
    REQUIRE(gas.set_gas(kSmoke, make_props(0.25f)));
    // Источник и вентиляция вне нового (уменьшенного) мира: после смены
    // размера они не должны оживить активное множество.
    REQUIRE(gas.add_source({12, 12, 3}, kSmoke, 8));
    REQUIRE(gas.set_vent({13, 13, 3}, 4));

    for (int y = 4; y < 8; ++y) {
      for (int x = 4; x < 8; ++x) {
        REQUIRE(gas.emit(world, {static_cast<std::int16_t>(x), static_cast<std::int16_t>(y), 1},
                         kSmoke, 50));
      }
    }
    for (int tick = 0; tick < 3; ++tick) {
      gas.tick(world);
    }

    // Смена размера мира сбрасывает активное множество, а не оставляет
    // висящие индексы за пределами нового индекса.
    world.size = {8, 8, 2};
    gas.tick(world);
    REQUIRE(gas.active_tiles() == 0u);
    REQUIRE_FALSE(gas.is_active({4, 4, 1}));
    REQUIRE(gas.total_concentration() == 0u);
  }
}
