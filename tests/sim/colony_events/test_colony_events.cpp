// tests/sim/colony_events/test_colony_events.cpp — тесты M8-EVENTS-01.
//
// Зона: tests/sim/colony_events/** (AGENTS.md §2).
//
// Покрытие (acceptance M8/colony_events.yaml):
//   * петиция о приёме содержит число людей, фракцию, причину и последствия;
//   * accept/decline меняют население/репутацию/еду детерминированно;
//   * события не повторяются чаще cooldown;
//   * одинаковый сид воспроизводит одинаковый поток событий;
//   * 10k решений укладываются в 5 мс в Debug.

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

#include "colony_events.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace ce = nd::colony_events;

namespace {

ce::EventGenerator make_generator(std::uint64_t seed, float wealth, std::uint32_t population,
                                  std::uint32_t cooldown_days, float chance = 1.0f) {
  ce::EventGenerator::Config config;
  config.cooldown_days = cooldown_days;
  config.event_chance = chance;
  config.faction_count = 8;
  ce::EventGenerator generator(config);
  generator.set_seed(seed);
  generator.set_wealth(wealth);
  generator.set_population(population);
  return generator;
}

// Ключ причины должен принадлежать таблице вида и иметь префикс
// "colony.<вид>.".
bool reason_matches_kind(ce::ColonyEventKind kind, std::string_view key) {
  std::string prefix = "colony.";
  prefix += ce::event_kind_key(kind);
  prefix += '.';
  if (key.rfind(prefix, 0) != 0) {
    return false;
  }
  for (std::uint8_t index = 0; index < ce::reason_count(kind); ++index) {
    if (ce::event_text_key(kind, index) == key) {
      return true;
    }
  }
  return false;
}

bool same_event(const ce::ColonyEvent& left, const ce::ColonyEvent& right) {
  return left.kind == right.kind && left.day == right.day && left.faction == right.faction &&
         left.people == right.people && left.text_key == right.text_key &&
         left.severity == right.severity && left.decision == right.decision;
}

ce::ColonyEvent make_event(ce::ColonyEventKind kind, std::uint16_t people, std::uint8_t severity) {
  ce::ColonyEvent event;
  event.kind = kind;
  event.day = 7;
  event.faction = 3;
  event.people = people;
  event.text_key = ce::event_text_key(kind, 0);
  event.severity = severity;
  return event;
}

} // namespace

TEST_CASE("sim_colony_events: petition carries people, faction, reason and consequences",
          "[sim_colony_events]") {
  ce::EventGenerator generator = make_generator(20261213, 0.4f, 20, 0);

  bool found = false;
  ce::ColonyEvent petition;
  for (std::uint32_t day = 1; day <= 200 && !found; ++day) {
    const std::optional<ce::ColonyEvent> event = generator.poll(day);
    REQUIRE(event.has_value());
    if (event->kind == ce::ColonyEventKind::MigrantPetition) {
      petition = *event;
      found = true;
    }
  }
  REQUIRE(found);

  REQUIRE(petition.day >= 1);
  REQUIRE(petition.pending());
  REQUIRE(petition.people >= 1);
  REQUIRE(petition.people <= 4);
  REQUIRE(petition.faction >= 1);
  REQUIRE(petition.faction <= 8);
  REQUIRE(petition.severity >= ce::kMinSeverity);
  REQUIRE(petition.severity <= ce::kMaxSeverity);
  REQUIRE_FALSE(petition.text_key.empty());
  REQUIRE(reason_matches_kind(petition.kind, petition.text_key));

  const ce::EventEffects accept = ce::resolve_event(petition, ce::ColonyDecision::Accept);
  REQUIRE(accept.population_delta == static_cast<std::int32_t>(petition.people));
  REQUIRE(accept.food_delta == -static_cast<std::int32_t>(petition.people));
  REQUIRE(accept.reputation_delta > 0.0f);

  const ce::EventEffects decline = ce::resolve_event(petition, ce::ColonyDecision::Decline);
  REQUIRE(decline.population_delta == 0);
  REQUIRE(decline.food_delta == 0);
  REQUIRE(decline.reputation_delta < 0.0f);

  // Pending не даёт последствий: событие ещё не разрешено.
  const ce::EventEffects pending = ce::resolve_event(petition, ce::ColonyDecision::Pending);
  REQUIRE(pending == ce::EventEffects{});
}

