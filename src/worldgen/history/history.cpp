#include "history.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace nd {
namespace {

constexpr std::uint64_t kGoldenRatio64 = 0x9E3779B97F4A7C15ull;

std::uint64_t mix64(std::uint64_t value) {
  value = (value ^ (value >> 30u)) * 0xBF58476D1CE4E5B9ull;
  value = (value ^ (value >> 27u)) * 0x94D049BB133111EBull;
  return value ^ (value >> 31u);
}

std::uint64_t derive_seed(std::uint64_t seed, std::uint64_t salt) {
  return mix64(seed ^ (salt * 0xD1B54A32D192ED03ull));
}

// Небольшой splitmix64: без внешних зависимостей, состояние только в объекте.
struct SplitMix64 {
  std::uint64_t state = 0;

  explicit SplitMix64(std::uint64_t seed) : state(seed) {}

  std::uint64_t next_u64() {
    state += kGoldenRatio64;
    return mix64(state);
  }

  // [0, bound); bound == 0 -> 0.
  std::uint32_t below(std::uint32_t bound) {
    if (bound == 0u) {
      return 0u;
    }
    return static_cast<std::uint32_t>(next_u64() % static_cast<std::uint64_t>(bound));
  }
};

// --- процедурные имена (M8-HISTORY-03) -------------------------------------
// Слоги/слова — генератор, а не контент: имя зависит только от seed-потока.
// Общий used-набор гарантирует уникальность фракций, поселений и династий в
// рамках одной истории; числовой суффикс — детерминированный fallback.

constexpr const char* kNameFirst[] = {
    "Kae", "Tor", "Vel", "Mor", "Sel", "Dra", "Ith", "Nyx", "Rae", "Vol", "Ser",  "Ash",
    "Bel", "Cor", "Dun", "Fen", "Gal", "Hor", "Isk", "Jor", "Kel", "Lyr", "Mael", "Orin",
};

constexpr const char* kNameMiddle[] = {
    "dra",  "ven",  "mor", "thal", "ric", "wyn", "nar",  "sael",
    "grim", "loth", "var", "ken",  "mir", "dus", "thel", "rian",
};

constexpr const char* kNameLast[] = {
    "Vorn", "Thal", "Dun",  "Mire",  "Karr", "Sael", "Rook", "Vale", "Grim",
    "Ash",  "Nyx",  "Holt", "Brand", "Cor",  "Fen",  "Wren", "Sten", "Orl",
};

constexpr const char* kSettlementNoun[] = {
    "Hold",  "Reach", "Deep",   "Gate",     "Haven", "Keep",  "Ford", "Rest",
    "Watch", "Spire", "Hollow", "Crossing", "Falls", "Cairn", "Moor", "Bastion",
};

constexpr const char* kDynastyTitle[] = {
    "Dynasty",
    "Line",
    "House",
};

enum class NameKind : std::uint8_t { Faction, Settlement, Dynasty };

template <typename T, std::size_t N> constexpr std::uint32_t table_size(const T (&)[N]) {
  return static_cast<std::uint32_t>(N);
}

bool name_used(const std::vector<std::string>& used, const std::string& name) {
  return std::find(used.begin(), used.end(), name) != used.end();
}

std::string make_unique_name(SplitMix64& rng, std::vector<std::string>& used, NameKind kind) {
  std::string base;
  switch (kind) {
  case NameKind::Faction:
    base += kNameFirst[rng.below(table_size(kNameFirst))];
    base += kNameMiddle[rng.below(table_size(kNameMiddle))];
    base += ' ';
    base += kNameLast[rng.below(table_size(kNameLast))];
    break;
  case NameKind::Settlement:
    base += kNameLast[rng.below(table_size(kNameLast))];
    base += ' ';
    base += kSettlementNoun[rng.below(table_size(kSettlementNoun))];
    break;
  case NameKind::Dynasty:
    base += kNameLast[rng.below(table_size(kNameLast))];
    base += ' ';
    base += kDynastyTitle[rng.below(table_size(kDynastyTitle))];
    break;
  }

  std::string name = base;
  std::uint32_t suffix = 1u;
  while (name_used(used, name)) {
    ++suffix;
    name = base;
    name += ' ';
    name += std::to_string(suffix);
  }
  used.push_back(name);
  return name;
}

std::int32_t cell_x(std::uint32_t cell, std::int32_t width) {
  return static_cast<std::int32_t>(cell % static_cast<std::uint32_t>(width));
}

std::int32_t cell_y(std::uint32_t cell, std::int32_t width) {
  return static_cast<std::int32_t>(cell / static_cast<std::uint32_t>(width));
}

bool is_ocean(const WorldCell& cell) {
  // Контракт не фиксирует числа биомов; 0 — «океан» по конвенции worldgen.
  // Море также всегда elevation_m == 0, это основной признак.
  return cell.elevation_m == 0u || cell.biome == 0u;
}

// Детерминированная пригодность клетки под поселение. Зависит только от полей
// WorldCell (elevation/moisture/temperature) и seed-derived tie-бонуса.
std::uint32_t settlement_score(const WorldCell& cell, std::uint32_t tie) {
  std::int32_t score = static_cast<std::int32_t>(cell.moisture) / 2;

  const std::int32_t elevation = static_cast<std::int32_t>(cell.elevation_m);
  if (elevation >= 20 && elevation <= 700) {
    score += 220;
  } else if (elevation <= 1200) {
    score += 120;
  } else if (elevation <= 1800) {
    score -= 40;
  } else {
    score -= 200;
  }

  const std::int32_t temperature = static_cast<std::int32_t>(cell.temperature_dk);
  if (temperature >= 2800 && temperature <= 3060) {
    score += 180;
  } else if (temperature < 2600 || temperature > 3150) {
    score -= 220;
  }

  score += static_cast<std::int32_t>((tie >> 20u) & 0x3Fu);
  return score > 0 ? static_cast<std::uint32_t>(score) : 0u;
}

HistoryEvent make_event(std::uint32_t year, std::uint16_t kind, FactionId a, FactionId b,
                        std::uint32_t site, std::uint32_t payload) {
  HistoryEvent event;
  event.year = year;
  event.kind = kind;
  event.a = a;
  event.b = b;
  event.site = site;
  event.payload = payload;
  return event;
}

bool events_before(const HistoryEvent& a, const HistoryEvent& b) {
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

bool wars_before(const HistoryWar& a, const HistoryWar& b) {
  if (a.start_year != b.start_year) {
    return a.start_year < b.start_year;
  }
  if (a.attacker != b.attacker) {
    return a.attacker < b.attacker;
  }
  if (a.defender != b.defender) {
    return a.defender < b.defender;
  }
  return a.end_year < b.end_year;
}

} // namespace

HistoryGenerator::HistoryGenerator(HistoryConfig config) : config_(config) {
  if (config_.years < kMinHistoryYears) {
    config_.years = kMinHistoryYears;
  }
  if (config_.years > kMaxHistoryYears) {
    config_.years = kMaxHistoryYears;
  }
  if (config_.faction_count > kMaxHistoryFactions) {
    config_.faction_count = kMaxHistoryFactions;
  }
}

HistoryResult HistoryGenerator::generate(WorldMap& map) const {
  HistoryResult result;
  const std::int32_t width = map.width;
  const std::int32_t height = map.height;
  if (width <= 0 || height <= 0 || map.cells.empty()) {
    return result;
  }

  const std::size_t cell_count = map.cells.size();
  const std::uint64_t seed = config_.seed;
  const std::uint32_t years = config_.years;

  // Идемпотентность: снимаем ТОЛЬКО свой settlement-бит, прочие биты не трогаем.
  // Делаем до любых выходов, чтобы карта без суши тоже очищалась.
  for (WorldCell& cell : map.cells) {
    cell.site_flags &= ~kHistoryCellFlagSettlement;
  }

  // --- земля -------------------------------------------------------------
  std::vector<std::uint32_t> land;
  land.reserve(cell_count);
  for (std::size_t index = 0; index < cell_count; ++index) {
    if (!is_ocean(map.cells[index])) {
      land.push_back(static_cast<std::uint32_t>(index));
    }
  }

  if (land.empty()) {
    return result;
  }

  // Раздельные потоки: выбор мест фракций не должен сдвигать последовательность
  // событий. Иначе повторный generate по уже размеченной карте (режим
  // переиспользования фракций) дал бы другой массив событий.
  SplitMix64 seat_rng(derive_seed(seed, 0x4A15C0DEull));
  SplitMix64 event_rng(derive_seed(seed, 0xE7E17000ull));
  // Отдельные потоки M8-HISTORY-03: имена и детали войн не сдвигают
  // последовательность kind 1..5 (совместимость старых событий).
  SplitMix64 name_rng(derive_seed(seed, 0x4E414D45ull));
  SplitMix64 war_rng(derive_seed(seed, 0x57415244ull));
  std::vector<std::string> used_names;

  // --- фракции: переиспользуем существующие id или генерируем новые -------
  bool reuse_factions = false;
  for (const WorldCell& cell : map.cells) {
    if (cell.faction != 0) {
      reuse_factions = true;
      break;
    }
  }

  std::vector<FactionId> faction_ids;
  std::vector<std::uint32_t> seats;

  if (reuse_factions) {
    // Уникальные id по возрастанию; seat — первая клетка с этим id (row-major,
    // детерминированно). faction-id входной карты не меняются.
    std::vector<std::int32_t> first_cell(65536, -1);
    for (std::size_t index = 0; index < cell_count; ++index) {
      const FactionId id = map.cells[index].faction;
      if (id != 0 && first_cell[id] < 0) {
        first_cell[id] = static_cast<std::int32_t>(index);
      }
    }
    for (std::uint32_t id = 1; id < 65536u; ++id) {
      if (first_cell[id] >= 0) {
        faction_ids.push_back(static_cast<FactionId>(id));
        seats.push_back(static_cast<std::uint32_t>(first_cell[id]));
      }
    }
  } else {
    std::uint32_t faction_count = config_.faction_count;
    if (faction_count < 1u) {
      faction_count = 1u;
    }
    if (faction_count > static_cast<std::uint32_t>(land.size())) {
      faction_count = static_cast<std::uint32_t>(land.size());
    }

    // --- места фракций ---------------------------------------------------
    const std::int32_t min_separation = std::max<std::int32_t>(2, std::min(width, height) / 8);
    seats.reserve(faction_count);
    for (std::uint32_t faction = 1; faction <= faction_count; ++faction) {
      bool placed = false;
      std::uint32_t chosen = 0;
      for (std::int32_t attempt = 0; attempt < 20000 && !placed; ++attempt) {
        const std::uint32_t candidate =
            land[seat_rng.below(static_cast<std::uint32_t>(land.size()))];
        const std::int32_t cx = cell_x(candidate, width);
        const std::int32_t cy = cell_y(candidate, width);
        bool far_enough = true;
        for (const std::uint32_t seat : seats) {
          const std::int64_t dx = static_cast<std::int64_t>(cx) - cell_x(seat, width);
          const std::int64_t dy = static_cast<std::int64_t>(cy) - cell_y(seat, width);
          if (dx * dx + dy * dy < static_cast<std::int64_t>(min_separation) * min_separation) {
            far_enough = false;
            break;
          }
        }
        if (far_enough) {
          chosen = candidate;
          placed = true;
        }
      }
      if (!placed) {
        chosen = land[(faction - 1u) % static_cast<std::uint32_t>(land.size())];
      }
      seats.push_back(chosen);
      faction_ids.push_back(static_cast<FactionId>(faction));
    }

    // --- владение клетками по ближайшему месту ---------------------------
    std::vector<std::int32_t> seat_x(faction_count);
    std::vector<std::int32_t> seat_y(faction_count);
    for (std::uint32_t index = 0; index < faction_count; ++index) {
      seat_x[index] = cell_x(seats[index], width);
      seat_y[index] = cell_y(seats[index], width);
    }
    for (std::size_t index = 0; index < cell_count; ++index) {
      WorldCell& cell = map.cells[index];
      if (is_ocean(cell)) {
        cell.faction = 0;
        continue;
      }
      const std::int32_t x = static_cast<std::int32_t>(index % static_cast<std::size_t>(width));
      const std::int32_t y = static_cast<std::int32_t>(index / static_cast<std::size_t>(width));
      std::int64_t best_distance = std::numeric_limits<std::int64_t>::max();
      FactionId best_faction = faction_ids.front();
      for (std::uint32_t faction = 0; faction < faction_count; ++faction) {
        const std::int64_t dx = static_cast<std::int64_t>(x) - seat_x[faction];
        const std::int64_t dy = static_cast<std::int64_t>(y) - seat_y[faction];
        const std::int64_t distance = dx * dx + dy * dy;
        if (distance < best_distance) {
          best_distance = distance;
          best_faction = faction_ids[faction];
        }
      }
      cell.faction = best_faction;
    }
  }

  const std::uint32_t faction_count = static_cast<std::uint32_t>(faction_ids.size());
  result.factions.resize(faction_count);
  result.faction_names.resize(faction_count);
  std::vector<std::int32_t> id_to_index(65536, -1);
  for (std::uint32_t index = 0; index < faction_count; ++index) {
    HistoryFaction& faction = result.factions[index];
    faction.id = faction_ids[index];
    faction.seat = seats[index];
    id_to_index[faction.id] = static_cast<std::int32_t>(index);
    result.faction_names[index] = make_unique_name(name_rng, used_names, NameKind::Faction);
  }

  // --- поселения: лучшая клетка региона + минимальная дистанция ----------
  std::uint32_t target = config_.settlement_target;
  if (target == 0u) {
    target = static_cast<std::uint32_t>(cell_count / 8000u);
    if (target < 4u) {
      target = 4u;
    }
  }
  if (target > kMaxHistorySettlements) {
    target = kMaxHistorySettlements;
  }
  if (target > static_cast<std::uint32_t>(land.size())) {
    target = static_cast<std::uint32_t>(land.size());
  }

  struct Candidate {
    std::uint32_t cell = 0;
    std::uint32_t score = 0;
  };

  const double area = static_cast<double>(width) * static_cast<double>(height);
  std::int32_t region_size =
      static_cast<std::int32_t>(std::ceil(std::sqrt(area / static_cast<double>(target))));
  if (region_size < 2) {
    region_size = 2;
  }
  const std::int32_t region_cols = (width + region_size - 1) / region_size;
  const std::int32_t region_rows = (height + region_size - 1) / region_size;
  const std::size_t region_count =
      static_cast<std::size_t>(region_cols) * static_cast<std::size_t>(region_rows);

  std::vector<Candidate> regional(region_count);
  std::vector<std::uint8_t> regional_set(region_count, 0u);

  for (std::size_t index = 0; index < cell_count; ++index) {
    const WorldCell& cell = map.cells[index];
    if (is_ocean(cell)) {
      continue;
    }
    const std::uint32_t cell_index_value = static_cast<std::uint32_t>(index);
    const std::uint32_t tie = static_cast<std::uint32_t>(
        mix64(seed ^ (static_cast<std::uint64_t>(cell_index_value) * kGoldenRatio64)) >> 32u);
    const std::uint32_t score = settlement_score(cell, tie);
    const std::int32_t x = cell_x(cell_index_value, width);
    const std::int32_t y = cell_y(cell_index_value, width);
    const std::size_t region =
        static_cast<std::size_t>(y / region_size) * static_cast<std::size_t>(region_cols) +
        static_cast<std::size_t>(x / region_size);
    if (region >= region_count) {
      continue;
    }
    if (regional_set[region] == 0u || score > regional[region].score ||
        (score == regional[region].score && cell_index_value < regional[region].cell)) {
      regional[region] = Candidate{cell_index_value, score};
      regional_set[region] = 1u;
    }
  }

  std::vector<Candidate> candidates;
  candidates.reserve(region_count);
  for (std::size_t region = 0; region < region_count; ++region) {
    if (regional_set[region] != 0u) {
      candidates.push_back(regional[region]);
    }
  }
  std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
    if (a.score != b.score) {
      return a.score > b.score;
    }
    return a.cell < b.cell;
  });

  const std::int32_t min_distance =
      std::max<std::int32_t>(2, static_cast<std::int32_t>(static_cast<double>(region_size) * 0.7));
  const std::int32_t grid_dim = (width + min_distance - 1) / min_distance;
  std::vector<std::vector<std::uint32_t>> buckets(static_cast<std::size_t>(grid_dim) *
                                                  static_cast<std::size_t>(grid_dim));
  std::vector<std::uint32_t> accepted;
  accepted.reserve(target);
  const std::int64_t min_distance_sq = static_cast<std::int64_t>(min_distance) * min_distance;

  for (const Candidate& candidate : candidates) {
    if (accepted.size() >= target) {
      break;
    }
    const std::int32_t x = cell_x(candidate.cell, width);
    const std::int32_t y = cell_y(candidate.cell, width);
    const std::int32_t grid_x = x / min_distance;
    const std::int32_t grid_y = y / min_distance;

    bool too_close = false;
    for (std::int32_t offset_y = -1; offset_y <= 1 && !too_close; ++offset_y) {
      const std::int32_t bucket_y = grid_y + offset_y;
      if (bucket_y < 0 || bucket_y >= grid_dim) {
        continue;
      }
      for (std::int32_t offset_x = -1; offset_x <= 1; ++offset_x) {
        const std::int32_t bucket_x = grid_x + offset_x;
        if (bucket_x < 0 || bucket_x >= grid_dim) {
          continue;
        }
        const std::size_t bucket =
            static_cast<std::size_t>(bucket_y) * static_cast<std::size_t>(grid_dim) +
            static_cast<std::size_t>(bucket_x);
        for (const std::uint32_t other : buckets[bucket]) {
          const std::int64_t dx = static_cast<std::int64_t>(x) - cell_x(other, width);
          const std::int64_t dy = static_cast<std::int64_t>(y) - cell_y(other, width);
          if (dx * dx + dy * dy < min_distance_sq) {
            too_close = true;
            break;
          }
        }
        if (too_close) {
          break;
        }
      }
    }
    if (too_close) {
      continue;
    }

    accepted.push_back(candidate.cell);
    const std::size_t bucket =
        static_cast<std::size_t>(grid_y) * static_cast<std::size_t>(grid_dim) +
        static_cast<std::size_t>(grid_x);
    buckets[bucket].push_back(candidate.cell);
  }

  if (accepted.empty() && !candidates.empty()) {
    accepted.push_back(candidates.front().cell);
  }
  std::sort(accepted.begin(), accepted.end());

  // --- поселения: население и год основания ------------------------------
  const std::uint32_t settlement_count = static_cast<std::uint32_t>(accepted.size());
  result.settlements.resize(settlement_count);
  result.settlement_names.resize(settlement_count);
  const std::uint32_t initial_count = std::max<std::uint32_t>(1u, settlement_count / 3u);
  for (std::uint32_t index = 0; index < settlement_count; ++index) {
    const std::uint32_t cell_index_value = accepted[index];
    WorldCell& cell = map.cells[cell_index_value];
    cell.site_flags |= kHistoryCellFlagSettlement;

    HistorySettlement& settlement = result.settlements[index];
    settlement.site = cell_index_value;
    settlement.owner = cell.faction;
    std::uint64_t population = 40u + static_cast<std::uint64_t>(cell.moisture) / 5u;
    population += static_cast<std::uint64_t>(event_rng.below(120u));
    settlement.population = population;
    settlement.founded_year = index < initial_count ? 0u : event_rng.below(years);
    result.settlement_names[index] = make_unique_name(name_rng, used_names, NameKind::Settlement);
  }

  // Основание поселений: события. Учёт населения/поселений по фракциям — в
  // конце, через id_to_index (id фракций не обязаны быть 1..N).
  for (const HistorySettlement& settlement : result.settlements) {
    const std::uint32_t payload = static_cast<std::uint32_t>(
        std::min<std::uint64_t>(settlement.population, std::numeric_limits<std::uint32_t>::max()));
    result.events.push_back(make_event(settlement.founded_year, kHistoryEventSettlementFounded,
                                       settlement.owner, 0, settlement.site, payload));
  }

  // --- династии: по одной на фракцию с поселением ------------------------
  // Престол — самое раннее поселение фракции (founded_year, затем site).
  // Событие kHistoryEventDynastyFounded связывает династию с поселением.
  for (const HistoryFaction& faction : result.factions) {
    const HistorySettlement* seat = nullptr;
    for (const HistorySettlement& settlement : result.settlements) {
      if (settlement.owner != faction.id) {
        continue;
      }
      if (seat == nullptr || settlement.founded_year < seat->founded_year ||
          (settlement.founded_year == seat->founded_year && settlement.site < seat->site)) {
        seat = &settlement;
      }
    }
    if (seat == nullptr) {
      continue;
    }
    HistoryDynasty dynasty;
    dynasty.id = static_cast<std::uint32_t>(result.dynasties.size()) + 1u;
    dynasty.name = make_unique_name(name_rng, used_names, NameKind::Dynasty);
    dynasty.faction = faction.id;
    dynasty.seat_site = seat->site;
    dynasty.founded_year = seat->founded_year;
    result.events.push_back(make_event(dynasty.founded_year, kHistoryEventDynastyFounded,
                                       dynasty.faction, 0, dynasty.seat_site, dynasty.id));
    result.dynasties.push_back(std::move(dynasty));
  }

  // --- инциденты: эпидемии/миграции/войны --------------------------------
  const auto apply_plague = [&result](std::uint32_t year, std::uint32_t settlement_index) {
    HistorySettlement& settlement = result.settlements[settlement_index];
    std::uint64_t deaths = settlement.population / 4u;
    if (deaths == 0u && settlement.population > 0u) {
      deaths = 1u;
    }
    settlement.population -= deaths;
    result.events.push_back(make_event(year, kHistoryEventPlague, settlement.owner, 0,
                                       settlement.site, static_cast<std::uint32_t>(deaths)));
  };

  const auto apply_migration = [&result](std::uint32_t year, std::uint32_t from_index,
                                         std::uint32_t to_index) {
    HistorySettlement& from = result.settlements[from_index];
    HistorySettlement& to = result.settlements[to_index];
    std::uint64_t movers = from.population / 10u;
    if (movers == 0u && from.population > 0u) {
      movers = 1u;
    }
    if (movers > from.population) {
      movers = from.population;
    }
    from.population -= movers;
    to.population += movers;
    result.events.push_back(make_event(year, kHistoryEventMigration, to.owner, from.owner, to.site,
                                       static_cast<std::uint32_t>(movers)));
  };

  const auto apply_war = [&result, &event_rng, &war_rng,
                          years](std::uint32_t start_year, FactionId attacker, FactionId defender) {
    if (start_year + 1u >= years) {
      return;
    }
    std::uint32_t duration = 1u + event_rng.below(3u); // 1..3 года
    std::uint32_t end_year = start_year + duration;
    if (end_year >= years) {
      end_year = years - 1u;
    }
    if (end_year <= start_year) {
      return;
    }
    // Число поселений сторон, основанных к году начала войны (<= года).
    std::uint32_t attacker_settlements = 0u;
    std::uint32_t defender_settlements = 0u;
    for (const HistorySettlement& settlement : result.settlements) {
      if (settlement.founded_year > start_year) {
        continue;
      }
      if (settlement.owner == attacker) {
        ++attacker_settlements;
      } else if (settlement.owner == defender) {
        ++defender_settlements;
      }
    }

    // Детали (отдельный поток war_rng): причина и итог. Старые события
    // WarStart/WarEnd сохраняют прежний payload.
    const WarCause cause =
        static_cast<WarCause>(war_rng.below(static_cast<std::uint32_t>(WarCause::Count)));
    const std::uint32_t attacker_power = attacker_settlements * 10u + war_rng.below(25u);
    const std::uint32_t defender_power = defender_settlements * 12u + war_rng.below(25u) + 4u;
    WarOutcome outcome = WarOutcome::Stalemate;
    if (attacker_power > defender_power + 8u) {
      outcome = WarOutcome::AttackerVictory;
    } else if (defender_power > attacker_power + 8u) {
      outcome = WarOutcome::DefenderVictory;
    } else if (war_rng.below(2u) == 0u) {
      outcome = WarOutcome::Ceasefire;
    }

    result.events.push_back(
        make_event(start_year, kHistoryEventWarStart, attacker, defender, 0, attacker_settlements));
    result.events.push_back(make_event(start_year, kHistoryEventWarCause, attacker, defender, 0,
                                       static_cast<std::uint32_t>(cause)));
    result.events.push_back(
        make_event(end_year, kHistoryEventWarEnd, attacker, defender, 0, end_year - start_year));
    result.events.push_back(make_event(end_year, kHistoryEventWarOutcome, attacker, defender, 0,
                                       static_cast<std::uint32_t>(outcome)));

    HistoryWar war;
    war.attacker = attacker;
    war.defender = defender;
    war.start_year = start_year;
    war.end_year = end_year;
    war.cause = cause;
    war.outcome = outcome;
    war.attacker_settlements = attacker_settlements;
    war.duration_years = end_year - start_year;
    result.wars.push_back(war);
  };

  // Гарантированное ядро: по одному событию каждого типа (параметры из seed,
  // годы детерминированы). Это не сценарий, а нижняя граница покрытия.
  if (faction_count >= 2u && years >= 4u) {
    const std::uint32_t attacker_index = event_rng.below(faction_count);
    std::uint32_t defender_index = event_rng.below(faction_count - 1u);
    if (defender_index >= attacker_index) {
      defender_index += 1u;
    }
    apply_war(1u, result.factions[attacker_index].id, result.factions[defender_index].id);
  }
  if (settlement_count >= 1u) {
    const std::uint32_t plague_year =
        std::min<std::uint32_t>(years - 1u, std::max<std::uint32_t>(1u, years / 2u));
    apply_plague(plague_year, event_rng.below(settlement_count));
  }
  if (settlement_count >= 2u) {
    const std::uint32_t migration_year =
        std::min<std::uint32_t>(years - 1u, std::max<std::uint32_t>(2u, (2u * years) / 3u));
    const std::uint32_t from = event_rng.below(settlement_count);
    std::uint32_t to = event_rng.below(settlement_count - 1u);
    if (to >= from) {
      to += 1u;
    }
    apply_migration(migration_year, from, to);
  }

  // Дополнительные инциденты: обогащают хронологию, но не нужны для покрытия.
  const std::uint32_t extra_rolls = settlement_count;
  for (std::uint32_t roll_index = 0; roll_index < extra_rolls; ++roll_index) {
    const std::uint32_t roll = event_rng.below(100u);
    if (settlement_count >= 1u && roll < 25u) {
      apply_plague(event_rng.below(years), event_rng.below(settlement_count));
    } else if (settlement_count >= 2u && roll < 50u) {
      const std::uint32_t from = event_rng.below(settlement_count);
      std::uint32_t to = event_rng.below(settlement_count - 1u);
      if (to >= from) {
        to += 1u;
      }
      apply_migration(event_rng.below(years), from, to);
    } else if (faction_count >= 2u && roll < 65u) {
      const std::uint32_t attacker_index = event_rng.below(faction_count);
      std::uint32_t defender_index = event_rng.below(faction_count - 1u);
      if (defender_index >= attacker_index) {
        defender_index += 1u;
      }
      apply_war(event_rng.below(years), result.factions[attacker_index].id,
                result.factions[defender_index].id);
    }
  }

  // --- сортировка и согласованная статистика -----------------------------
  std::sort(result.events.begin(), result.events.end(), events_before);
  std::sort(result.wars.begin(), result.wars.end(), wars_before);

  for (HistoryFaction& faction : result.factions) {
    faction.population = 0u;
    faction.settlements = 0u;
  }
  std::uint64_t total_population = 0;
  for (const HistorySettlement& settlement : result.settlements) {
    if (settlement.owner != 0) {
      const std::int32_t faction_index = id_to_index[settlement.owner];
      if (faction_index >= 0) {
        HistoryFaction& faction = result.factions[static_cast<std::size_t>(faction_index)];
        faction.population += settlement.population;
        faction.settlements += 1u;
      }
    }
  }
  for (const HistoryFaction& faction : result.factions) {
    total_population += faction.population;
  }

  result.stats = tally_history_events(result.events);
  result.stats.factions = static_cast<std::uint32_t>(result.factions.size());
  result.stats.settlements = static_cast<std::uint32_t>(result.settlements.size());
  result.stats.final_population = total_population;

  return result;
}

