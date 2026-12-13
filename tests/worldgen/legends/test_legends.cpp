// tests/worldgen/legends/test_legends.cpp — тесты M8-LEGENDS-01.
//
// Зона: tests/worldgen/legends/** (AGENTS.md §2). Покрытие:
//   * детерминизм: один seed -> побайтно одинаковый LegendsResult; другой seed
//     -> другой результат;
//   * пустая история (и история без событий) -> пустые легенды без падения;
//   * все три типа сущностей (герои/артефакты/осады) на синтетической истории;
//   * ссылки валидны: faction/attacker/defender/owner — id из history.factions,
//     origin_site/site — сайты из history.settlements;
//   * сквозной прогон HistoryGenerator -> LegendsGenerator;
//   * ограничения LegendsConfig::max_*.
//
// Синтетическая история не зависит от GlobalMap/HistoryGenerator, чтобы тест
// зоны оставался самодостаточным; сквозной кейс отдельно проверяет стык.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "history.hpp"
#include "legends.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

nd::HistoryEvent make_event(std::uint32_t year, std::uint16_t kind, nd::FactionId a,
                            nd::FactionId b, std::uint32_t site, std::uint32_t payload) {
  nd::HistoryEvent event;
  event.year = year;
  event.kind = kind;
  event.a = a;
  event.b = b;
  event.site = site;
  event.payload = payload;
  return event;
}

// Богатая история: три фракции, три поселения, две войны, эпидемия и миграция.
// События уже в каноническом порядке HistoryResult (год, kind, site, a, b,
// payload).
nd::HistoryResult make_rich_history() {
  nd::HistoryResult history;

  history.factions.push_back(nd::HistoryFaction{1, 10, 1, 500});
  history.factions.push_back(nd::HistoryFaction{2, 20, 1, 400});
  history.factions.push_back(nd::HistoryFaction{3, 30, 1, 300});

  history.settlements.push_back(nd::HistorySettlement{100, 1, 0, 500});
  history.settlements.push_back(nd::HistorySettlement{200, 2, 1, 400});
  history.settlements.push_back(nd::HistorySettlement{300, 3, 2, 300});

  history.events.push_back(make_event(0, nd::kHistoryEventSettlementFounded, 1, 0, 100, 500));
  history.events.push_back(make_event(1, nd::kHistoryEventSettlementFounded, 2, 0, 200, 400));
  history.events.push_back(make_event(2, nd::kHistoryEventSettlementFounded, 3, 0, 300, 300));
  history.events.push_back(make_event(5, nd::kHistoryEventWarStart, 1, 2, 0, 1));
  history.events.push_back(make_event(7, nd::kHistoryEventWarEnd, 1, 2, 0, 2));
  history.events.push_back(make_event(8, nd::kHistoryEventPlague, 2, 0, 200, 100));
  history.events.push_back(make_event(9, nd::kHistoryEventMigration, 3, 1, 300, 20));
  history.events.push_back(make_event(10, nd::kHistoryEventWarStart, 3, 1, 0, 1));
  history.events.push_back(make_event(12, nd::kHistoryEventWarEnd, 3, 1, 0, 2));

  history.stats = nd::tally_history_events(history.events);
  return history;
}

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

bool same_figure(const nd::LegendaryFigure& a, const nd::LegendaryFigure& b) {
  return a.name == b.name && a.faction == b.faction && a.birth_year == b.birth_year &&
         a.death_year == b.death_year && a.deeds == b.deeds;
}

bool same_artifact(const nd::Artifact& a, const nd::Artifact& b) {
  return a.name == b.name && a.origin_site == b.origin_site && a.year == b.year &&
         a.owner_faction == b.owner_faction;
}

bool same_siege(const nd::Siege& a, const nd::Siege& b) {
  return a.site == b.site && a.attacker == b.attacker && a.defender == b.defender &&
         a.year == b.year && a.duration_years == b.duration_years && a.outcome == b.outcome;
}

