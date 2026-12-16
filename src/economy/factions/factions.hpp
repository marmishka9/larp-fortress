#pragma once

// ---------------------------------------------------------------------------
// src/economy/factions/factions.hpp — фракции и дипломатия (M8-FACTIONS-02).
//
// Зона: src/economy/factions/** (AGENTS.md §2). Контракт: contracts/economy.hpp
// (FactionId/Caravan) и contracts/data.hpp (FactionDef).
//
// Модель (docs/SPEC.md §15):
//   * каждая фракция — запись FactionState: ресурсы (еда, материалы,
//     богатство), армия, население и территория. Начальные значения выводятся
//     из FactionDef (max_pop, sites, aggression, trade, tech_level);
//   * архетип (ethics/values/positions) не хранится как указатель: при add()
//     из него выводятся эффективные aggression/trade/diplomacy/militarism.
//     Это убирает зависимость от времени жизни FactionDef и не тянет строки в
//     горячий путь; def_id остаётся для внешних таблиц/сейва;
//   * отношения фракций хранятся попарно в [-100, 100] плюс статус
//     Neutral/War/Alliance. Отношение симметрично: запись (a, b) и (b, a)
//     всегда совпадают;
//   * ежедневный тик (update_daily) двигает экономику/армию, дрейф отношений,
//     объявляет войны и союзы, заключает мир по истощению, порождает
//     миграцию/беженцев. Решения о войне/мире/союзе — детерминированные
//     пороги; Rng используется только для шума отношений и мирной миграции,
//     поэтому один seed даёт один и тот же ряд состояний;
//   * репутация игрока [-100, 100] хранится отдельно (PlayerStanding) и влияет
//     на дипломатические действия: торговля, союз и мир принимаются только при
//     достаточной репутации;
//   * M8-FACTIONS-02: статус отношений превращается в два числовых канала
//     влияния. `trade_factor` — множитель объёма/цены каравана между двумя
//     сторонами: союз даёт >1, нейтралитет — [0,1] от отношения, война — 0.
//     `raid_chance` — дневная вероятность налёта: война даёт максимальный шанс,
//     вражда (отношение <= kRaidAttitude) — растущий с враждой, союз — 0.
//     Оба канала доступны и для пары фракций, и для игрока (по репутации);
//     M46-ECON-01: дневной доход фракции от торговли с игроком идёт только от
//     превышения player_trade_factor над нейтральной базой 0.5
//     (kPlayerTradeWealth): нейтральная репутация 0 даёт 0, союз/дружественная
//     репутация — положительную надбавку, вражда — 0;
//   * налёты (`raids_pass`) бросаются детерминированно от seed/дня/пары через
//     хеш, не трогая поток Rng, поэтому не сдвигают остальную симуляцию.
//     Налёт отбирает богатство/материалы и немного население, пишет событие
//     Raid; вражда сама по себе (без войны) уже порождает рейды;
//   * события (war/peace/alliance/migration/refugees/famine/raid) копятся в
//     буфере последнего тика: без глобального состояния и без роста памяти в
//     установившемся режиме (буфер очищается и переиспользуется).
//
// Бюджет: docs/PERFORMANCE.md §2 «Мир и фракции» — 0,5 мс раз в игровой день
// (acceptance M8-FACTIONS-02: 20 фракций < 1 мс/день в Debug).
// 20 фракций = 190 пар; тик — O(n^2) без аллокаций и без std::map.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <vector>

#include "contracts/economy.hpp"