TEST_CASE("sim_colony_events: accept and decline effects are deterministic per kind",
          "[sim_colony_events]") {
  constexpr std::uint16_t kPeople = 4;
  constexpr std::uint8_t kSeverity = 3;

  const ce::ColonyEvent petition =
      make_event(ce::ColonyEventKind::MigrantPetition, kPeople, kSeverity);
  REQUIRE(ce::resolve_event(petition, ce::ColonyDecision::Accept) ==
          ce::EventEffects{4, 0.05f, -4});
  REQUIRE(ce::resolve_event(petition, ce::ColonyDecision::Decline) ==
          ce::EventEffects{0, -0.03f, 0});

  const ce::ColonyEvent refugees = make_event(ce::ColonyEventKind::Refugees, kPeople, kSeverity);
  REQUIRE(ce::resolve_event(refugees, ce::ColonyDecision::Accept) ==
          ce::EventEffects{4, 0.10f, -8});
  REQUIRE(ce::resolve_event(refugees, ce::ColonyDecision::Decline) ==
          ce::EventEffects{0, -0.06f, 0});

  const ce::ColonyEvent trade = make_event(ce::ColonyEventKind::TradeOffer, kPeople, kSeverity);
  REQUIRE(ce::resolve_event(trade, ce::ColonyDecision::Accept) == ce::EventEffects{0, 0.04f, 10});
  REQUIRE(ce::resolve_event(trade, ce::ColonyDecision::Decline) == ce::EventEffects{0, -0.01f, 0});

  const ce::ColonyEvent raid = make_event(ce::ColonyEventKind::RaidWarning, kPeople, kSeverity);
  REQUIRE(ce::resolve_event(raid, ce::ColonyDecision::Accept) == ce::EventEffects{0, 0.02f, -9});
  REQUIRE(ce::resolve_event(raid, ce::ColonyDecision::Decline) == ce::EventEffects{-3, -0.05f, -6});

  const ce::ColonyEvent plague = make_event(ce::ColonyEventKind::PlagueRumor, kPeople, kSeverity);
  REQUIRE(ce::resolve_event(plague, ce::ColonyDecision::Accept) == ce::EventEffects{0, 0.01f, -6});
  REQUIRE(ce::resolve_event(plague, ce::ColonyDecision::Decline) ==
          ce::EventEffects{-3, -0.02f, 0});

  // Повторный вызов даёт тот же результат: RNG и внешнее состояние не участвуют.
  REQUIRE(ce::resolve_event(raid, ce::ColonyDecision::Decline) ==
          ce::resolve_event(raid, ce::ColonyDecision::Decline));
}

