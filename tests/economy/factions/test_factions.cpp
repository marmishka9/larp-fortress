// tests/economy/factions/test_factions.cpp — тесты задачи M8-FACTIONS-01.
//
// Зона: tests/economy/factions/** (AGENTS.md §2).
//
// Покрытие:
//   * отношения ухудшаются/улучшаются и зажимаются в [-100, 100];
//   * объявление войны/мира, автовойна по порогу, распад/образование союза;
//   * беженцы и мирная миграция порождают события, население не теряется в 0;
//   * репутация игрока влияет на решения (союз/мир принимаются только при
//     достаточной репутации; ежедневный тик мирится при высокой репутации);
//   * детерминизм по seed (одинаковый seed — одинаковый digest);
//   * 20 фракций × 365 дней укладываются в бюджет (5 мс/день Release,
//     10 мс/день Debug — docs/PERFORMANCE.md §2 «Мир и фракции»);
//   * RAII: копирование/уничтожение систем без утечек (ловит ASan-сборка).

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "factions.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

using nd::DefId;
using nd::FactionDef;
using nd::FactionPosition;
using nd::FactionResponsibility;
using nd::FactionResponsibilityMask;

using nd::factions::DiplomaticStatus;
using nd::factions::FactionAction;
using nd::factions::FactionEventKind;
using nd::factions::FactionSystem;

FactionResponsibilityMask mask(FactionResponsibility responsibility) {
  return static_cast<FactionResponsibilityMask>(responsibility);
}

FactionDef make_faction(DefId id, float aggression, float trade, std::uint32_t max_pop,
                        FactionResponsibilityMask responsibilities) {
  FactionDef def;
  def.id = id;
  def.key = "faction:test";
  def.name_key = "faction.test";
  def.desc_key = "faction.test.desc";
  def.archetype = "test";
  def.aggression = aggression;
  def.trade = trade;
  def.tech_level = 4;
  def.max_pop = max_pop;
  def.ethics = {1, 2, 3};
  def.values = {4, 5};
  def.sites = {1};

  FactionPosition position;
  position.number = 1;
  position.responsibilities = responsibilities;
  def.positions.push_back(position);
  return def;
}

FactionDef make_traders(DefId id) {
  return make_faction(id, 0.1f, 0.95f, 120,
                      mask(FactionResponsibility::Leadership) |
                          mask(FactionResponsibility::Trade));
}

FactionDef make_raiders(DefId id) {
  return make_faction(id, 0.9f, 0.2f, 60,
                      mask(FactionResponsibility::Leadership) |
                          mask(FactionResponsibility::Military));
}

FactionDef make_militia(DefId id) {
  return make_faction(id, 0.6f, 0.3f, 200,
                      mask(FactionResponsibility::Leadership) |
                          mask(FactionResponsibility::Military) |
                          mask(FactionResponsibility::Diplomacy));
}

void add_all(FactionSystem& system, const std::vector<FactionDef>& defs) {
  for (const FactionDef& def : defs) {
    REQUIRE(system.add(def));
  }
}

// 6 разных фракций: военные, торговые и нейтральные.
std::vector<FactionDef> scenario_defs() {
  std::vector<FactionDef> defs;
  defs.push_back(make_raiders(1));
  defs.push_back(make_militia(2));
  defs.push_back(make_traders(3));
  defs.push_back(make_faction(4, 0.4f, 0.6f, 90,
                              mask(FactionResponsibility::Leadership) |
                                  mask(FactionResponsibility::Trade)));
  defs.push_back(make_faction(5, 0.2f, 0.8f, 70,
                              mask(FactionResponsibility::Leadership) |
                                  mask(FactionResponsibility::Diplomacy)));
  defs.push_back(make_faction(6, 0.7f, 0.1f, 40,
                              mask(FactionResponsibility::Military)));
  return defs;
}

std::uint64_t run_digest(std::uint64_t seed, int days) {
  const std::vector<FactionDef> defs = scenario_defs();
  FactionSystem system(seed);
  add_all(system, defs);
  for (int day = 0; day < days; ++day) {
    system.update_daily();
  }
  return system.digest();
}

} // namespace

