// tests/worldgen/history/test_history.cpp — тесты M8-HIST-01.
//
// Зона: tests/worldgen/history/** (AGENTS.md §2). Покрытие:
//   * детерминизм: один seed -> одинаковые события/фракции и faction-id в карте;
//     другой seed -> другой результат;
//   * диапазон/сортировка: year в [0, years), events отсортированы по году,
//     site — валидный индекс ячейки;
//   * присутствие всех типов событий (поселение/война/эпидемия/миграция);
//   * статистика согласована с массивом событий и производными объектами;
//   * границы малой карты: маленький размер, годы=1, карта без суши.
//
// Тесты не зависят от src/worldgen/global/** — карта строится синтетически,
// чтобы зона оставалась самодостаточной.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "history.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

// Синтетическая карта: почти вся суша, ~4% воды для реализма. Зависит только
// от (x, y), поэтому два вызова дают одинаковый WorldMap.
nd::WorldMap make_map(std::int32_t size) {
  nd::WorldMap map;
  map.width = size;
  map.height = size;
  map.cells.resize(static_cast<std::size_t>(size) * static_cast<std::size_t>(size));
  for (std::int32_t y = 0; y < size; ++y) {
    for (std::int32_t x = 0; x < size; ++x) {
      const std::uint32_t hash =
          static_cast<std::uint32_t>(x) * 73856093u ^ static_cast<std::uint32_t>(y) * 19349663u;
      const std::uint32_t value = hash % 1000u;
      nd::WorldCell& cell = map.cells[static_cast<std::size_t>(y) * static_cast<std::size_t>(size) +
                                      static_cast<std::size_t>(x)];
      if (value < 40u) {
        cell.elevation_m = 0;
        cell.biome = 0;
      } else {
        cell.elevation_m = static_cast<std::uint16_t>(30u + value % 1200u);
        cell.biome = static_cast<std::uint8_t>(1u + value % 12u);
      }
      cell.moisture = static_cast<std::uint16_t>(100u + value % 900u);
      cell.temperature_dk = static_cast<std::uint16_t>(2500u + value % 800u);
      cell.faction = 0;
      cell.site_flags = 0;
    }
  }
  return map;
}

nd::WorldMap make_water_map(std::int32_t size) {
  nd::WorldMap map;
  map.width = size;
  map.height = size;
  map.cells.resize(static_cast<std::size_t>(size) * static_cast<std::size_t>(size));
  for (nd::WorldCell& cell : map.cells) {
    cell.elevation_m = 0;
    cell.biome = 0;
  }
  return map;
}

bool same_event(const nd::HistoryEvent& a, const nd::HistoryEvent& b) {
  return a.year == b.year && a.kind == b.kind && a.a == b.a && a.b == b.b && a.site == b.site &&
         a.payload == b.payload;
}

bool same_events(const std::vector<nd::HistoryEvent>& a, const std::vector<nd::HistoryEvent>& b) {
  if (a.size() != b.size()) {
    return false;
  }
  for (std::size_t index = 0; index < a.size(); ++index) {
    if (!same_event(a[index], b[index])) {
      return false;
    }
  }
  return true;
}

bool same_factions(const std::vector<nd::HistoryFaction>& a,
                   const std::vector<nd::HistoryFaction>& b) {
  if (a.size() != b.size()) {
    return false;
  }
  for (std::size_t index = 0; index < a.size(); ++index) {
    if (a[index].id != b[index].id || a[index].seat != b[index].seat ||
        a[index].settlements != b[index].settlements ||
        a[index].population != b[index].population) {
      return false;
    }
  }
  return true;
}

bool same_settlements(const std::vector<nd::HistorySettlement>& a,
                      const std::vector<nd::HistorySettlement>& b) {
  if (a.size() != b.size()) {
    return false;
  }
  for (std::size_t index = 0; index < a.size(); ++index) {
    if (a[index].site != b[index].site || a[index].owner != b[index].owner ||
        a[index].founded_year != b[index].founded_year ||
        a[index].population != b[index].population) {
      return false;
    }
  }
  return true;
}