TEST_CASE("sim_colony_events: new kinds keep enum, key and reason invariants",
          "[sim_colony_events]") {
  // Номера существующих видов не изменились; новые идут перед Count.
  REQUIRE(static_cast<std::uint8_t>(ce::ColonyEventKind::MigrantPetition) == 0);
  REQUIRE(static_cast<std::uint8_t>(ce::ColonyEventKind::Refugees) == 1);
  REQUIRE(static_cast<std::uint8_t>(ce::ColonyEventKind::TradeOffer) == 2);
  REQUIRE(static_cast<std::uint8_t>(ce::ColonyEventKind::RaidWarning) == 3);
  REQUIRE(static_cast<std::uint8_t>(ce::ColonyEventKind::PlagueRumor) == 4);
  REQUIRE(static_cast<std::uint8_t>(ce::ColonyEventKind::DiseaseOutbreak) == 5);
  REQUIRE(static_cast<std::uint8_t>(ce::ColonyEventKind::CropBlight) == 6);
  REQUIRE(static_cast<std::uint8_t>(ce::ColonyEventKind::Count) == 7);

  REQUIRE(ce::event_kind_key(ce::ColonyEventKind::DiseaseOutbreak) == "disease");
  REQUIRE(ce::event_kind_key(ce::ColonyEventKind::CropBlight) == "blight");

  const ce::ColonyEventKind kinds[] = {ce::ColonyEventKind::DiseaseOutbreak,
                                       ce::ColonyEventKind::CropBlight};
  for (const ce::ColonyEventKind kind : kinds) {
    REQUIRE(ce::event_kind_key(kind) != "unknown");
    const std::uint8_t reasons = ce::reason_count(kind);
    REQUIRE(reasons >= 1);
    for (std::uint8_t index = 0; index < reasons; ++index) {
      const std::string_view key = ce::event_text_key(kind, index);
      REQUIRE(key != "colony.unknown");
      REQUIRE(reason_matches_kind(kind, key));
    }
    // Индекс за пределами таблицы даёт "colony.unknown".
    REQUIRE(ce::event_text_key(kind, reasons) == "colony.unknown");
  }
}

TEST_CASE("sim_colony_events: disease outbreak costs supplies when treated",
          "[sim_colony_events]") {
  constexpr std::uint16_t kPeople = 6;
  constexpr std::uint8_t kSeverity = 3;
  const ce::ColonyEvent disease =
      make_event(ce::ColonyEventKind::DiseaseOutbreak, kPeople, kSeverity);

  const ce::EventEffects accept = ce::resolve_event(disease, ce::ColonyDecision::Accept);
  REQUIRE(accept.population_delta == -static_cast<std::int32_t>(kSeverity));
  REQUIRE(accept.food_delta == -(static_cast<std::int32_t>(kPeople) + kSeverity * 2));
  REQUIRE(accept.reputation_delta > 0.0f);

  const ce::EventEffects decline = ce::resolve_event(disease, ce::ColonyDecision::Decline);
  REQUIRE(decline.population_delta == -(static_cast<std::int32_t>(kPeople) + kSeverity * 2));
  REQUIRE(decline.food_delta == 0);
  REQUIRE(decline.reputation_delta < 0.0f);

  // Отказ оставляет больше больных, чем лечение.
  REQUIRE(decline.population_delta < accept.population_delta);
  REQUIRE(ce::resolve_event(disease, ce::ColonyDecision::Pending) == ce::EventEffects{});
  REQUIRE(ce::resolve_event(disease, ce::ColonyDecision::Accept) == accept);
  REQUIRE(ce::resolve_event(disease, ce::ColonyDecision::Decline) == decline);
}

TEST_CASE("sim_colony_events: crop blight destroys food and decline is worse",
          "[sim_colony_events]") {
  constexpr std::uint16_t kPeople = 6;
  constexpr std::uint8_t kSeverity = 3;
  const ce::ColonyEvent blight = make_event(ce::ColonyEventKind::CropBlight, kPeople, kSeverity);

  const ce::EventEffects accept = ce::resolve_event(blight, ce::ColonyDecision::Accept);
  REQUIRE(accept.population_delta == 0);
  REQUIRE(accept.food_delta == -(static_cast<std::int32_t>(kPeople) + kSeverity * 2));
  REQUIRE(accept.reputation_delta > 0.0f);

  const ce::EventEffects decline = ce::resolve_event(blight, ce::ColonyDecision::Decline);
  REQUIRE(decline.population_delta == 0);
  REQUIRE(decline.food_delta == -(static_cast<std::int32_t>(kPeople) * 2 + kSeverity * 3));
  REQUIRE(decline.reputation_delta < 0.0f);

  // Отказ теряет больше еды, чем выжигание заражённых грядок.
  REQUIRE(decline.food_delta < accept.food_delta);
  REQUIRE(ce::resolve_event(blight, ce::ColonyDecision::Pending) == ce::EventEffects{});
  REQUIRE(ce::resolve_event(blight, ce::ColonyDecision::Decline) == decline);
}