bool same_result(const nd::LegendsResult& a, const nd::LegendsResult& b) {
  if (a.stats.total_events != b.stats.total_events || a.stats.figures != b.stats.figures ||
      a.stats.artifacts != b.stats.artifacts || a.stats.sieges != b.stats.sieges ||
      a.stats.factions_with_figures != b.stats.factions_with_figures) {
    return false;
  }
  if (a.figures.size() != b.figures.size() || a.artifacts.size() != b.artifacts.size() ||
      a.sieges.size() != b.sieges.size()) {
    return false;
  }
  for (std::size_t index = 0; index < a.figures.size(); ++index) {
    if (!same_figure(a.figures[index], b.figures[index])) {
      return false;
    }
  }
  for (std::size_t index = 0; index < a.artifacts.size(); ++index) {
    if (!same_artifact(a.artifacts[index], b.artifacts[index])) {
      return false;
    }
  }
  for (std::size_t index = 0; index < a.sieges.size(); ++index) {
    if (!same_siege(a.sieges[index], b.sieges[index])) {
      return false;
    }
  }
  return true;
}

bool has_faction(const nd::HistoryResult& history, nd::FactionId id) {
  for (const nd::HistoryFaction& faction : history.factions) {
    if (faction.id == id) {
      return true;
    }
  }
  return false;
}

bool has_site(const nd::HistoryResult& history, std::uint32_t site) {
  for (const nd::HistorySettlement& settlement : history.settlements) {
    if (settlement.site == site) {
      return true;
    }
  }
  return false;
}

bool result_is_empty(const nd::LegendsResult& result) {
  return result.figures.empty() && result.artifacts.empty() && result.sieges.empty() &&
         result.stats.figures == 0 && result.stats.artifacts == 0 && result.stats.sieges == 0 &&
         result.stats.factions_with_figures == 0;
}

} // namespace

TEST_CASE("worldgen_legends: build is deterministic from seed and history", "[worldgen_legends]") {
  const nd::HistoryResult history = make_rich_history();

  const nd::LegendsResult first =
      nd::LegendsGenerator(nd::LegendsConfig{1234u, 64u, 64u, 64u}).build(history);
  const nd::LegendsResult second =
      nd::LegendsGenerator(nd::LegendsConfig{1234u, 64u, 64u, 64u}).build(history);
  REQUIRE(same_result(first, second));
  REQUIRE(first.stats.total_events == history.events.size());

  const nd::LegendsResult other_seed =
      nd::LegendsGenerator(nd::LegendsConfig{9999u, 64u, 64u, 64u}).build(history);
  REQUIRE_FALSE(same_result(first, other_seed));
  // Скелет легенд тот же (история одна), но имена/годы зависят от seed.
  REQUIRE(first.figures.size() == other_seed.figures.size());
  REQUIRE(first.sieges.size() == other_seed.sieges.size());
}

TEST_CASE("worldgen_legends: empty history gives empty legends", "[worldgen_legends]") {
  const nd::HistoryResult history;
  const nd::LegendsResult result =
      nd::LegendsGenerator(nd::LegendsConfig{42u, 64u, 64u, 64u}).build(history);
  REQUIRE(result_is_empty(result));
  REQUIRE(result.stats.total_events == 0);
}

TEST_CASE("worldgen_legends: settlements without events give empty legends", "[worldgen_legends]") {
  nd::HistoryResult history;
  history.factions.push_back(nd::HistoryFaction{1, 10, 1, 100});
  history.settlements.push_back(nd::HistorySettlement{100, 1, 0, 100});

  const nd::LegendsResult result =
      nd::LegendsGenerator(nd::LegendsConfig{42u, 64u, 64u, 64u}).build(history);
  REQUIRE(result_is_empty(result));
}