TEST_CASE("economy_factions: attitudes improve, worsen and clamp", "[economy_factions]") {
  FactionSystem system(7);
  const std::vector<FactionDef> defs = {make_raiders(1), make_militia(2), make_traders(3),
                                        make_traders(4)};
  add_all(system, defs);

  // Прямая правка зажимается в контрактный диапазон.
  system.adjust_attitude(1, 2, -500);
  REQUIRE(system.attitude(1, 2) == -100);
  REQUIRE(system.attitude(2, 1) == -100);
  system.adjust_attitude(2, 1, 1000);
  REQUIRE(system.attitude(1, 2) == 100);

  // Худшение: рейдеры и ополчение дрейфуют в минус (но не до войны).
  system.set_attitude(1, 2, 0);
  for (int day = 0; day < 40; ++day) {
    system.update_daily();
  }
  REQUIRE(system.attitude(1, 2) < -20);
  REQUIRE_FALSE(system.at_war(1, 2));

  // Улучшение: два торговца дрейфуют к союзу.
  system.set_attitude(3, 4, 0);
  for (int day = 0; day < 40; ++day) {
    system.update_daily();
  }
  REQUIRE(system.attitude(3, 4) > 20);
}

TEST_CASE("economy_factions: war is declared and peace is made", "[economy_factions]") {
  FactionSystem system(11);
  const std::vector<FactionDef> defs = {make_raiders(1), make_militia(2)};
  add_all(system, defs);

  // Порог войны: агрессивные фракции при attitude <= -60 воюют автоматически.
  system.set_attitude(1, 2, -90);
  REQUIRE_FALSE(system.at_war(1, 2));
  system.update_daily();
  REQUIRE(system.status(1, 2) == DiplomaticStatus::War);
  REQUIRE(system.at_war(2, 1));
  REQUIRE(system.war_count() == 1);

  // Мир снимает войну, ставит перемирие и обратимо сообщается по обеим сторонам.
  REQUIRE(system.make_peace(1, 2));
  REQUIRE(system.status(1, 2) == DiplomaticStatus::Neutral);
  REQUIRE_FALSE(system.at_war(1, 2));
  REQUIRE(system.war_count() == 0);
  REQUIRE_FALSE(system.make_peace(1, 2)); // уже не воюют

  // Прямое объявление войны доступно и мирным фракциям.
  REQUIRE(system.declare_war(1, 2));
  REQUIRE(system.at_war(1, 2));
}

TEST_CASE("economy_factions: alliance forms at high attitude", "[economy_factions]") {
  FactionSystem system(13);
  const std::vector<FactionDef> defs = {make_traders(1), make_traders(2)};
  add_all(system, defs);

  system.set_attitude(1, 2, 0);
  for (int day = 0; day < 40; ++day) {
    system.update_daily();
  }

  REQUIRE(system.attitude(1, 2) >= 60);
  REQUIRE(system.allied(1, 2));
  REQUIRE(system.alliance_count() == 1);
  REQUIRE(system.war_count() == 0);
}

TEST_CASE("economy_factions: war produces refugees and migration", "[economy_factions]") {
  FactionSystem system(17);
  const std::vector<FactionDef> defs = {make_raiders(1), make_militia(2), make_traders(3),
                                        make_traders(4)};
  add_all(system, defs);

  REQUIRE(system.declare_war(1, 2));

  int refugees = 0;
  int migrations = 0;
  for (int day = 0; day < 40; ++day) {
    system.update_daily();
    for (const auto& event : system.events()) {
      if (event.kind == FactionEventKind::Refugees) {
        ++refugees;
      }
      if (event.kind == FactionEventKind::Migration) {
        ++migrations;
      }
    }
  }

  REQUIRE(refugees >= 1);
  REQUIRE(migrations >= 1);
  REQUIRE(system.state(1) != nullptr);
  REQUIRE(system.state(1)->population > 0);
  REQUIRE(system.state(2)->population > 0);
}

