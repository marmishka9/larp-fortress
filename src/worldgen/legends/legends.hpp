#pragma once

// ---------------------------------------------------------------------------
// src/worldgen/legends/legends.hpp — легенды-lite (M8-LEGENDS-01) и саги/
// родословные (M8-LEGENDS-03).
//
// Зона: src/worldgen/legends/** (AGENTS.md §2). Контракты не меняются:
// используются типы include/contracts/worldgen.hpp (FactionId) и результат
// истории src/worldgen/history/history.hpp (HistoryResult/HistoryEvent/
// HistoryFaction/HistorySettlement). history.hpp — тот же модуль worldgen, это
// не межмодульное включение.
//
// Слой легенд строится ТОЛЬКО из HistoryResult + LegendsConfig::seed. Никаких
// scripted-героев, таблиц сюжета или внешних файлов нет:
//   * герои (LegendaryFigure) выводятся из событий, в которых участвует
//     фракция: основание поселений, войны, эпидемии, миграции. Фракция без
//     событий героя не получает. Годы жизни — окно [первое, последнее событие
//     фракции] плюс seed-разброс; deeds — маска заслуг фракции (lite-уровень:
//     пофакторная хроника не ведётся).
//   * артефакты (Artifact) — по одному на поселение, выведенному событием
//     kHistoryEventSettlementFounded; origin_site/year/owner берутся из события.
//   * осады (Siege) — пары kHistoryEventWarStart/kHistoryEventWarEnd. Место
//     осады — поселение защитника (сеть/год выбираются детерминированно),
//     длительность — payload события окончания войны, исход — из соотношения
//     сил (поселения атакующего из payload старта против поселений защитника,
//     основанных к году начала) плюс seed-разброс.
//
// Саги и родословные (M8-LEGENDS-03) — надстройка над готовыми figures/
// artifacts/sieges, без нового входа и без нового seed-потока:
//   * родословная (Lineage) строится по фракции: её герои упорядочены по
//     (birth_year, death_year, id) от старшего поколения к младшему; соседние
//     поколения соединены LineageEdge (parent -> child). Поколение 0 — корень.
//   * сага (Saga) — по одной на героя. Артефакт привязывается к герою той же
//     фракции, чей интервал жизни накрывает год артефакта (иначе — к ближайшему
//     старшему, иначе к первому герою фракции); осада — к герою защитника, чья
//     жизнь накрывает интервал осады, иначе к герою атакующего, иначе к
//     ближайшему герою защитника/атакующего. Исход саги — сводка побед/
//     поражений из deeds. Все привязки — детерминированные индексы.
//
// Гарантии:
//   * детерминизм: состояние — только SplitMix64 от seed и фиксированный
//     порядок обхода (events/ settlements/ factions как в HistoryResult).
//     Повторный build() даёт побайтно одинаковый результат.
//   * ссылки валидны: origin_site/site — только сайты из
//     HistoryResult::settlements; faction/attacker/defender/owner_faction —
//     только id из HistoryResult::factions (0 никогда не выдаётся как
//     участник).
//   * пустая история (без событий) даёт пустые легенды без падения.
//   * бюджет: 10k событий обрабатываются за < 20 мс в Debug; работа линейна по
//     числу событий/поселений, генерация имён ограничена LegendsConfig.
// ---------------------------------------------------------------------------

#include <cstdint>
#include <string>
#include <vector>

#include "contracts/worldgen.hpp"
#include "history.hpp"