namespace nd {
namespace factions {

// Статус отношений двух фракций (и игрока с фракцией — тот же enum).
// Значения входят в сейв: добавлять перед Count, не перенумеровывать.
enum class DiplomaticStatus : std::uint8_t {
  Neutral = 0,
  War = 1,
  Alliance = 2,
  Count = 3,
};

// Дипломатическое действие игрока по отношению к фракции.
enum class FactionAction : std::uint8_t {
  Contact = 0,         // контакт: небольшой рост репутации
  Trade = 1,           // торговля: репутация и богатство фракции
  ProposeAlliance = 2, // союз: нужен высокий порог репутации
  DeclareWar = 3,      // война: репутация падает до минимума
  MakePeace = 4,       // мир: нужна репутация не ниже порога
  Count = 5,
};

// Тип события фракционной симуляции. b == 0 — событие с участием игрока
// (a = фракция) или одностороннее (голод).
enum class FactionEventKind : std::uint8_t {
  WarDeclared = 0,
  PeaceMade = 1,
  AllianceFormed = 2,
  AllianceBroken = 3,
  Migration = 4, // мирная миграция между дружественными фракциями
  Refugees = 5,  // беженцы из зоны войны
  Famine = 6,
  Raid = 7, // налёт на фракцию, воюющую с игроком
  PlayerPeace = 8,
  Count = 9,
};

struct FactionEvent {
  FactionEventKind kind = FactionEventKind::WarDeclared;
  FactionId a = 0;
  FactionId b = 0;        // 0 = вторая сторона отсутствует (игрок/одностороннее)
  std::int32_t value = 0; // величина (люди/урон), смысл зависит от kind
};

// Запись отношения. Симметрична: (a, b) == (b, a).
struct Relation {
  std::int32_t attitude = 0; // -100..100
  DiplomaticStatus status = DiplomaticStatus::Neutral;
  std::uint16_t war_days = 0;   // длительность текущей войны, дней
  std::uint16_t truce_days = 0; // перемирие после мира, дней
};

// Положение игрока у фракции.
struct PlayerStanding {
  std::int32_t reputation = 0; // -100..100
  DiplomaticStatus status = DiplomaticStatus::Neutral;
  std::uint16_t war_days = 0;
  std::uint16_t truce_days = 0;
};

// Изменяемое состояние фракции. Производные от FactionDef поля (aggression,
// trade, diplomacy, ethics/values/positions) фиксируются в add() и дальше не
// зависят от времени жизни дефа.
struct FactionState {
  FactionId id = 0; // FactionId = DefId фракции, 1..N, 0 = «нет»
  DefId def_id = 0;

  float aggression = 0.0f; // эффективная, 0..1
  float trade = 0.0f;      // эффективная, 0..1
  float diplomacy = 0.0f;  // эффективная, 0..1
  std::uint8_t tech_level = 0;

  std::uint32_t ethics = 0;    // сколько ethics у FactionDef
  std::uint32_t values = 0;    // сколько values у FactionDef
  std::uint32_t positions = 0; // сумма number по positions

  std::uint32_t population = 0;
  std::uint32_t max_pop = 1;
  std::uint32_t army = 0;      // условные «бойцы»
  std::uint32_t territory = 0; // число сайтов/клеток, >= 1

