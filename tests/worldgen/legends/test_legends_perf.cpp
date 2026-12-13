// tests/worldgen/legends/test_legends_perf.cpp — перф-тест legends_perf.
//
// Зона: tests/worldgen/legends/** (AGENTS.md §2). Бюджет задачи: история из
// 10k событий обрабатывается за < 20 мс в Debug. Порог намеренно не
// микросекундный: цель — поймать алгоритмическую деградацию (квадратичные
// проходы по событиям), а не шум загруженной машины. Меряется лучший из трёх
// прогонов, чтобы первый прогрев/аллокатор не давал ложный провал.

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <vector>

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

bool events_before(const nd::HistoryEvent& a, const nd::HistoryEvent& b) {
  if (a.year != b.year) {
    return a.year < b.year;
  }
  if (a.kind != b.kind) {
    return a.kind < b.kind;
  }
  if (a.site != b.site) {
    return a.site < b.site;
  }
  if (a.a != b.a) {
    return a.a < b.a;
  }
  if (a.b != b.b) {
    return a.b < b.b;
  }
  return a.payload < b.payload;
}

// 10k событий: 4k эпидемий, 2k миграций, 2k оснований и 1k пар войн.
nd::HistoryResult make_large_history() {
  nd::HistoryResult history;

  constexpr std::uint32_t kFactions = 16;
  constexpr std::uint32_t kSettlements = 128;
  constexpr std::uint32_t kYears = 30;

  for (std::uint32_t faction = 1; faction <= kFactions; ++faction) {
    history.factions.push_back(
        nd::HistoryFaction{static_cast<nd::FactionId>(faction), faction * 7u, 0, 0});
  }
  for (std::uint32_t index = 0; index < kSettlements; ++index) {
    history.settlements.push_back(
        nd::HistorySettlement{1000u + index, static_cast<nd::FactionId>(1u + (index % kFactions)),
                              index % 5u, 100u + static_cast<std::uint64_t>(index)});
  }

  history.events.reserve(10000);

  for (std::uint32_t index = 0; index < 4000; ++index) {
    const std::uint32_t faction = 1u + (index % kFactions);
    const std::uint32_t site = 1000u + (index % kSettlements);
    history.events.push_back(
        make_event(index % kYears, nd::kHistoryEventPlague, faction, 0, site, 1u + (index % 50u)));
  }
  for (std::uint32_t index = 0; index < 2000; ++index) {
    const std::uint32_t receiver = 1u + (index % kFactions);
    const std::uint32_t source = 1u + ((index + 5u) % kFactions);
    const std::uint32_t site = 1000u + ((index * 3u) % kSettlements);
    history.events.push_back(make_event(index % kYears, nd::kHistoryEventMigration, receiver,
                                        source, site, 1u + (index % 7u)));
  }
  for (std::uint32_t index = 0; index < 2000; ++index) {
    const std::uint32_t owner = 1u + (index % kFactions);
    const std::uint32_t site = 1000u + (index % kSettlements);
    history.events.push_back(make_event(index % kYears, nd::kHistoryEventSettlementFounded, owner,
                                        0, site, 20u + (index % 80u)));
  }
  for (std::uint32_t index = 0; index < 1000; ++index) {
    const std::uint32_t attacker = 1u + (index % kFactions);
    const std::uint32_t defender = 1u + ((index + 5u) % kFactions);
    const std::uint32_t start_year = index % (kYears - 2u);
    history.events.push_back(make_event(start_year, nd::kHistoryEventWarStart, attacker, defender,
                                        0, 1u + (index % 3u)));
    history.events.push_back(make_event(start_year + 1u, nd::kHistoryEventWarEnd, attacker,
                                        defender, 0, 1u + (index % 2u)));
  }

  std::sort(history.events.begin(), history.events.end(), events_before);
  history.stats = nd::tally_history_events(history.events);
  return history;
}

} // namespace

TEST_CASE("worldgen_legends: 10k history events build in budget (20 ms Debug)",
          "[worldgen_legends][legends_perf]") {
  const nd::HistoryResult history = make_large_history();
  REQUIRE(history.events.size() == 10000);

  const nd::LegendsGenerator generator(nd::LegendsConfig{0x10C0FFEEull, 64u, 64u, 64u});

  double best_ms = 1.0e9;
  nd::LegendsResult result;
  for (int run = 0; run < 3; ++run) {
    const auto start = std::chrono::steady_clock::now();
    result = generator.build(history);
    const auto stop = std::chrono::steady_clock::now();
    const double elapsed_ms = std::chrono::duration<double, std::milli>(stop - start).count();
    best_ms = std::min(best_ms, elapsed_ms);
  }

  REQUIRE(result.stats.total_events == history.events.size());
  REQUIRE_FALSE(result.figures.empty());
  REQUIRE_FALSE(result.artifacts.empty());
  REQUIRE_FALSE(result.sieges.empty());
  REQUIRE(result.sieges.size() <= 64);
  REQUIRE(result.artifacts.size() <= 64);
  REQUIRE(result.sagas.size() == result.figures.size());
  REQUIRE(result.stats.sagas == result.sagas.size());
  REQUIRE(result.stats.lineages == result.lineages.size());
  REQUIRE(result.stats.lineage_edges == result.lineage_edges.size());
  for (const nd::Saga& saga : result.sagas) {
    REQUIRE(saga.figure_id < result.figures.size());
    for (const std::uint32_t artifact_id : saga.artifact_ids) {
      REQUIRE(artifact_id < result.artifacts.size());
    }
    for (const std::uint32_t siege_id : saga.siege_ids) {
      REQUIRE(siege_id < result.sieges.size());
    }
  }
  REQUIRE(best_ms < 20.0);
}