bool same_faction_ids(const nd::WorldMap& a, const nd::WorldMap& b) {
  if (a.cells.size() != b.cells.size()) {
    return false;
  }
  for (std::size_t index = 0; index < a.cells.size(); ++index) {
    if (a.cells[index].faction != b.cells[index].faction) {
      return false;
    }
  }
  return true;
}

std::uint32_t count_kind(const std::vector<nd::HistoryEvent>& events, std::uint16_t kind) {
  std::uint32_t count = 0;
  for (const nd::HistoryEvent& event : events) {
    if (event.kind == kind) {
      ++count;
    }
  }
  return count;
}

} // namespace

TEST_CASE("worldgen_history: same seed reproduces events and faction ids", "[worldgen_history]") {
  nd::WorldMap first_map = make_map(128);
  nd::WorldMap second_map = make_map(128);
  nd::WorldMap other_map = make_map(128);

  const nd::HistoryConfig config{0x5EED1234ull, 30u, 7u, 0u};
  const nd::HistoryResult first = nd::HistoryGenerator(config).generate(first_map);
  const nd::HistoryResult second = nd::HistoryGenerator(config).generate(second_map);

  nd::HistoryConfig other_config = config;
  other_config.seed = 0x5EED5678ull;
  const nd::HistoryResult other = nd::HistoryGenerator(other_config).generate(other_map);

  REQUIRE(!first.events.empty());
  REQUIRE(same_events(first.events, second.events));
  REQUIRE(same_factions(first.factions, second.factions));
  REQUIRE(same_settlements(first.settlements, second.settlements));
  REQUIRE(same_faction_ids(first_map, second_map));

  const bool identical =
      same_events(first.events, other.events) && same_factions(first.factions, other.factions);
  REQUIRE_FALSE(identical);
}

TEST_CASE("worldgen_history: events are in [0, years) and sorted by year", "[worldgen_history]") {
  nd::WorldMap map = make_map(128);
  const nd::HistoryConfig config{0xA11CEull, 30u, 7u, 0u};
  const nd::HistoryResult history = nd::HistoryGenerator(config).generate(map);

  REQUIRE(!history.events.empty());
  std::uint32_t previous_year = 0;
  bool first_event = true;
  for (const nd::HistoryEvent& event : history.events) {
    REQUIRE(event.year < config.years);
    REQUIRE(event.site < map.cells.size());
    if (!first_event) {
      REQUIRE(previous_year <= event.year);
    }
    previous_year = event.year;
    first_event = false;
  }
}

TEST_CASE("worldgen_history: all event kinds appear over 30 years", "[worldgen_history]") {
  nd::WorldMap map = make_map(128);
  const nd::HistoryConfig config{0xB10DEull, 30u, 7u, 24u};
  const nd::HistoryResult history = nd::HistoryGenerator(config).generate(map);

  REQUIRE(count_kind(history.events, nd::kHistoryEventSettlementFounded) >= 1u);
  REQUIRE(count_kind(history.events, nd::kHistoryEventWarStart) >= 1u);
  REQUIRE(count_kind(history.events, nd::kHistoryEventWarEnd) >= 1u);
  REQUIRE(count_kind(history.events, nd::kHistoryEventPlague) >= 1u);
  REQUIRE(count_kind(history.events, nd::kHistoryEventMigration) >= 1u);

  REQUIRE(history.stats.wars_started >= 1u);
  REQUIRE(history.stats.wars_ended >= 1u);
  REQUIRE(history.stats.plagues >= 1u);
  REQUIRE(history.stats.migrations >= 1u);
  REQUIRE(history.stats.settlements_founded >= 1u);
}

