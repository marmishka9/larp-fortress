// tests/worldgen/history/test_history_names.cpp — тесты M8-HISTORY-03.
//
// Зона: tests/worldgen/history/** (AGENTS.md §2). Покрытие:
//   * имена фракций/поселений/династий детерминированы, непусты и уникальны
//     в рамках одной истории (общий набор имён);
//   * династии связаны с поселениями: seat_site/год совпадают с поселением
//     фракции, событие kHistoryEventDynastyFounded ссылается на id династии;
//   * у каждой войны есть причина и итог; события WarCause/WarOutcome несут те
//     же значения, старые WarStart/WarEnd сохраняют прежний payload;
//   * старые типы событий (1..5) совместимы: номера и семантика не менялись,
//     events_at_site(0) не отдаёт войны, статистика сходится с массивом.
//
// Карта строится синтетически, чтобы зона оставалась самодостаточной.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

#include "history.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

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

std::uint32_t count_kind(const std::vector<nd::HistoryEvent>& events, std::uint16_t kind) {
  std::uint32_t count = 0;
  for (const nd::HistoryEvent& event : events) {
    if (event.kind == kind) {
      ++count;
    }
  }
  return count;
}

bool has_faction(const nd::HistoryResult& history, nd::FactionId id) {
  for (const nd::HistoryFaction& faction : history.factions) {
    if (faction.id == id) {
      return true;
    }
  }
  return false;
}

const nd::HistorySettlement* find_settlement(const nd::HistoryResult& history, std::uint32_t site) {
  for (const nd::HistorySettlement& settlement : history.settlements) {
    if (settlement.site == site) {
      return &settlement;
    }
  }
  return nullptr;
}

const nd::HistoryEvent* find_event(const std::vector<nd::HistoryEvent>& events, std::uint16_t kind,
                                   std::uint32_t year, nd::FactionId a, nd::FactionId b,
                                   std::uint32_t payload) {
  for (const nd::HistoryEvent& event : events) {
    if (event.kind == kind && event.year == year && event.a == a && event.b == b &&
        event.payload == payload) {
      return &event;
    }
  }
  return nullptr;
}

std::vector<std::string> all_names(const nd::HistoryResult& history) {
  std::vector<std::string> names;
  names.insert(names.end(), history.faction_names.begin(), history.faction_names.end());
  names.insert(names.end(), history.settlement_names.begin(), history.settlement_names.end());
  for (const nd::HistoryDynasty& dynasty : history.dynasties) {
    names.push_back(dynasty.name);
  }
  return names;
}

} // namespace

TEST_CASE("worldgen_history: names are deterministic and unique within a history",
          "[worldgen_history][history_names]") {
  nd::WorldMap first_map = make_map(96);
  nd::WorldMap second_map = make_map(96);

  const nd::HistoryConfig config{0x4E4D5EEDull, 30u, 7u, 40u};
  const nd::HistoryResult first = nd::HistoryGenerator(config).generate(first_map);
  const nd::HistoryResult second = nd::HistoryGenerator(config).generate(second_map);

  REQUIRE_FALSE(first.factions.empty());
  REQUIRE(first.faction_names.size() == first.factions.size());
  REQUIRE(first.settlement_names.size() == first.settlements.size());

  // Повторный прогон тем же seed даёт те же имена.
  REQUIRE(first.faction_names == second.faction_names);
  REQUIRE(first.settlement_names == second.settlement_names);

  for (const std::string& name : first.faction_names) {
    REQUIRE_FALSE(name.empty());
  }
  for (const std::string& name : first.settlement_names) {
    REQUIRE_FALSE(name.empty());
  }
  for (const nd::HistoryDynasty& dynasty : first.dynasties) {
    REQUIRE_FALSE(dynasty.name.empty());
  }

  // Общий набор имён уникален в рамках истории.
  const std::vector<std::string> names = all_names(first);
  const std::set<std::string> unique_names(names.begin(), names.end());
  REQUIRE(unique_names.size() == names.size());

  // Доступ по id/сайту отдаёт то же имя, что и параллельный вектор.
  for (std::size_t index = 0; index < first.factions.size(); ++index) {
    const nd::FactionId id = first.factions[index].id;
    REQUIRE(first.faction_name(id) == first.faction_names[index]);
  }
  for (std::size_t index = 0; index < first.settlements.size(); ++index) {
    const std::uint32_t site = first.settlements[index].site;
    REQUIRE(first.settlement_name(site) == first.settlement_names[index]);
  }
  REQUIRE(first.faction_name(0).empty());
  REQUIRE(first.settlement_name(0xFFFFFFFFu).empty());
}

