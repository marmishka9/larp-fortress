#pragma once

// ---------------------------------------------------------------------------
// src/worldgen/history/history.hpp — история-lite (M8-HIST-01,
// расширена в M8-HISTORY-03: имена, династии, детали войн).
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
//   4. M8-HISTORY-03: каждой фракции/поселению даёт процедурное имя (общий
//      набор имён уникален в рамках одной истории), заводит по династии на
//      фракцию с поселением (seat — самое раннее поселение фракции) и детали
//      каждой войны (причина/итог, HistoryWar). Имена и детали используют
//      ОТДЕЛЬНЫЕ seed-потоки: события kind 1..5 побайтно не меняются.
//   5. сортирует события по году (затем kind/site/a/b/payload) и считает
//      согласованную статистику.
//
// Семантика HistoryEvent по kind (числа стабильны, только дописывать):
//   kHistoryEventSettlementFounded (1): a = фракция-владелец, b = 0,
//       site = индекс ячейки поселения, payload = население при основании.
//   kHistoryEventWarStart (2): a = агрессор, b = защитник, site = 0,
//       payload = число поселений агрессора, основанных к году начала войны
//       (founded_year <= year).
//   kHistoryEventWarEnd (3): a = агрессор, b = защитник, site = 0,
//       payload = длительность войны в годах (>= 1).
//   kHistoryEventPlague (4): a = фракция пострадавшего поселения, b = 0,
//       site = индекс ячейки, payload = умершие.
//   kHistoryEventMigration (5): a = фракция-получатель, b = фракция-источник,
//       site = индекс ячейки назначения, payload = число переселенцев.
//   kHistoryEventDynastyFounded (6): a = фракция, b = 0, site = сайт
//       поселения-престола, payload = id династии (HistoryDynasty::id, 1..N).
//   kHistoryEventWarCause (7): a = агрессор, b = защитник, site = 0,
//       payload = причина войны (WarCause) в год начала.
//   kHistoryEventWarOutcome (8): a = агрессор, b = защитник, site = 0,
//       payload = итог войны (WarOutcome) в год окончания.
//
// Годы всех событий лежат в [0, years); site — индекс ячейки WorldMap::cells
// либо 0. `HistoryResult::faction_names`/`settlement_names` параллельны
// factions/settlements; dynasty_of()/faction_name()/settlement_name() дают
// безопасный доступ без индексов.
// ---------------------------------------------------------------------------

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "contracts/worldgen.hpp"

namespace nd {

// Стабильные id типов событий. 0 зарезервирован под «нет события».
// 1..5 — M8-HIST-01, не переименовывать и не менять payload. 6..8 —
// M8-HISTORY-03, добавлены в конец (см. семантику в шапке файла).
inline constexpr std::uint16_t kHistoryEventSettlementFounded = 1;
inline constexpr std::uint16_t kHistoryEventWarStart = 2;
inline constexpr std::uint16_t kHistoryEventWarEnd = 3;
inline constexpr std::uint16_t kHistoryEventPlague = 4;
inline constexpr std::uint16_t kHistoryEventMigration = 5;
inline constexpr std::uint16_t kHistoryEventDynastyFounded = 6;
inline constexpr std::uint16_t kHistoryEventWarCause = 7;
inline constexpr std::uint16_t kHistoryEventWarOutcome = 8;

// Причина войны. Значения входят в payload события kHistoryEventWarCause:
// стабильны, только дописывать перед Count.
enum class WarCause : std::uint8_t {
  Border = 0,     // спор о границах
  Trade = 1,      // торговый конфликт/пошлины
  Succession = 2, // спор о наследовании
  Faith = 3,      // религиозный конфликт
  Resources = 4,  // ресурсы/руды/вода
  Revenge = 5,    // кровная месть
  Count = 6,
};

// Итог войны. Входит в payload события kHistoryEventWarOutcome:
// стабильны, только дописывать перед Count.
enum class WarOutcome : std::uint8_t {
  AttackerVictory = 0, // агрессор добился цели
  DefenderVictory = 1, // защитник отстоял
  Stalemate = 2,       // истощение без результата
  Ceasefire = 3,       // перемирие без победителя
  Count = 4,
};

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

// Поселение. site — индекс ячейки WorldMap::cells. Имя лежит в
// HistoryResult::settlement_names (параллельный вектор), чтобы не ломать
// aggregate-инициализацию структуры в других зонах.
struct HistorySettlement {
  std::uint32_t site = 0;
  FactionId owner = 0;
  std::uint32_t founded_year = 0;
  std::uint64_t population = 0;
};

// Династия фракции, привязанная к поселению-престолу (M8-HISTORY-03).
// Значение end_year == 0 означает «правит на конец хроники».
struct HistoryDynasty {
  std::uint32_t id = 0; // 1..N, 0 = «нет»
  std::string name;
  FactionId faction = 0;
  std::uint32_t seat_site = 0; // site из HistoryResult::settlements
  std::uint32_t founded_year = 0;
  std::uint32_t end_year = 0; // 0 = династия ещё у власти
};

// Детали войны (M8-HISTORY-03). Пара событий WarStart/WarEnd остаётся
// совместимой; причина/итог дополнительно пишутся событиями WarCause/
// WarOutcome, а здесь лежат разобранными.
struct HistoryWar {
  FactionId attacker = 0;
  FactionId defender = 0;
  std::uint32_t start_year = 0;
  std::uint32_t end_year = 0;
  WarCause cause = WarCause::Border;
  WarOutcome outcome = WarOutcome::Stalemate;
  std::uint32_t attacker_settlements = 0; // == payload WarStart
  std::uint32_t duration_years = 0;       // == payload WarEnd (>= 1)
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
  // M8-HISTORY-03 (добавлено в конец).
  std::uint32_t dynasties_founded = 0;
  std::uint32_t war_causes = 0;
  std::uint32_t war_outcomes = 0;
};

// Результат генерации. events отсортированы по (year, kind, site, a, b,
// payload).
struct HistoryResult {
  std::vector<HistoryEvent> events;
  std::vector<HistoryFaction> factions;
  std::vector<HistorySettlement> settlements;
  HistoryStats stats;
  // M8-HISTORY-03: имена параллельны factions/settlements (индекс в индекс).
  // Все имена уникальны в рамках одной истории. dynasties — по фракциям с
  // поселениями; wars — по (start_year, attacker, defender).
  std::vector<std::string> faction_names;
  std::vector<std::string> settlement_names;
  std::vector<HistoryDynasty> dynasties;
  std::vector<HistoryWar> wars;

  // Запросы по году и по сайту (возвращают копии в порядке events).
  // events_at_site(0) не возвращает войны: у них site = 0 — sentinel
  // «нет конкретного места» (kind 2, 3, 7, 8 исключены).
  [[nodiscard]] std::vector<HistoryEvent> events_in_year(std::uint32_t year) const;
  [[nodiscard]] std::vector<HistoryEvent> events_at_site(std::uint32_t site) const;

  // Безопасный доступ к именам/династии по id/сайту; пустая строка/`nullptr`,
  // если записи нет. Не бросает.
  [[nodiscard]] std::string_view faction_name(FactionId id) const;
  [[nodiscard]] std::string_view settlement_name(std::uint32_t site) const;
  [[nodiscard]] const HistoryDynasty* dynasty_of(FactionId id) const;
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

// Имена причины/итога войны для отладки/отчётов. Неизвестное -> "unknown".
[[nodiscard]] const char* war_cause_name(WarCause cause) noexcept;
[[nodiscard]] const char* war_outcome_name(WarOutcome outcome) noexcept;

} // namespace nd