TEST_CASE("sim_colony_events: generator gates disease by population and stays deterministic",
          "[sim_colony_events]") {
  // Без населения вспышке болезни неоткуда взяться: вес вида равен нулю.
  ce::EventGenerator empty = make_generator(5150, 0.5f, 0, 0);
  for (std::uint32_t day = 1; day <= 200; ++day) {
    const std::optional<ce::ColonyEvent> event = empty.poll(day);
    REQUIRE(event.has_value());
    REQUIRE_FALSE(event->kind == ce::ColonyEventKind::DiseaseOutbreak);
  }

  // В плотной колонии болезнь и порча урожая появляются, ключи причины валидны.
  ce::EventGenerator dense = make_generator(20261214, 0.5f, 300, 0);
  int disease_count = 0;
  bool saw_blight = false;
  bool reasons_ok = true;
  for (std::uint32_t day = 1; day <= 300; ++day) {
    const std::optional<ce::ColonyEvent> event = dense.poll(day);
    REQUIRE(event.has_value());
    if (event->kind == ce::ColonyEventKind::DiseaseOutbreak) {
      ++disease_count;
    }
    if (event->kind == ce::ColonyEventKind::CropBlight) {
      saw_blight = true;
    }
    reasons_ok = reasons_ok && reason_matches_kind(event->kind, event->text_key);
  }
  REQUIRE(disease_count > 0);
  REQUIRE(saw_blight);
  REQUIRE(reasons_ok);

  // Одинаковый сид и условия — одинаковый поток, включая новые виды.
  ce::EventGenerator left = make_generator(20261214, 0.5f, 300, 0);
  ce::EventGenerator right = make_generator(20261214, 0.5f, 300, 0);
  for (std::uint32_t day = 1; day <= 300; ++day) {
    const std::optional<ce::ColonyEvent> a = left.poll(day);
    const std::optional<ce::ColonyEvent> b = right.poll(day);
    REQUIRE(a.has_value());
    REQUIRE(b.has_value());
    REQUIRE(same_event(*a, *b));
  }
}

TEST_CASE("sim_colony_events: cooldown gates events and zero chance is silent",
          "[sim_colony_events]") {
  constexpr std::uint32_t kCooldownDays = 4;
  ce::EventGenerator generator = make_generator(424242, 0.5f, 30, kCooldownDays);

  std::vector<std::uint32_t> event_days;
  for (std::uint32_t day = 1; day <= 41; ++day) {
    const std::optional<ce::ColonyEvent> event = generator.poll(day);
    if (event.has_value()) {
      REQUIRE(event->day == day);
      event_days.push_back(day);
    }
  }

  REQUIRE(event_days.size() >= 9);
  REQUIRE(event_days.front() == 1); // chance == 1.0, cooldown с первого дня
  for (std::size_t index = 1; index < event_days.size(); ++index) {
    REQUIRE(event_days[index] - event_days[index - 1] >= kCooldownDays);
  }

  // Внутри cooldown poll молчит и не трогает RNG.
  ce::EventGenerator gated = make_generator(31337, 0.5f, 30, kCooldownDays);
  REQUIRE(gated.poll(10).has_value());
  REQUIRE(gated.cooldown_remaining(10) == kCooldownDays);
  REQUIRE(gated.cooldown_remaining(13) == 1);
  REQUIRE(gated.cooldown_remaining(14) == 0);
  REQUIRE_FALSE(gated.poll(13).has_value());
  REQUIRE(gated.poll(14).has_value());

  ce::EventGenerator silent = make_generator(7, 0.5f, 30, 0, 0.0f);
  for (std::uint32_t day = 1; day <= 100; ++day) {
    REQUIRE_FALSE(silent.poll(day).has_value());
  }

  // Смена cooldown после события пересчитывает ближайший допустимый день.
  ce::EventGenerator rescheduled = make_generator(99, 0.5f, 30, 2);
  REQUIRE(rescheduled.poll(2).has_value());
  rescheduled.set_cooldown_days(10);
  REQUIRE(rescheduled.next_event_day() == 12);
  REQUIRE_FALSE(rescheduled.poll(11).has_value());
  REQUIRE(rescheduled.poll(12).has_value());
}