  float food = 0.0f;
  float materials = 0.0f;
  float wealth = 0.0f;
};

// Результат дипломатического действия игрока.
struct ActionResult {
  bool ok = false;
  FactionAction action = FactionAction::Contact;
  DiplomaticStatus status = DiplomaticStatus::Neutral; // статус игрока после
  std::int32_t reputation = 0;                         // репутация после
};

// --- Пороги и коэффициенты модели (единый источник истины) -----------------
inline constexpr int kAttitudeMin = -100;
inline constexpr int kAttitudeMax = 100;
inline constexpr int kWarAttitude = -60;                    // при <= — возможна война
inline constexpr int kAllianceAttitude = 60;                // при >= — возможен союз
inline constexpr int kAllianceBreakAttitude = 10;           // ниже — союз распадается
inline constexpr float kWarAggression = 0.5f;               // порог агрессии для войны
inline constexpr float kAllianceTrade = 0.2f;               // минимум trade для союза
inline constexpr int kMaxAttitudeStep = 4;                  // шаг дрейфа отношений за день
inline constexpr int kPostWarAttitude = -20;                // пол отношений после мира
inline constexpr std::uint16_t kStartTruceDays = 30;        // перемирие после мира
inline constexpr std::uint16_t kWarMaxDays = 90;            // истощение войны
inline constexpr std::uint16_t kRefugeeIntervalDays = 10;   // беженцы раз в N дней
inline constexpr std::uint16_t kMigrationIntervalDays = 30; // мирная миграция
inline constexpr int kMigrationMinAttitude = 70;
inline constexpr float kMigrationMinTrade = 0.5f;
inline constexpr std::uint16_t kPlayerPeaceDays = 30; // игрок: мир по репутации
inline constexpr int kPlayerPeaceReputation = 40;
inline constexpr std::uint16_t kForcedPlayerPeaceDays = 90; // принудительный мир
inline constexpr int kTradeReputationMin = -40;
inline constexpr int kAllianceReputationMin = 50;
inline constexpr int kPeaceReputationMin = -20;

// --- Влияние дипломатии на торговлю и рейды (M8-FACTIONS-02) ----------------
// Нейтральный trade_factor = 0.5 + отношение/200, то есть 0 при -100 и 1 при
// +100; союз добавляет бонус, война полностью запрещает торговлю.
inline constexpr float kTradeNeutralBase = 0.5f;
inline constexpr float kTradeAllianceBonus = 0.25f; // 1.0 + bonus*(0.5 + trade)
inline constexpr float kTradePartnerWealth = 0.05f; // богатство за единицу trade_factor
// M46-ECON-01: дневной доход фракции от торговли с игроком идёт от
// превышения player_trade_factor над нейтральной базой kTradeNeutralBase
// (0.5): нейтральная репутация (0) даёт 0 — как до M46, союз/дружественная
// репутация — положительную надбавку, вражда — 0 (не отрицательный доход).
// Численное обоснование (M47-ECON-LATE):
//   * нейтральная база 0.5 — это ровно player_trade_factor при репутации 0
//     (0.5 + 0/200); excess = max(0, factor - 0.5), поэтому вражда (factor 0)
//     не создаёт убытка, а нейтраль побитово совпадает с формулой до M46;
//   * kPlayerTradeWealth = 1.0 — богатство за единицу excess: дружественная
//     репутация 100 (factor 1.0, excess 0.5) даёт +0.5 богатства/день, союз
//     (factor 1.0 + 0.25*(0.5+trade) ≤ 1.375, excess ≤ 0.875) — до +0.875/день;
//     это заметно на фоне базового trade*territory*2 (типично единицы/день),
//     но не обнуляет роль kTradePartnerWealth * factor (≤0.05*1.375 ≈ 0.069
//     на партнёра), поэтому вклад игрока — награда за репутацию, а не дотация.
inline constexpr float kPlayerTradeWealth = 1.0f; // богатство за единицу превышения trade_factor

// Вражда (attitude <= kRaidAttitude) уже порождает налёты без объявления войны.
inline constexpr int kRaidAttitude = -30;
inline constexpr float kRaidNeutralChance = 0.25f; // максимум в мирное время
inline constexpr float kRaidWarChance = 0.15f;     // база при войне
inline constexpr float kRaidWarAggression = 0.35f; // + aggression * это
inline constexpr float kRaidPlayerWarChance = 0.05f;
inline constexpr float kRaidPlayerWarAggression = 0.10f;
inline constexpr float kRaidMaxChance = 0.90f;

// Репутация игрока меняется, когда его союзник вступает в войну/мирится.
inline constexpr int kAllyWarReputationPenalty = 10;
inline constexpr int kAllyPeaceReputationBonus = 5;

// Система фракций и дипломатии. Всё состояние принадлежит экземпляру,
// глобального состояния нет. Копирование даёт независимую систему.
class FactionSystem {
public:
  explicit FactionSystem(std::uint64_t seed = 0);

  // --- Регистрация ---------------------------------------------------------
  // def.id должен быть ненулевым и уникальным; иначе false. Начальные ресурсы,
  // армия и отношения с уже добавленными фракциями выводятся из def и rng.
  // Порядок add() входит в детерминизм (он задаёт поток rng).
  bool add(const FactionDef& def);

  std::size_t count() const noexcept {
    return factions_.size();
  }
  FactionId id_at(std::size_t index) const noexcept;

  const FactionState* state(FactionId id) const noexcept;
  FactionState* state(FactionId id) noexcept;

  // --- Отношения фракций ---------------------------------------------------
  Relation relation(FactionId a, FactionId b) const noexcept;
  std::int32_t attitude(FactionId a, FactionId b) const noexcept;
  DiplomaticStatus status(FactionId a, FactionId b) const noexcept;
  bool at_war(FactionId a, FactionId b) const noexcept;
  bool allied(FactionId a, FactionId b) const noexcept;