namespace nd {

// Битовая маска заслуг героя. Числа стабильны, только дописывать.
inline constexpr std::uint32_t kLegendDeedFoundedSettlement = 1u << 0;
inline constexpr std::uint32_t kLegendDeedWagedWar = 1u << 1;
inline constexpr std::uint32_t kLegendDeedWonWar = 1u << 2;
inline constexpr std::uint32_t kLegendDeedLostWar = 1u << 3;
inline constexpr std::uint32_t kLegendDeedEnduredPlague = 1u << 4;
inline constexpr std::uint32_t kLegendDeedLedMigration = 1u << 5;
inline constexpr std::uint32_t kLegendDeedCommissionedArtifact = 1u << 6;
inline constexpr std::uint32_t kLegendDeedWelcomedMigrants = 1u << 7;

// Исход осады. Значения стабильны, только дописывать.
enum class SiegeOutcome : std::uint8_t {
  AttackerVictory = 0, // атакующий взял поселение
  DefenderHeld = 1,    // защитник отстоял
  Stalemate = 2,       // ничья/снятие осады
};

// Известная личность. Годы — в шкале истории (год 0 = начало хроники).
struct LegendaryFigure {
  std::string name;             // детерминированное процедурное имя
  FactionId faction = 0;        // id фракции из HistoryResult::factions
  std::uint32_t birth_year = 0; // <= death_year
  std::uint32_t death_year = 0; // >= birth_year
  std::uint32_t deeds = 0;      // маска kLegendDeed*
  std::uint32_t id = 0;         // индекс в LegendsResult::figures, стабилен
};

// Артефакт, связанный с поселением-местом происхождения.
struct Artifact {
  std::string name;              // детерминированное процедурное имя
  std::uint32_t origin_site = 0; // сайт из HistoryResult::settlements
  std::uint32_t year = 0;        // год события основания поселения
  FactionId owner_faction = 0;   // владелец из события основания
};

// Осада/битва, выведенная из пары WarStart/WarEnd. site — поселение
// защитника (или атакующего, если у защитника поселений нет).
struct Siege {
  std::uint32_t site = 0;
  FactionId attacker = 0;
  FactionId defender = 0;
  std::uint32_t year = 0;           // год начала войны
  std::uint32_t duration_years = 0; // >= 1
  SiegeOutcome outcome = SiegeOutcome::Stalemate;
};

// Исход саги — сводка побед/поражений героя (из LegendaryFigure::deeds).
// Значения стабильны, только дописывать.
enum class SagaOutcome : std::uint8_t {
  Triumph = 0,  // побед больше, чем поражений
  Tragedy = 1,  // поражений больше, чем побед
  Enduring = 2, // ничья/герой не воевал
};

// Родословная связь двух героев одной фракции. parent_id/child_id — индексы в
// LegendsResult::figures (LegendaryFigure::id). generation >= 1: child —
// поколение generation, parent — generation - 1.
struct LineageEdge {
  std::uint32_t parent_id = 0;
  std::uint32_t child_id = 0;
  std::uint32_t generation = 0;
};

// Родословная фракции. member_ids — индексы в LegendsResult::figures,
// отсортированы от старшего поколения к младшему. root_id == member_ids[0].
struct Lineage {
  FactionId faction = 0;
  std::uint32_t root_id = 0;
  std::vector<std::uint32_t> member_ids;
};

// Сага героя. figure_id — индекс в LegendsResult::figures; artifact_ids/
// siege_ids — индексы в LegendsResult::artifacts/sieges. Все ссылки валидны.
struct Saga {
  std::uint32_t figure_id = 0;
  std::string title; // детерминированное название
  std::uint32_t birth_year = 0;
  std::uint32_t death_year = 0;
  SagaOutcome outcome = SagaOutcome::Enduring;
  std::vector<std::uint32_t> artifact_ids;
  std::vector<std::uint32_t> siege_ids;
};

struct LegendsStats {
  std::uint32_t total_events = 0;          // входных событий истории
  std::uint32_t figures = 0;               // размер figures
  std::uint32_t artifacts = 0;             // размер artifacts
  std::uint32_t sieges = 0;                // размер sieges
  std::uint32_t factions_with_figures = 0; // сколько фракций дали героя
  std::uint32_t sagas = 0;                 // размер sagas (== figures)
  std::uint32_t lineages = 0;              // размер lineages
  std::uint32_t lineage_edges = 0;         // размер lineage_edges
  std::uint32_t linked_artifacts = 0;      // артефактов в сагах
  std::uint32_t linked_sieges = 0;         // осад в сагах
};

// Результат. Порядок детерминирован: figures — по возрастанию id фракции и
// индекса героя; artifacts — по (year, origin_site, owner_faction); sieges —
// по (year, site, attacker, defender); sagas — по figure_id; lineages — по
// faction; lineage_edges — по (parent_id, child_id).
struct LegendsResult {
  std::vector<LegendaryFigure> figures;
  std::vector<Artifact> artifacts;
  std::vector<Siege> sieges;
  LegendsStats stats;
  std::vector<Saga> sagas;
  std::vector<Lineage> lineages;
  std::vector<LineageEdge> lineage_edges;
};

inline constexpr std::uint32_t kDefaultLegendMaxFigures = 64;
inline constexpr std::uint32_t kDefaultLegendMaxArtifacts = 64;
inline constexpr std::uint32_t kDefaultLegendMaxSieges = 64;
inline constexpr std::uint32_t kMaxLegendsLimit = 65535;

// Параметры слоя легенд. 0 в max_* — без ограничения (вход и так ограничен
// числом событий/поселений истории); значения выше kMaxLegendsLimit
// зажимаются.
struct LegendsConfig {
  std::uint64_t seed = 0;
  std::uint32_t max_figures = kDefaultLegendMaxFigures;
  std::uint32_t max_artifacts = kDefaultLegendMaxArtifacts;
  std::uint32_t max_sieges = kDefaultLegendMaxSieges;
};

// Детерминированный генератор легенд. Класс без состояния между вызовами:
// build() можно звать сколько угодно раз.
class LegendsGenerator {
public:
  explicit LegendsGenerator(LegendsConfig config = {}) noexcept;

  [[nodiscard]] const LegendsConfig& config() const noexcept {
    return config_;
  }

  // Строит легенды из истории. Не меняет history. Для пустой истории
  // возвращает пустые векторы и нулевую статистику.
  [[nodiscard]] LegendsResult build(const HistoryResult& history) const;

private:
  LegendsConfig config_;
};

// Имя исхода осады для отладки/отчётов. Неизвестное значение -> "unknown".
[[nodiscard]] const char* siege_outcome_name(SiegeOutcome outcome) noexcept;

// Имя исхода саги для отладки/отчётов. Неизвестное значение -> "unknown".
[[nodiscard]] const char* saga_outcome_name(SagaOutcome outcome) noexcept;

} // namespace nd