std::vector<HistoryEvent> HistoryResult::events_in_year(std::uint32_t year) const {
  std::vector<HistoryEvent> selected;
  for (const HistoryEvent& event : events) {
    if (event.year == year) {
      selected.push_back(event);
    }
  }
  return selected;
}

std::vector<HistoryEvent> HistoryResult::events_at_site(std::uint32_t site) const {
  std::vector<HistoryEvent> selected;
  for (const HistoryEvent& event : events) {
    if (event.site != site) {
      continue;
    }
    // site == 0 — sentinel для событий без конкретного места (войны). Запрос по
    // сайту 0 их не возвращает; реальные события в клетке 0 остаются.
    if (site == 0u &&
        (event.kind == kHistoryEventWarStart || event.kind == kHistoryEventWarEnd ||
         event.kind == kHistoryEventWarCause || event.kind == kHistoryEventWarOutcome)) {
      continue;
    }
    selected.push_back(event);
  }
  return selected;
}

std::string_view HistoryResult::faction_name(FactionId id) const {
  const std::size_t count = std::min(factions.size(), faction_names.size());
  for (std::size_t index = 0; index < count; ++index) {
    if (factions[index].id == id) {
      return faction_names[index];
    }
  }
  return {};
}

std::string_view HistoryResult::settlement_name(std::uint32_t site) const {
  const std::size_t count = std::min(settlements.size(), settlement_names.size());
  for (std::size_t index = 0; index < count; ++index) {
    if (settlements[index].site == site) {
      return settlement_names[index];
    }
  }
  return {};
}