TEST_CASE("worldgen_history: stats agree with the event array", "[worldgen_history]") {
  nd::WorldMap map = make_map(128);
  const nd::HistoryConfig config{0xC0FFEEull, 30u, 7u, 0u};
  const nd::HistoryResult history = nd::HistoryGenerator(config).generate(map);

  const nd::HistoryStats tally = nd::tally_history_events(history.events);
  REQUIRE(history.stats.total_events == history.events.size());
  REQUIRE(history.stats.total_events == tally.total_events);
  REQUIRE(history.stats.settlements_founded == tally.settlements_founded);
  REQUIRE(history.stats.wars_started == tally.wars_started);
  REQUIRE(history.stats.wars_ended == tally.wars_ended);
  REQUIRE(history.stats.plagues == tally.plagues);
  REQUIRE(history.stats.migrations == tally.migrations);

  REQUIRE(history.stats.settlements_founded ==
          count_kind(history.events, nd::kHistoryEventSettlementFounded));
  REQUIRE(history.stats.wars_started == count_kind(history.events, nd::kHistoryEventWarStart));
  REQUIRE(history.stats.wars_ended == count_kind(history.events, nd::kHistoryEventWarEnd));

  REQUIRE(history.stats.factions == history.factions.size());
  REQUIRE(history.stats.settlements == history.settlements.size());

  std::uint64_t sum = 0;
  for (const nd::HistoryFaction& faction : history.factions) {
    sum += faction.population;
  }
  REQUIRE(history.stats.final_population == sum);

  // Запросы согласованы с общим массивом.
  const std::vector<nd::HistoryEvent> in_year = history.events_in_year(0);
  for (const nd::HistoryEvent& event : in_year) {
    REQUIRE(event.year == 0u);
  }
  if (!history.settlements.empty()) {
    const std::uint32_t site = history.settlements.front().site;
    const std::vector<nd::HistoryEvent> at_site = history.events_at_site(site);
    REQUIRE(!at_site.empty());
    for (const nd::HistoryEvent& event : at_site) {
      REQUIRE(event.site == site);
    }
  }
}

TEST_CASE("worldgen_history: small map and edge configurations stay valid", "[worldgen_history]") {
  // Малая карта, несколько лет: генерация не падает, инварианты держатся.
  nd::WorldMap small_map = make_map(16);
  const nd::HistoryConfig small_config{0x515151ull, 5u, 7u, 0u};
  const nd::HistoryResult small = nd::HistoryGenerator(small_config).generate(small_map);
  REQUIRE(small.factions.size() <= nd::kMaxHistoryFactions);
  for (const nd::HistoryEvent& event : small.events) {
    REQUIRE(event.year < small_config.years);
    REQUIRE(event.site < small_map.cells.size());
  }
  for (const nd::HistorySettlement& settlement : small.settlements) {
    REQUIRE(settlement.site < small_map.cells.size());
  }

  // Годы=1: допустим только год 0.
  nd::WorldMap one_year_map = make_map(16);
  nd::HistoryConfig one_year_config = small_config;
  one_year_config.years = 1u;
  const nd::HistoryResult one_year = nd::HistoryGenerator(one_year_config).generate(one_year_map);
  for (const nd::HistoryEvent& event : one_year.events) {
    REQUIRE(event.year == 0u);
  }

  // Карта без суши: пустой результат, faction-id не трогаются, статистика пустая.
  nd::WorldMap water_map = make_water_map(12);
  const nd::HistoryResult water = nd::HistoryGenerator(small_config).generate(water_map);
  REQUIRE(water.events.empty());
  REQUIRE(water.factions.empty());
  REQUIRE(water.settlements.empty());
  REQUIRE(water.stats.total_events == 0u);
  for (const nd::WorldCell& cell : water_map.cells) {
    REQUIRE(cell.faction == 0u);
  }
}

TEST_CASE("worldgen_history: repeated generate is idempotent for events and flags",
          "[worldgen_history]") {
  nd::WorldMap map = make_map(128);
  const nd::HistoryConfig config{0x1D3E701ull, 30u, 7u, 0u};

  const nd::HistoryResult first = nd::HistoryGenerator(config).generate(map);
  REQUIRE(!first.events.empty());

  std::vector<std::uint32_t> first_flags(map.cells.size());
  std::vector<nd::FactionId> first_factions(map.cells.size());
  for (std::size_t index = 0; index < map.cells.size(); ++index) {
    first_flags[index] = map.cells[index].site_flags;
    first_factions[index] = map.cells[index].faction;
  }

  const nd::HistoryResult second = nd::HistoryGenerator(config).generate(map);

  // Повторный вызов по уже размеченной карте не меняет события, settlement-биты
  // и faction-id (фракции переиспользуются).
  REQUIRE(same_events(first.events, second.events));
  REQUIRE(same_settlements(first.settlements, second.settlements));
  for (std::size_t index = 0; index < map.cells.size(); ++index) {
    REQUIRE(map.cells[index].site_flags == first_flags[index]);
    REQUIRE(map.cells[index].faction == first_factions[index]);
  }
  REQUIRE(second.stats.total_events == first.stats.total_events);
}

