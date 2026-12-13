#pragma once

// ---------------------------------------------------------------------------
// src/worldgen/history/history.hpp — история-lite (M8-HIST-01).
//
// Зона: src/worldgen/history/** (AGENTS.md §2). Контракт — только
// include/contracts/worldgen.hpp (WorldMap/WorldCell/HistoryEvent) и
// include/contracts/core.hpp (FactionId). Контракты не меняются.
//
// Генератор детерминирован: всё состояние выводится из HistoryConfig::seed и
// входной карты WorldMap. Порядок обхода фиксирован (row-major), хеш-таблицы с
// неопределённым порядком не используются. Один и тот же seed + одна и та же
// карта дают побайтно одинаковый массив HistoryEvent, одинаковые объекты
// фракций/поселений и одинаковые faction-id, записанные в WorldMap.
//
// Что делает generate(map):
//   1. если во входной карте уже есть фракции (хотя бы одна клетка с
//      faction != 0), их id переиспользуются как есть: seat = первая клетка
//      этого id, а faction-id карты не перезаписываются. Иначе выбирает места
//      фракций и записывает их id в WorldCell::faction (море/биом 0 — 0);
//   2. снимает у всех клеток только kHistoryCellFlagSettlement (прочие биты
//      site_flags сохраняются; повторный вызов идемпотентен), затем выбирает
//      поселения по пригодности рельефа/климата и ставит этот бит заново;
//   3. проигрывает 30 лет (HistoryConfig::years): основание поселений, войны,
//      эпидемии, миграции. События-инциденты берут участников и масштаб из seed;
//      базовый набор гарантирует присутствие каждого типа события (никаких
//      scripted-кампаний — только процедурные параметры).
//   4. сортирует события по году (затем kind/site/a/b/payload) и считает
//      согласованную статистику.
//
// Семантика HistoryEvent по kind (числа стабильны, только дописывать):
//   kHistoryEventSettlementFounded: a = фракция-владелец, b = 0,
//       site = индекс ячейки поселения, payload = население при основании.
//   kHistoryEventWarStart: a = агрессор, b = защитник, site = 0,
//       payload = число поселений агрессора, основанных к году начала войны
//       (founded_year <= year).
//   kHistoryEventWarEnd: a = агрессор, b = защитник, site = 0,
//       payload = длительность войны в годах (>= 1).
//   kHistoryEventPlague: a = фракция пострадавшего поселения, b = 0,
//       site = индекс ячейки, payload = умершие.
//   kHistoryEventMigration: a = фракция-получатель, b = фракция-источник,
//       site = индекс ячейки назначения, payload = число переселенцев.
//
// Годы всех событий лежат в [0, years); site — индекс ячейки WorldMap::cells
// либо 0.
// ---------------------------------------------------------------------------

#include <cstdint>
#include <vector>

#include "contracts/worldgen.hpp"

namespace nd {

// Стабильные id типов событий. 0 зарезервирован под «нет события».
inline constexpr std::uint16_t kHistoryEventSettlementFounded = 1;
inline constexpr std::uint16_t kHistoryEventWarStart = 2;
inline constexpr std::uint16_t kHistoryEventWarEnd = 3;
inline constexpr std::uint16_t kHistoryEventPlague = 4;
inline constexpr std::uint16_t kHistoryEventMigration = 5;

// Бит WorldCell::site_flags «здесь поселение» (совпадает с битом 0,
// документированным в contracts/worldgen.hpp как settlements/roads/ruins).
inline constexpr std::uint32_t kHistoryCellFlagSettlement = 1u << 0;

inline constexpr std::uint32_t kDefaultHistoryYears = 30;
inline constexpr std::uint32_t kMinHistoryYears = 1;
inline constexpr std::uint32_t kMaxHistoryYears = 2000;
inline constexpr std::uint32_t kDefaultHistoryFactions = 7;
inline constexpr std::uint32_t kMaxHistoryFactions = 32;
inline constexpr std::uint32_t kMaxHistorySettlements = 128;

// Параметры генерации истории. 0 в settlement_target — авто по площади карты.
struct HistoryConfig {
  std::uint64_t seed = 0;
  std::uint32_t years = kDefaultHistoryYears;
  std::uint32_t faction_count = kDefaultHistoryFactions;
  std::uint32_t settlement_target = 0;
};

// Фракция истории. seat — индекс ячейки WorldMap::cells (место фракции).
struct HistoryFaction {
  FactionId id = 0; // 1..N, 0 = «нет»
  std::uint32_t seat = 0;
  std::uint32_t settlements = 0;
  std::uint64_t population = 0;
};

// Поселение. site — индекс ячейки WorldMap::cells.
struct HistorySettlement {
  std::uint32_t site = 0;
  FactionId owner = 0;
  std::uint32_t founded_year = 0;
  std::uint64_t population = 0;
};

// Согласованная статистика: counts выводятся из events, размеры — из
// factions/settlements, final_population — сумма населения фракций.
struct HistoryStats {
  std::uint32_t total_events = 0;
  std::uint32_t settlements_founded = 0;
  std::uint32_t wars_started = 0;
  std::uint32_t wars_ended = 0;
  std::uint32_t plagues = 0;
  std::uint32_t migrations = 0;
  std::uint32_t factions = 0;
  std::uint32_t settlements = 0;
  std::uint64_t final_population = 0;
};

// Результат генерации. events отсортированы по (year, kind, site, a, b,
// payload).
struct HistoryResult {
  std::vector<HistoryEvent> events;
  std::vector<HistoryFaction> factions;
  std::vector<HistorySettlement> settlements;
  HistoryStats stats;

  // Запросы по году и по сайту (возвращают копии в порядке events).
  // events_at_site(0) не возвращает войны: у них site = 0 — sentinel
  // «нет конкретного места».
  [[nodiscard]] std::vector<HistoryEvent> events_in_year(std::uint32_t year) const;
  [[nodiscard]] std::vector<HistoryEvent> events_at_site(std::uint32_t site) const;
};

// Детерминированный генератор истории-lite. Класс без состояния между
// вызовами: generate() можно звать сколько угодно раз.
class HistoryGenerator {
public:
  explicit HistoryGenerator(HistoryConfig config = {});

  [[nodiscard]] const HistoryConfig& config() const noexcept {
    return config_;
  }

  // Пишет faction-id и флаг поселения в `map` и возвращает историю.
  // Предусловие: map.width/height > 0 и cells непуст.
  [[nodiscard]] HistoryResult generate(WorldMap& map) const;

private:
  HistoryConfig config_;
};

// Пересчитывает счётчики событий из массива (для проверок согласованности).
[[nodiscard]] HistoryStats tally_history_events(const std::vector<HistoryEvent>& events);

// Имя типа события для отладки/отчётов. Неизвестное -> "unknown".
[[nodiscard]] const char* history_event_kind_name(std::uint16_t kind) noexcept;

} // namespace nd