TEST_CASE("worldgen_history: dynasties are linked to settlements",
          "[worldgen_history][history_names]") {
  nd::WorldMap map = make_map(96);
  const nd::HistoryConfig config{0xD1A45ull, 30u, 7u, 40u};
  const nd::HistoryResult history = nd::HistoryGenerator(config).generate(map);

  REQUIRE_FALSE(history.dynasties.empty());

  std::set<std::uint32_t> ids;
  for (const nd::HistoryDynasty& dynasty : history.dynasties) {
    REQUIRE(dynasty.id != 0u);
    REQUIRE(ids.insert(dynasty.id).second);
    REQUIRE_FALSE(dynasty.name.empty());
    REQUIRE(has_faction(history, dynasty.faction));

    const nd::HistorySettlement* seat = find_settlement(history, dynasty.seat_site);
    REQUIRE(seat != nullptr);
    REQUIRE(seat->owner == dynasty.faction);
    // Престол — поселение фракции, основанное не позже самой династии.
    REQUIRE(seat->founded_year == dynasty.founded_year);

    // Династия, выбранная по фракции, — та же запись.
    const nd::HistoryDynasty* looked_up = history.dynasty_of(dynasty.faction);
    REQUIRE(looked_up != nullptr);
    REQUIRE(looked_up->id == dynasty.id);

    // Событие основания династии ссылается на id и престол.
    const nd::HistoryEvent* event =
        find_event(history.events, nd::kHistoryEventDynastyFounded, dynasty.founded_year,
                   dynasty.faction, 0, dynasty.id);
    REQUIRE(event != nullptr);
    REQUIRE(event->site == dynasty.seat_site);
  }
  REQUIRE(history.dynasty_of(0) == nullptr);
  REQUIRE(history.stats.dynasties_founded == history.dynasties.size());
  REQUIRE(history.stats.dynasties_founded ==
          count_kind(history.events, nd::kHistoryEventDynastyFounded));
}

TEST_CASE("worldgen_history: wars carry cause and outcome", "[worldgen_history][history_names]") {
  nd::WorldMap map = make_map(96);
  const nd::HistoryConfig config{0x7A11C0DEull, 30u, 7u, 40u};
  const nd::HistoryResult history = nd::HistoryGenerator(config).generate(map);

  REQUIRE_FALSE(history.wars.empty());
  REQUIRE(history.wars.size() == count_kind(history.events, nd::kHistoryEventWarStart));
  REQUIRE(history.wars.size() == count_kind(history.events, nd::kHistoryEventWarEnd));
  REQUIRE(history.wars.size() == count_kind(history.events, nd::kHistoryEventWarCause));
  REQUIRE(history.wars.size() == count_kind(history.events, nd::kHistoryEventWarOutcome));

  for (const nd::HistoryWar& war : history.wars) {
    REQUIRE(war.attacker != 0u);
    REQUIRE(war.defender != 0u);
    REQUIRE(war.attacker != war.defender);
    REQUIRE(has_faction(history, war.attacker));
    REQUIRE(has_faction(history, war.defender));
    REQUIRE(war.end_year > war.start_year);
    REQUIRE(war.end_year < config.years);
    REQUIRE(war.duration_years == war.end_year - war.start_year);
    REQUIRE(static_cast<std::uint32_t>(war.cause) <
            static_cast<std::uint32_t>(nd::WarCause::Count));
    REQUIRE(static_cast<std::uint32_t>(war.outcome) <
            static_cast<std::uint32_t>(nd::WarOutcome::Count));
    REQUIRE(std::string(nd::war_cause_name(war.cause)) != "unknown");
    REQUIRE(std::string(nd::war_outcome_name(war.outcome)) != "unknown");

    // Старые события совместимы: прежний payload сохранён.
    REQUIRE(find_event(history.events, nd::kHistoryEventWarStart, war.start_year, war.attacker,
                       war.defender, war.attacker_settlements) != nullptr);
    REQUIRE(find_event(history.events, nd::kHistoryEventWarEnd, war.end_year, war.attacker,
                       war.defender, war.duration_years) != nullptr);

    // Новые события несут причину и итог.
    REQUIRE(find_event(history.events, nd::kHistoryEventWarCause, war.start_year, war.attacker,
                       war.defender, static_cast<std::uint32_t>(war.cause)) != nullptr);
    REQUIRE(find_event(history.events, nd::kHistoryEventWarOutcome, war.end_year, war.attacker,
                       war.defender, static_cast<std::uint32_t>(war.outcome)) != nullptr);
  }

  REQUIRE(history.stats.war_causes == history.wars.size());
  REQUIRE(history.stats.war_outcomes == history.wars.size());
}

