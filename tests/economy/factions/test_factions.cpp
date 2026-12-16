// tests/economy/factions/test_factions.cpp — тесты задачи M8-FACTIONS-02.
//
// Зона: tests/economy/factions/** (AGENTS.md §2).
//
// Покрытие:
//   * отношения ухудшаются/улучшаются и зажимаются в [-100, 100];
//   * объявление войны/мира, автовойна по порогу, распад/образование союза;
//   * беженцы и мирная миграция порождают события, население не теряется в 0;
//   * репутация игрока влияет на решения (союз/мир принимаются только при
//     достаточной репутации; ежедневный тик мирится при высокой репутации);
//   * M8-FACTIONS-02: союз/война меняют trade_factor (и дневной доход),
//     репутация открывает/закрывает торговлю игрока;
//   * M8-FACTIONS-02: вражда (без войны) порождает рейды, союз их исключает,
//     война повышает шанс налёта на игрока;
//   * детерминизм по seed/дню: одинаковый seed — одинаковый digest и
//     одинаковая последовательность событий/рейдов;
//   * 20 фракций × 365 дней укладываются в бюджет (0,5 мс/день Release,
//     1 мс/день Debug — docs/PERFORMANCE.md §2 «Мир и фракции» и acceptance);
//   * RAII: копирование/уничтожение систем без утечек (ловит ASan-сборка).

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <utility>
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
                      mask(FactionResponsibility::Leadership) | mask(FactionResponsibility::Trade));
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
  defs.push_back(
      make_faction(4, 0.4f, 0.6f, 90,
                   mask(FactionResponsibility::Leadership) | mask(FactionResponsibility::Trade)));
  defs.push_back(make_faction(5, 0.2f, 0.8f, 70,
                              mask(FactionResponsibility::Leadership) |
                                  mask(FactionResponsibility::Diplomacy)));
  defs.push_back(make_faction(6, 0.7f, 0.1f, 40, mask(FactionResponsibility::Military)));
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

// Прирост богатства фракции 1 за один день: союз с фракцией 2 против
// нейтралитета с тем же отношением. Всё остальное одинаково (тот же seed,
// те же дефы), поэтому разница — вклад trade_factor.
float daily_wealth_delta(bool allied) {
  FactionSystem system(31);
  const std::vector<FactionDef> defs = {make_traders(1), make_traders(2)};
  add_all(system, defs);
  system.set_attitude(1, 2, 0);
  if (allied) {
    REQUIRE(system.form_alliance(1, 2));
  }
  const float before = system.state(1)->wealth;
  system.update_daily();
  return system.state(1)->wealth - before;
}