TEST_CASE("sim_colony_events: same seed reproduces the same event stream", "[sim_colony_events]") {
  constexpr std::uint64_t kSeed = 20261213;
  ce::EventGenerator left = make_generator(kSeed, 0.7f, 40, 0);
  ce::EventGenerator right = make_generator(kSeed, 0.7f, 40, 0);

  std::vector<ce::ColonyEvent> left_events;
  for (std::uint32_t day = 1; day <= 60; ++day) {
    const std::optional<ce::ColonyEvent> a = left.poll(day);
    const std::optional<ce::ColonyEvent> b = right.poll(day);
    REQUIRE(a.has_value());
    REQUIRE(b.has_value());
    REQUIRE(same_event(*a, *b));
    left_events.push_back(*a);
  }

  // Копия продолжает тот же поток.
  ce::EventGenerator copy = left;
  for (std::uint32_t day = 61; day <= 80; ++day) {
    const std::optional<ce::ColonyEvent> a = left.poll(day);
    const std::optional<ce::ColonyEvent> b = copy.poll(day);
    REQUIRE(a.has_value());
    REQUIRE(b.has_value());
    REQUIRE(same_event(*a, *b));
  }

  // Другой сид даёт другой поток (сравнение по 40 событиям).
  ce::EventGenerator other = make_generator(kSeed + 1, 0.7f, 40, 0);
  bool differs = false;
  for (std::size_t index = 0; index < left_events.size() && !differs; ++index) {
    const std::optional<ce::ColonyEvent> event = other.poll(left_events[index].day);
    REQUIRE(event.has_value());
    differs = !same_event(*event, left_events[index]);
  }
  REQUIRE(differs);
}

TEST_CASE("sim_colony_events: 10k decisions stay within the debug budget", "[sim_colony_events]") {
  constexpr std::size_t kDecisions = 10000;
  constexpr double kBudgetMs = 5.0;

  ce::ColonyEvent events[7] = {
      make_event(ce::ColonyEventKind::MigrantPetition, 3, 2),
      make_event(ce::ColonyEventKind::Refugees, 8, 4),
      make_event(ce::ColonyEventKind::TradeOffer, 4, 2),
      make_event(ce::ColonyEventKind::RaidWarning, 12, 5),
      make_event(ce::ColonyEventKind::PlagueRumor, 5, 3),
      make_event(ce::ColonyEventKind::DiseaseOutbreak, 6, 3),
      make_event(ce::ColonyEventKind::CropBlight, 6, 3),
  };

  std::int64_t checksum = 0;
  const auto start = std::chrono::steady_clock::now();
  for (std::size_t index = 0; index < kDecisions; ++index) {
    const ce::ColonyEvent& event = events[index % 7];
    const ce::ColonyDecision decision =
        (index & 1u) == 0 ? ce::ColonyDecision::Accept : ce::ColonyDecision::Decline;
    const ce::EventEffects effects = ce::resolve_event(event, decision);
    checksum += effects.population_delta;
    checksum += effects.food_delta;
    checksum += static_cast<std::int64_t>(effects.reputation_delta * 1000.0f);
  }
  const auto elapsed =
      std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start);

  REQUIRE(checksum != 0);
  std::printf("sim_colony_events perf: %zu decisions in %.3f ms (budget %.1f ms)\n", kDecisions,
              elapsed.count(), kBudgetMs);
  REQUIRE(elapsed.count() < kBudgetMs);
}