TEST_CASE("economy_factions: player reputation drives diplomacy", "[economy_factions]") {
  FactionSystem system(19);
  const std::vector<FactionDef> defs = {make_traders(1)};
  add_all(system, defs);

  // Контакт поднимает репутацию.
  const auto contact = system.diplo_action(1, FactionAction::Contact);
  REQUIRE(contact.ok);
  REQUIRE(contact.reputation > 0);

  // Низкая репутация — союз отклоняется.
  system.adjust_reputation(1, -100);
  const auto refused = system.diplo_action(1, FactionAction::ProposeAlliance);
  REQUIRE_FALSE(refused.ok);
  REQUIRE(system.player_status(1) == DiplomaticStatus::Neutral);

  // Высокая репутация — союз принимается.
  system.adjust_reputation(1, 200);
  const auto accepted = system.diplo_action(1, FactionAction::ProposeAlliance);
  REQUIRE(accepted.ok);
  REQUIRE(system.player_allied(1));

  // Война и мир: мир не принимается при низкой репутации.
  REQUIRE(system.diplo_action(1, FactionAction::DeclareWar).ok);
  REQUIRE(system.player_at_war(1));
  system.adjust_reputation(1, -200);
  const auto bad_peace = system.diplo_action(1, FactionAction::MakePeace);
  REQUIRE_FALSE(bad_peace.ok);
  REQUIRE(system.player_at_war(1));

  system.adjust_reputation(1, 200);
  const auto good_peace = system.diplo_action(1, FactionAction::MakePeace);
  REQUIRE(good_peace.ok);
  REQUIRE_FALSE(system.player_at_war(1));
}

TEST_CASE("economy_factions: daily tick makes peace with a friendly player", "[economy_factions]") {
  FactionSystem system(23);
  const std::vector<FactionDef> defs = {make_militia(1)};
  add_all(system, defs);

  REQUIRE(system.diplo_action(1, FactionAction::DeclareWar).ok);
  REQUIRE(system.player_at_war(1));

  system.adjust_reputation(1, 200); // высокая репутация: фракция сама мирится
  for (int day = 0; day < 35; ++day) {
    system.update_daily();
  }

  REQUIRE_FALSE(system.player_at_war(1));
  REQUIRE(system.player_status(1) == DiplomaticStatus::Neutral);
}

TEST_CASE("economy_factions: deterministic by seed", "[economy_factions]") {
  REQUIRE(run_digest(42, 365) == run_digest(42, 365));
  REQUIRE(run_digest(42, 365) != run_digest(43, 365));
}

TEST_CASE("economy_factions: 20 factions x 365 days within budget", "[economy_factions]") {
  std::vector<FactionDef> defs;
  defs.reserve(20);
  for (int i = 0; i < 20; ++i) {
    const float aggression = static_cast<float>(i % 5) * 0.2f;
    const float trade = 1.0f - aggression;
    defs.push_back(make_faction(static_cast<DefId>(i + 1), aggression, trade,
                                80u + static_cast<std::uint32_t>(i) * 5u,
                                mask(FactionResponsibility::Leadership)));
  }

  FactionSystem system(123);
  add_all(system, defs);
  for (int day = 0; day < 10; ++day) { // прогрев: буфер событий/векторов
    system.update_daily();
  }

  constexpr int kDays = 365;
  const auto start = std::chrono::steady_clock::now();
  for (int day = 0; day < kDays; ++day) {
    system.update_daily();
  }
  const auto end = std::chrono::steady_clock::now();

  const double total_ms =
      std::chrono::duration<double, std::milli>(end - start).count();
  const double per_day_ms = total_ms / static_cast<double>(kDays);

#if defined(NDEBUG)
  constexpr double kBudgetMs = 5.0;
#else
  constexpr double kBudgetMs = 10.0; // Debug-запас (acceptance: Debug 10 мс)
#endif

  std::printf("economy_factions: 20 factions x 365 days = %.3f ms total, %.5f ms/day "
              "(budget %.1f ms/day)\n",
              total_ms, per_day_ms, kBudgetMs);
  REQUIRE(per_day_ms < kBudgetMs);
}

TEST_CASE("economy_factions: systems are independent and leak-free", "[economy_factions]") {
  const std::vector<FactionDef> defs = scenario_defs();

  for (int round = 0; round < 50; ++round) {
    FactionSystem system(static_cast<std::uint64_t>(round));
    add_all(system, defs);
    for (int day = 0; day < 5; ++day) {
      system.update_daily();
    }

    FactionSystem copy = system;
    copy.adjust_reputation(1, 10);
    REQUIRE(copy.reputation(1) == system.reputation(1) + 10);
    REQUIRE(copy.digest() != system.digest());
  }
}