// Прирост богатства фракции 1 за один день при заданной репутации игрока.
// Всё остальное (seed, дефы, отношение) одинаково, поэтому разница — вклад
// player_trade_factor (M46-ECON-01).
float daily_wealth_delta_with_reputation(int reputation) {
  FactionSystem system(31);
  const std::vector<FactionDef> defs = {make_traders(1), make_traders(2)};
  add_all(system, defs);
  system.set_attitude(1, 2, 0);
  system.adjust_reputation(1, reputation);
  const float before = system.state(1)->wealth;
  system.update_daily();
  return system.state(1)->wealth - before;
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

TEST_CASE("economy_factions: alliance raises trade, war blocks it", "[economy_factions]") {
  FactionSystem system(29);
  add_all(system, {make_traders(1), make_traders(2), make_militia(3)});

  // Нейтралитет: множитель в [0, 1] и растёт с отношением.
  system.set_attitude(1, 2, 0);
  const float neutral = system.trade_factor(1, 2);
  REQUIRE(neutral > 0.0f);
  REQUIRE(neutral <= 1.0f);
  system.set_attitude(1, 2, 40);
  REQUIRE(system.trade_factor(1, 2) > neutral);

  // Союз: торговля выгоднее нейтралитета.
  REQUIRE(system.form_alliance(1, 2));
  const float allied = system.trade_factor(1, 2);
  REQUIRE(allied > 1.0f);
  REQUIRE(system.allied(1, 2));
  REQUIRE(system.trade_factor(2, 1) == allied); // симметрично

  // Война полностью запрещает торговлю.
  REQUIRE(system.declare_war(1, 3));
  REQUIRE(system.trade_factor(1, 3) == 0.0f);
  REQUIRE(system.trade_factor(3, 1) == 0.0f);

  // И это видно в экономике: союзный день богаче нейтрального.
  REQUIRE(daily_wealth_delta(true) > daily_wealth_delta(false));
}

TEST_CASE("economy_factions: player reputation feeds faction wealth", "[economy_factions]") {
  // M46-ECON-01: доход идёт только от превышения player_trade_factor над
  // нейтральной базой 0.5. Нейтральная репутация 0 (factor 0.5) не даёт
  // ничего, вражда (factor 0) — тоже 0 (не отрицательный доход), высокая
  // репутация 100 (factor 1.0) добавляет +0.5 богатства в день.
  const float hostile = daily_wealth_delta_with_reputation(-100);
  const float neutral = daily_wealth_delta_with_reputation(0);
  const float friendly = daily_wealth_delta_with_reputation(100);

  REQUIRE(friendly > neutral);
  REQUIRE(neutral == hostile); // нейтраль 0 и вражда дают одинаковый базовый прирост
  REQUIRE(neutral > 0.0f);     // базовый доход фракции остался (не обнулён)
  REQUIRE(hostile >= 0.0f);    // рейд/вражда не создают отрицательного дохода

  // Прирост от игрока — ровно превышение над базой: friendly 0.5, neutral 0.
  REQUIRE(friendly - neutral > 0.4f);
  REQUIRE(friendly - neutral < 0.6f);
  REQUIRE(neutral - hostile == 0.0f);
}

TEST_CASE("economy_factions: neutral_faction_has_no_player_income", "[economy_factions]") {
  // M46-ECON-01: нейтральная фракция с репутацией 0 не получает дотации от
  // «торговли с игроком»: богатство за день совпадает с прежней формулой без
  // вклада игрока (побитово), а вражда не делает доход отрицательным.
  FactionSystem system(31);
  const std::vector<FactionDef> defs = {make_traders(1), make_traders(2)};
  add_all(system, defs);
  system.set_attitude(1, 2, 0);

  const float partner_factor = system.trade_factor(1, 2);
  const auto before = *system.state(1);
  system.update_daily();
  const auto after = *system.state(1);

  const float wealth_cap = static_cast<float>(before.population) * 8.0f + 8.0f;
  float expected_delta = before.trade * static_cast<float>(before.territory) * 2.0f -
                         static_cast<float>(before.army) * 0.05f;
  expected_delta += nd::factions::kTradePartnerWealth * partner_factor;
  const float raw_wealth = before.wealth + expected_delta;
  const float expected_wealth =
      raw_wealth < 0.0f ? 0.0f : (raw_wealth > wealth_cap ? wealth_cap : raw_wealth);

  REQUIRE(after.wealth == expected_wealth); // ровно как до M46, без вклада игрока

  // Вражда/война даёт 0, а не отрицательный доход от игрока.
  FactionSystem hostile(31);
  add_all(hostile, defs);
  hostile.set_attitude(1, 2, 0);
  hostile.adjust_reputation(1, -100);
  const auto hostile_before = *hostile.state(1);
  hostile.update_daily();
  const auto hostile_after = *hostile.state(1);
  const float hostile_cap = static_cast<float>(hostile_before.population) * 8.0f + 8.0f;
  float hostile_expected_delta =
      hostile_before.trade * static_cast<float>(hostile_before.territory) * 2.0f -
      static_cast<float>(hostile_before.army) * 0.05f;
  hostile_expected_delta += nd::factions::kTradePartnerWealth * partner_factor;
  const float raw_hostile = hostile_before.wealth + hostile_expected_delta;
  const float expected_hostile =
      raw_hostile < 0.0f ? 0.0f : (raw_hostile > hostile_cap ? hostile_cap : raw_hostile);
  REQUIRE(hostile_after.wealth == expected_hostile);
  REQUIRE(hostile_after.wealth >= hostile_before.wealth);
}

TEST_CASE("economy_factions: hostility drives raids, alliance prevents them",
          "[economy_factions]") {
  // Вражда без войны: агрессия ниже kWarAggression, отношение -100.
  FactionSystem hostile(37);
  const std::vector<FactionDef> hostile_defs = {
      make_faction(1, 0.49f, 0.0f, 120, mask(FactionResponsibility::Leadership)),
      make_faction(2, 0.49f, 0.0f, 120, mask(FactionResponsibility::Leadership))};
  add_all(hostile, hostile_defs);
  hostile.set_attitude(1, 2, -100);
  REQUIRE(hostile.raid_chance(1, 2) > 0.0f);
  REQUIRE_FALSE(hostile.at_war(1, 2));

  int faction_raids = 0;
  for (int day = 0; day < 60; ++day) {
    hostile.update_daily();
    for (const auto& event : hostile.events()) {
      if (event.kind == FactionEventKind::Raid && event.b != 0) {
        ++faction_raids;
      }
    }
  }
  REQUIRE(faction_raids >= 1);
  REQUIRE_FALSE(hostile.at_war(1, 2)); // вражда сама войну не объявляет
  REQUIRE(hostile.state(1)->population > 0);
  REQUIRE(hostile.state(2)->population > 0);

  // Союзники не рейдят друг друга.
  FactionSystem allied(37);
  add_all(allied, {make_traders(1), make_traders(2)});
  REQUIRE(allied.form_alliance(1, 2));
  REQUIRE(allied.raid_chance(1, 2) == 0.0f);
  REQUIRE(allied.raid_chance(2, 1) == 0.0f);

  int allied_raids = 0;
  for (int day = 0; day < 60; ++day) {
    allied.update_daily();
    for (const auto& event : allied.events()) {
      if (event.kind == FactionEventKind::Raid) {
        ++allied_raids;
      }
    }
  }
  REQUIRE(allied_raids == 0);
  REQUIRE(allied.allied(1, 2));
}

TEST_CASE("economy_factions: reputation gates player trade and raids", "[economy_factions]") {
  FactionSystem system(43);
  add_all(system, {make_traders(1)});

  // Нейтральная репутация: торговля частичная, рейдов нет.
  REQUIRE(system.player_trade_factor(1) > 0.0f);
  REQUIRE(system.player_trade_factor(1) < 1.0f);
  REQUIRE(system.player_raid_chance(1) == 0.0f);

  // Враждебная репутация: торговля закрыта, рейды открыты.
  system.adjust_reputation(1, -100);
  REQUIRE(system.player_trade_factor(1) == 0.0f);
  REQUIRE(system.player_raid_chance(1) > 0.0f);

  // Дружественная репутация: торговля почти полная.
  system.adjust_reputation(1, 200);
  REQUIRE(system.player_trade_factor(1) > 0.9f);

  // Союз: торговля выгоднее единицы, рейдов нет.
  REQUIRE(system.diplo_action(1, FactionAction::ProposeAlliance).ok);
  REQUIRE(system.player_allied(1));
  REQUIRE(system.player_trade_factor(1) > 1.0f);
  REQUIRE(system.player_raid_chance(1) == 0.0f);

  // Война: торговля 0, шанс налёта на караваны игрока положительный.
  REQUIRE(system.diplo_action(1, FactionAction::DeclareWar).ok);
  REQUIRE(system.player_trade_factor(1) == 0.0f);
  REQUIRE(system.player_raid_chance(1) > 0.0f);
}

TEST_CASE("economy_factions: allied faction war changes player reputation", "[economy_factions]") {
  FactionSystem system(47);
  add_all(system, {make_militia(1), make_traders(2)});

  system.adjust_reputation(2, 100);
  REQUIRE(system.diplo_action(2, FactionAction::ProposeAlliance).ok);
  REQUIRE(system.player_allied(2));

  const std::int32_t before = system.reputation(1);
  REQUIRE(system.declare_war(1, 2));
  REQUIRE(system.at_war(2, 1));
  REQUIRE(system.reputation(1) == before - 10); // союзник втянул игрока в войну

  REQUIRE(system.make_peace(1, 2));
  REQUIRE(system.reputation(1) == before - 10 + 5);
}

TEST_CASE("economy_factions: raids are deterministic by seed and day", "[economy_factions]") {
  const auto run = [](std::uint64_t seed) {
    FactionSystem system(seed);
    const std::vector<FactionDef> defs = {
        make_faction(1, 0.49f, 0.0f, 120, mask(FactionResponsibility::Leadership)),
        make_faction(2, 0.49f, 0.0f, 120, mask(FactionResponsibility::Leadership)),
        make_faction(3, 0.2f, 0.5f, 90, mask(FactionResponsibility::Leadership))};
    add_all(system, defs);
    system.set_attitude(1, 2, -100);
    int raids = 0;
    for (int day = 0; day < 120; ++day) {
      system.update_daily();
      for (const auto& event : system.events()) {
        if (event.kind == FactionEventKind::Raid) {
          ++raids;
        }
      }
    }
    return std::pair<std::uint64_t, int>{system.digest(), raids};
  };

  const auto first = run(55);
  const auto second = run(55);
  REQUIRE(first.first == second.first);
  REQUIRE(first.second == second.second);
  REQUIRE(first.second >= 1);
  REQUIRE(run(56).first != first.first);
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

  const double total_ms = std::chrono::duration<double, std::milli>(end - start).count();
  const double per_day_ms = total_ms / static_cast<double>(kDays);

#if defined(NDEBUG)
  constexpr double kBudgetMs = 0.5; // docs/PERFORMANCE.md §2 «Мир и фракции»
#else
  constexpr double kBudgetMs = 1.0; // acceptance M8-FACTIONS-02: 20 фракций < 1 мс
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