const HistoryDynasty* HistoryResult::dynasty_of(FactionId id) const {
  for (const HistoryDynasty& dynasty : dynasties) {
    if (dynasty.faction == id) {
      return &dynasty;
    }
  }
  return nullptr;
}

HistoryStats tally_history_events(const std::vector<HistoryEvent>& events) {
  HistoryStats stats;
  stats.total_events = static_cast<std::uint32_t>(events.size());
  for (const HistoryEvent& event : events) {
    switch (event.kind) {
    case kHistoryEventSettlementFounded:
      ++stats.settlements_founded;
      break;
    case kHistoryEventWarStart:
      ++stats.wars_started;
      break;
    case kHistoryEventWarEnd:
      ++stats.wars_ended;
      break;
    case kHistoryEventPlague:
      ++stats.plagues;
      break;
    case kHistoryEventMigration:
      ++stats.migrations;
      break;
    case kHistoryEventDynastyFounded:
      ++stats.dynasties_founded;
      break;
    case kHistoryEventWarCause:
      ++stats.war_causes;
      break;
    case kHistoryEventWarOutcome:
      ++stats.war_outcomes;
      break;
    default:
      break;
    }
  }
  return stats;
}

const char* history_event_kind_name(std::uint16_t kind) noexcept {
  switch (kind) {
  case kHistoryEventSettlementFounded:
    return "settlement_founded";
  case kHistoryEventWarStart:
    return "war_start";
  case kHistoryEventWarEnd:
    return "war_end";
  case kHistoryEventPlague:
    return "plague";
  case kHistoryEventMigration:
    return "migration";
  case kHistoryEventDynastyFounded:
    return "dynasty_founded";
  case kHistoryEventWarCause:
    return "war_cause";
  case kHistoryEventWarOutcome:
    return "war_outcome";
  default:
    break;
  }
  return "unknown";
}

const char* war_cause_name(WarCause cause) noexcept {
  switch (cause) {
  case WarCause::Border:
    return "border";
  case WarCause::Trade:
    return "trade";
  case WarCause::Succession:
    return "succession";
  case WarCause::Faith:
    return "faith";
  case WarCause::Resources:
    return "resources";
  case WarCause::Revenge:
    return "revenge";
  case WarCause::Count:
    break;
  }
  return "unknown";
}

const char* war_outcome_name(WarOutcome outcome) noexcept {
  switch (outcome) {
  case WarOutcome::AttackerVictory:
    return "attacker_victory";
  case WarOutcome::DefenderVictory:
    return "defender_victory";
  case WarOutcome::Stalemate:
    return "stalemate";
  case WarOutcome::Ceasefire:
    return "ceasefire";
  case WarOutcome::Count:
    break;
  }
  return "unknown";
}

} // namespace nd