TEST_CASE("worldgen_history: existing faction ids are preserved", "[worldgen_history]") {
  nd::WorldMap map = make_map(128);
  const std::int32_t half = map.width / 2;

  // Предзаданные фракции на суше: левая половина -> 3, правая -> 5.
  for (std::int32_t y = 0; y < map.height; ++y) {
    for (std::int32_t x = 0; x < map.width; ++x) {
      nd::WorldCell& cell =
          map.cells[static_cast<std::size_t>(y) * static_cast<std::size_t>(map.width) +
                    static_cast<std::size_t>(x)];
      if (cell.elevation_m != 0) {
        cell.faction = static_cast<nd::FactionId>(x < half ? 3 : 5);
      }
    }
  }

  std::vector<nd::FactionId> before(map.cells.size());
  for (std::size_t index = 0; index < map.cells.size(); ++index) {
    before[index] = map.cells[index].faction;
  }

  const nd::HistoryConfig config{0x1D3E702ull, 30u, 7u, 20u};
  const nd::HistoryResult history = nd::HistoryGenerator(config).generate(map);

  // faction-id входной карты не перезаписаны.
  for (std::size_t index = 0; index < map.cells.size(); ++index) {
    REQUIRE(map.cells[index].faction == before[index]);
    REQUIRE((map.cells[index].faction == 0 || map.cells[index].faction == 3 ||
             map.cells[index].faction == 5));
  }

  // Фракции — ровно переиспользованные id 3 и 5, без новых.
  REQUIRE(history.factions.size() == 2u);
  REQUIRE(history.factions[0].id == 3u);
  REQUIRE(history.factions[1].id == 5u);
  for (const nd::HistorySettlement& settlement : history.settlements) {
    REQUIRE((settlement.owner == 3u || settlement.owner == 5u));
  }
}

TEST_CASE("worldgen_history: WarStart payload bounded by settlements founded by then",
          "[worldgen_history]") {
  nd::WorldMap map = make_map(128);
  const nd::HistoryConfig config{0x1D3E703ull, 30u, 7u, 24u};
  const nd::HistoryResult history = nd::HistoryGenerator(config).generate(map);

  bool saw_war = false;
  for (const nd::HistoryEvent& event : history.events) {
    if (event.kind != nd::kHistoryEventWarStart) {
      continue;
    }
    saw_war = true;
    std::uint32_t founded_by_then = 0;
    for (const nd::HistorySettlement& settlement : history.settlements) {
      if (settlement.owner == event.a && settlement.founded_year <= event.year) {
        ++founded_by_then;
      }
    }
    REQUIRE(event.payload <= founded_by_then);
  }
  REQUIRE(saw_war);
}

TEST_CASE("worldgen_history: events_at_site(0) excludes war sentinel events",
          "[worldgen_history]") {
  nd::WorldMap map = make_map(128);
  const nd::HistoryConfig config{0x1D3E704ull, 30u, 7u, 24u};
  const nd::HistoryResult history = nd::HistoryGenerator(config).generate(map);

  // Войны существуют и пишутся с site = 0.
  std::uint32_t war_events_at_zero = 0;
  for (const nd::HistoryEvent& event : history.events) {
    if ((event.kind == nd::kHistoryEventWarStart || event.kind == nd::kHistoryEventWarEnd) &&
        event.site == 0u) {
      ++war_events_at_zero;
    }
  }
  REQUIRE(war_events_at_zero >= 1u);

  // Но запрос по сайту 0 их не возвращает.
  const std::vector<nd::HistoryEvent> at_zero = history.events_at_site(0);
  for (const nd::HistoryEvent& event : at_zero) {
    REQUIRE(event.site == 0u);
    REQUIRE(event.kind != nd::kHistoryEventWarStart);
    REQUIRE(event.kind != nd::kHistoryEventWarEnd);
  }
}