  // Прямые правки отношения/статуса (для сценариев, сейва и тестов).
  void set_attitude(FactionId a, FactionId b, int value) noexcept;
  void adjust_attitude(FactionId a, FactionId b, int delta) noexcept;
  bool declare_war(FactionId a, FactionId b) noexcept;
  bool make_peace(FactionId a, FactionId b) noexcept;
  bool form_alliance(FactionId a, FactionId b) noexcept;
  bool break_alliance(FactionId a, FactionId b) noexcept;

  std::size_t war_count() const noexcept;
  std::size_t alliance_count() const noexcept;

  // --- Влияние на торговлю и рейды ----------------------------------------
  // Множитель объёма/цены каравана между a и b: война — 0, нейтралитет —
  // [0, 1] от отношения, союз — > 1. Без побочных эффектов.
  float trade_factor(FactionId a, FactionId b) const noexcept;

  // Дневная вероятность налёта a на b, [0, kRaidMaxChance]. Союз — 0,
  // война — высокая, вражда (attitude <= kRaidAttitude) — растёт с враждой.
  float raid_chance(FactionId a, FactionId b) const noexcept;

  // --- Игрок ---------------------------------------------------------------
  std::int32_t reputation(FactionId id) const noexcept;
  void adjust_reputation(FactionId id, int delta) noexcept;
  DiplomaticStatus player_status(FactionId id) const noexcept;
  bool player_at_war(FactionId id) const noexcept;
  bool player_allied(FactionId id) const noexcept;

  // Те же каналы влияния для караванов/рейдов игрока — от репутации и статуса.
  float player_trade_factor(FactionId id) const noexcept;
  float player_raid_chance(FactionId id) const noexcept;

  // Дипломатическое действие игрока. Пороги репутации — константы k* выше.
  ActionResult diplo_action(FactionId id, FactionAction action) noexcept;

  // --- Тик и события -------------------------------------------------------
  // Один игровой день. Буфер events() очищается в начале тика.
  void update_daily() noexcept;

  const std::vector<FactionEvent>& events() const noexcept {
    return events_;
  }
  void clear_events() noexcept {
    events_.clear();
  }

  std::uint64_t day() const noexcept {
    return day_;
  }
  std::uint64_t seed() const noexcept {
    return seed_;
  }

  // FNV-1a по всему числовому состоянию: детерминизм и сравнение сейвов.
  std::uint64_t digest() const noexcept;

private:
  static constexpr std::size_t kInvalidIndex = static_cast<std::size_t>(-1);

  std::size_t index_of(FactionId id) const noexcept;
  void write_relation(std::size_t i, std::size_t j, const Relation& relation) noexcept;

  void declare_war_at(std::size_t i, std::size_t j) noexcept;
  void make_peace_at(std::size_t i, std::size_t j) noexcept;
  void form_alliance_at(std::size_t i, std::size_t j) noexcept;
  void break_alliance_at(std::size_t i, std::size_t j) noexcept;
  void push_event(FactionEventKind kind, FactionId a, FactionId b, std::int32_t value) noexcept;

  float trade_factor_at(std::size_t i, std::size_t j) const noexcept;
  float raid_chance_at(std::size_t i, std::size_t j) const noexcept;

  void economy_pass() noexcept;
  void relations_pass() noexcept;
  void raids_pass() noexcept;
  void player_pass() noexcept;

  void apply_raid(std::size_t raider, std::size_t target) noexcept;

  void transfer_population(std::size_t from, std::size_t to, std::uint32_t amount) noexcept;
  void maybe_migrate(std::size_t i, std::size_t j) noexcept;
  std::uint32_t refugee_amount(std::size_t index) const noexcept;
  std::size_t refugee_receiver(std::size_t from, std::size_t avoid) const noexcept;

  std::uint64_t seed_ = 0;
  Rng rng_{};
  std::uint64_t day_ = 0;

  std::vector<FactionState> factions_;
  std::vector<Relation> relations_;     // n * n, симметрично
  std::vector<PlayerStanding> players_; // n
  std::vector<FactionEvent> events_;
};

} // namespace factions
} // namespace nd