TEST_CASE("worldgen_history: legacy event kinds stay compatible",
          "[worldgen_history][history_names]") {
  // Номера старых типов событий — часть формата; не переименовывать.
  REQUIRE(nd::kHistoryEventSettlementFounded == 1u);
  REQUIRE(nd::kHistoryEventWarStart == 2u);
  REQUIRE(nd::kHistoryEventWarEnd == 3u);
  REQUIRE(nd::kHistoryEventPlague == 4u);
  REQUIRE(nd::kHistoryEventMigration == 5u);
  REQUIRE(nd::kHistoryEventDynastyFounded == 6u);
  REQUIRE(nd::kHistoryEventWarCause == 7u);
  REQUIRE(nd::kHistoryEventWarOutcome == 8u);

  nd::WorldMap map = make_map(96);
  const nd::HistoryConfig config{0x01D5EEDull, 30u, 7u, 32u};
  const nd::HistoryResult history = nd::HistoryGenerator(config).generate(map);

  REQUIRE(count_kind(history.events, nd::kHistoryEventSettlementFounded) >= 1u);
  REQUIRE(count_kind(history.events, nd::kHistoryEventWarStart) >= 1u);
  REQUIRE(count_kind(history.events, nd::kHistoryEventWarEnd) >= 1u);
  REQUIRE(count_kind(history.events, nd::kHistoryEventPlague) >= 1u);
  REQUIRE(count_kind(history.events, nd::kHistoryEventMigration) >= 1u);

  // Статистика по старым и новым kind согласована с массивом событий.
  const nd::HistoryStats tally = nd::tally_history_events(history.events);
  REQUIRE(history.stats.total_events == history.events.size());
  REQUIRE(history.stats.settlements_founded == tally.settlements_founded);
  REQUIRE(history.stats.wars_started == tally.wars_started);
  REQUIRE(history.stats.wars_ended == tally.wars_ended);
  REQUIRE(history.stats.plagues == tally.plagues);
  REQUIRE(history.stats.migrations == tally.migrations);
  REQUIRE(history.stats.dynasties_founded == tally.dynasties_founded);
  REQUIRE(history.stats.war_causes == tally.war_causes);
  REQUIRE(history.stats.war_outcomes == tally.war_outcomes);

  // Запрос по сайту 0 не отдаёт войны (включая новые события причины/итога).
  const std::vector<nd::HistoryEvent> at_zero = history.events_at_site(0);
  for (const nd::HistoryEvent& event : at_zero) {
    REQUIRE(event.site == 0u);
    REQUIRE(event.kind != nd::kHistoryEventWarStart);
    REQUIRE(event.kind != nd::kHistoryEventWarEnd);
    REQUIRE(event.kind != nd::kHistoryEventWarCause);
    REQUIRE(event.kind != nd::kHistoryEventWarOutcome);
  }
}