TEST_CASE("worldgen_legends: all three entity kinds come from events", "[worldgen_legends]") {
  const nd::HistoryResult history = make_rich_history();
  const nd::LegendsResult result =
      nd::LegendsGenerator(nd::LegendsConfig{7u, 64u, 64u, 64u}).build(history);

  REQUIRE_FALSE(result.figures.empty());
  REQUIRE_FALSE(result.artifacts.empty());
  REQUIRE_FALSE(result.sieges.empty());
  REQUIRE(result.stats.figures == result.figures.size());
  REQUIRE(result.stats.artifacts == result.artifacts.size());
  REQUIRE(result.stats.sieges == result.sieges.size());
  REQUIRE(result.stats.factions_with_figures == 3);

  // Артефакты: по одному на каждое поселение из события основания.
  REQUIRE(result.artifacts.size() == history.settlements.size());
  for (const nd::Artifact& artifact : result.artifacts) {
    REQUIRE_FALSE(artifact.name.empty());
    REQUIRE(has_site(history, artifact.origin_site));
    REQUIRE(has_faction(history, artifact.owner_faction));
  }

  // Осады: две войны из истории.
  REQUIRE(result.sieges.size() == 2);
  REQUIRE(result.sieges[0].year == 5);
  REQUIRE(result.sieges[0].attacker == 1);
  REQUIRE(result.sieges[0].defender == 2);
  REQUIRE(result.sieges[0].duration_years == 2);
  REQUIRE(result.sieges[1].year == 10);
  REQUIRE(result.sieges[1].attacker == 3);
  REQUIRE(result.sieges[1].defender == 1);

  for (const nd::Siege& siege : result.sieges) {
    REQUIRE(has_site(history, siege.site));
    REQUIRE(has_faction(history, siege.attacker));
    REQUIRE(has_faction(history, siege.defender));
    REQUIRE(siege.attacker != 0);
    REQUIRE(siege.defender != 0);
    REQUIRE(siege.duration_years >= 1);
    REQUIRE(std::string(nd::siege_outcome_name(siege.outcome)) != "unknown");
  }

  // Герои: имя/фракция/годы/заслуги, ссылки на фракции валидны.
  for (const nd::LegendaryFigure& figure : result.figures) {
    REQUIRE_FALSE(figure.name.empty());
    REQUIRE(has_faction(history, figure.faction));
    REQUIRE(figure.faction != 0);
    REQUIRE(figure.death_year >= figure.birth_year);
    REQUIRE(figure.deeds != 0);
  }
}

TEST_CASE("worldgen_legends: siege sites belong to the defender when possible",
          "[worldgen_legends]") {
  const nd::HistoryResult history = make_rich_history();
  const nd::LegendsResult result =
      nd::LegendsGenerator(nd::LegendsConfig{7u, 64u, 64u, 64u}).build(history);

  // Война 1: защитник — фракция 2, её единственное поселение — сайт 200.
  // Война 2: защитник — фракция 1, сайт 100.
  REQUIRE(result.sieges.size() == 2);
  REQUIRE(result.sieges[0].site == 200);
  REQUIRE(result.sieges[1].site == 100);
}

TEST_CASE("worldgen_legends: caps from config are respected", "[worldgen_legends]") {
  const nd::HistoryResult history = make_rich_history();
  const nd::LegendsResult result =
      nd::LegendsGenerator(nd::LegendsConfig{7u, 1u, 1u, 1u}).build(history);
  REQUIRE(result.figures.size() <= 1);
  REQUIRE(result.artifacts.size() <= 1);
  REQUIRE(result.sieges.size() <= 1);
  REQUIRE(result.stats.figures == result.figures.size());
  REQUIRE(result.stats.artifacts == result.artifacts.size());
  REQUIRE(result.stats.sieges == result.sieges.size());
}

TEST_CASE("worldgen_legends: history generator output feeds legends", "[worldgen_legends]") {
  nd::WorldMap map = make_map(128);
  const nd::HistoryConfig history_config{77u, 30u, 5u, 16u};
  const nd::HistoryResult history = nd::HistoryGenerator(history_config).generate(map);
  REQUIRE_FALSE(history.events.empty());
  REQUIRE(!history.settlements.empty());

  const nd::LegendsResult result =
      nd::LegendsGenerator(nd::LegendsConfig{99u, 64u, 64u, 64u}).build(history);
  REQUIRE_FALSE(result.figures.empty());
  REQUIRE_FALSE(result.artifacts.empty());
  REQUIRE(result.stats.total_events == history.events.size());

  for (const nd::LegendaryFigure& figure : result.figures) {
    REQUIRE(has_faction(history, figure.faction));
    REQUIRE(figure.death_year >= figure.birth_year);
    REQUIRE(figure.deeds != 0);
  }
  for (const nd::Artifact& artifact : result.artifacts) {
    REQUIRE(has_site(history, artifact.origin_site));
    REQUIRE(has_faction(history, artifact.owner_faction));
  }
  for (const nd::Siege& siege : result.sieges) {
    REQUIRE(has_site(history, siege.site));
    REQUIRE(has_faction(history, siege.attacker));
    REQUIRE(has_faction(history, siege.defender));
    REQUIRE(siege.duration_years >= 1);
  }

  // Повторный прогон детерминирован и не зависит от предыдущего вызова.
  const nd::LegendsResult again =
      nd::LegendsGenerator(nd::LegendsConfig{99u, 64u, 64u, 64u}).build(history);
  REQUIRE(same_result(result, again));
}
