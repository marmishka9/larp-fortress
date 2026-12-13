#include "legends.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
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

// --- процедурные имена -----------------------------------------------------
// Слоги/слова — не контент, а генератор: конкретное имя зависит только от
// seed-потока. Пробелов/внешних файлов не требуется.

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

constexpr const char* kArtifactPrefix[] = {
    "Ashen",  "Sunken",  "Gilded", "Rusted",     "Silent", "Bleeding",
    "Hollow", "Crowned", "Broken", "Whispering", "Iron",   "Pale",
};

constexpr const char* kArtifactNoun[] = {
    "Blade",    "Crown", "Chalice", "Lantern", "Mask",  "Ring",
    "Standard", "Codex", "Idol",    "Horn",    "Shard", "Scepter",
};

template <typename T, std::size_t N> constexpr std::uint32_t table_size(const T (&)[N]) {
  return static_cast<std::uint32_t>(N);
}

std::string make_figure_name(SplitMix64& rng) {
  std::string name;
  name += kNameFirst[rng.below(table_size(kNameFirst))];
  name += kNameMiddle[rng.below(table_size(kNameMiddle))];
  name += ' ';
  name += kNameLast[rng.below(table_size(kNameLast))];
  return name;
}

std::string make_artifact_name(SplitMix64& rng) {
  std::string name;
  name += kArtifactPrefix[rng.below(table_size(kArtifactPrefix))];
  name += ' ';
  name += kArtifactNoun[rng.below(table_size(kArtifactNoun))];
  return name;
}

// --- агрегаты по фракциям --------------------------------------------------

struct FactionAggregate {
  std::uint32_t activity = 0;
  std::uint32_t first_year = std::numeric_limits<std::uint32_t>::max();
  std::uint32_t last_year = 0;
  std::uint32_t deeds = 0;
};

struct SettlementRef {
  std::uint32_t site = 0;
  std::uint32_t founded_year = 0;
};

bool settlement_ref_before(const SettlementRef& a, const SettlementRef& b) {
  if (a.founded_year != b.founded_year) {
    return a.founded_year < b.founded_year;
  }
  return a.site < b.site;
}

// Сколько поселений пула основано не позже `year` (пул отсортирован по
// founded_year, затем site).
std::size_t founded_by(const std::vector<SettlementRef>& pool, std::uint32_t year) {
  const auto it = std::upper_bound(
      pool.begin(), pool.end(), year,
      [](std::uint32_t value, const SettlementRef& ref) { return value < ref.founded_year; });
  return static_cast<std::size_t>(it - pool.begin());
}

struct PendingWar {
  FactionId attacker = 0;
  FactionId defender = 0;
  std::uint32_t year = 0;
  std::uint32_t attacker_settlements = 0;
};

struct Founding {
  std::uint32_t site = 0;
  std::uint32_t year = 0;
  FactionId owner = 0;
};

bool founding_site_before(const Founding& a, const Founding& b) {
  if (a.site != b.site) {
    return a.site < b.site;
  }
  if (a.year != b.year) {
    return a.year < b.year;
  }
  return a.owner < b.owner;
}

bool founding_year_before(const Founding& a, const Founding& b) {
  if (a.year != b.year) {
    return a.year < b.year;
  }
  if (a.site != b.site) {
    return a.site < b.site;
  }
  return a.owner < b.owner;
}

bool siege_before(const Siege& a, const Siege& b) {
  if (a.year != b.year) {
    return a.year < b.year;
  }
  if (a.site != b.site) {
    return a.site < b.site;
  }
  if (a.attacker != b.attacker) {
    return a.attacker < b.attacker;
  }
  return a.defender < b.defender;
}

bool limit_reached(std::size_t count, std::uint32_t limit) {
  return limit != 0u && count >= static_cast<std::size_t>(limit);
}

} // namespace

LegendsGenerator::LegendsGenerator(LegendsConfig config) noexcept : config_(config) {
  const auto clamp_limit = [](std::uint32_t value) {
    return value > kMaxLegendsLimit ? kMaxLegendsLimit : value;
  };
  config_.max_figures = clamp_limit(config_.max_figures);
  config_.max_artifacts = clamp_limit(config_.max_artifacts);
  config_.max_sieges = clamp_limit(config_.max_sieges);
}

LegendsResult LegendsGenerator::build(const HistoryResult& history) const {
  LegendsResult result;
  result.stats.total_events = static_cast<std::uint32_t>(history.events.size());

  // Пустая история: легенд нет, падений нет.
  if (history.events.empty()) {
    return result;
  }

  // id фракции -> индекс в history.factions. id не обязаны быть 1..N.
  std::vector<std::int32_t> id_to_index(65536, -1);
  for (std::size_t index = 0; index < history.factions.size(); ++index) {
    const FactionId id = history.factions[index].id;
    if (id != 0) {
      id_to_index[id] = static_cast<std::int32_t>(index);
    }
  }

  // Сайты поселений: единственный разрешённый источник ссылок site/origin_site.
  std::vector<std::uint32_t> sites;
  sites.reserve(history.settlements.size());
  for (const HistorySettlement& settlement : history.settlements) {
    sites.push_back(settlement.site);
  }
  std::sort(sites.begin(), sites.end());
  sites.erase(std::unique(sites.begin(), sites.end()), sites.end());

  // Поселения по фракциям-владельцам, отсортированы по (год, сайт).
  std::vector<std::vector<SettlementRef>> owned(history.factions.size());
  for (const HistorySettlement& settlement : history.settlements) {
    if (settlement.owner == 0) {
      continue;
    }
    const std::int32_t index = id_to_index[settlement.owner];
    if (index < 0) {
      continue;
    }
    owned[static_cast<std::size_t>(index)].push_back(
        SettlementRef{settlement.site, settlement.founded_year});
  }
  for (std::vector<SettlementRef>& pool : owned) {
    std::sort(pool.begin(), pool.end(), settlement_ref_before);
  }

  std::vector<FactionAggregate> aggregates(history.factions.size());

  const auto add_deed = [&aggregates, &id_to_index](FactionId id, std::uint32_t mask) {
    if (id == 0) {
      return;
    }
    const std::int32_t index = id_to_index[id];
    if (index >= 0) {
      aggregates[static_cast<std::size_t>(index)].deeds |= mask;
    }
  };

  // --- осады: пары WarStart/WarEnd в порядке events (HistoryResult сортирован)
  SplitMix64 war_rng(derive_seed(config_.seed, 0x0516E0ull));
  std::vector<PendingWar> pending;
  for (const HistoryEvent& event : history.events) {
    if (event.kind == kHistoryEventWarStart) {
      pending.push_back(PendingWar{event.a, event.b, event.year, event.payload});
      continue;
    }
    if (event.kind != kHistoryEventWarEnd) {
      continue;
    }

    // Пара ищется в порядке поступления; у истории-lite войны парные.
    std::size_t match = pending.size();
    for (std::size_t index = 0; index < pending.size(); ++index) {
      if (pending[index].attacker == event.a && pending[index].defender == event.b) {
        match = index;
        break;
      }
    }
    if (match == pending.size()) {
      continue;
    }
    const PendingWar war = pending[match];
    pending.erase(pending.begin() + static_cast<std::ptrdiff_t>(match));

    add_deed(war.attacker, kLegendDeedWagedWar);
    add_deed(war.defender, kLegendDeedWagedWar);

    const std::int32_t attacker_index = war.attacker != 0 ? id_to_index[war.attacker] : -1;
    const std::int32_t defender_index = war.defender != 0 ? id_to_index[war.defender] : -1;

    // Место осады: поселение защитника, основанное к началу войны. Если у
    // защитника такого нет — поселение атакующего. Иначе осада не выводится.
    std::int32_t site = -1;
    std::size_t defender_ready = 0;
    if (defender_index >= 0) {
      const std::vector<SettlementRef>& pool = owned[static_cast<std::size_t>(defender_index)];
      defender_ready = founded_by(pool, war.year);
      if (defender_ready > 0) {
        const std::uint32_t choice = war_rng.below(static_cast<std::uint32_t>(defender_ready));
        site = static_cast<std::int32_t>(pool[choice].site);
      }
    }
    if (site < 0 && attacker_index >= 0) {
      const std::vector<SettlementRef>& pool = owned[static_cast<std::size_t>(attacker_index)];
      const std::size_t attacker_ready = founded_by(pool, war.year);
      if (attacker_ready > 0) {
        const std::uint32_t choice = war_rng.below(static_cast<std::uint32_t>(attacker_ready));
        site = static_cast<std::int32_t>(pool[choice].site);
      }
    }

    // Соотношение сил: поселения атакующего (payload старта) против поселений
    // защитника, уже основанных к году начала. Исход стабилен от seed.
    const std::uint32_t attacker_power = war.attacker_settlements * 10u + war_rng.below(25u);
    const std::uint32_t defender_power =
        static_cast<std::uint32_t>(defender_ready) * 12u + war_rng.below(25u) + 4u;
    SiegeOutcome outcome = SiegeOutcome::Stalemate;
    if (attacker_power > defender_power + 8u) {
      outcome = SiegeOutcome::AttackerVictory;
    } else if (defender_power > attacker_power + 8u) {
      outcome = SiegeOutcome::DefenderHeld;
    }

    if (outcome == SiegeOutcome::AttackerVictory) {
      add_deed(war.attacker, kLegendDeedWonWar);
      add_deed(war.defender, kLegendDeedLostWar);
    } else if (outcome == SiegeOutcome::DefenderHeld) {
      add_deed(war.defender, kLegendDeedWonWar);
      add_deed(war.attacker, kLegendDeedLostWar);
    }

    if (site < 0 || limit_reached(result.sieges.size(), config_.max_sieges)) {
      continue;
    }
    Siege siege;
    siege.site = static_cast<std::uint32_t>(site);
    siege.attacker = war.attacker;
    siege.defender = war.defender;
    siege.year = war.year;
    siege.duration_years = event.payload > 0u ? event.payload : 1u;
    siege.outcome = outcome;
    result.sieges.push_back(siege);
  }

  // --- агрегаты и заслуги по событиям ------------------------------------
  for (const HistoryEvent& event : history.events) {
    const auto touch = [&aggregates, &id_to_index](FactionId id, std::uint32_t year) {
      if (id == 0) {
        return;
      }
      const std::int32_t index = id_to_index[id];
      if (index < 0) {
        return;
      }
      FactionAggregate& aggregate = aggregates[static_cast<std::size_t>(index)];
      ++aggregate.activity;
      aggregate.first_year = std::min(aggregate.first_year, year);
      aggregate.last_year = std::max(aggregate.last_year, year);
    };

    touch(event.a, event.year);
    if (event.b != event.a) {
      touch(event.b, event.year);
    }

    switch (event.kind) {
    case kHistoryEventSettlementFounded:
      add_deed(event.a, kLegendDeedFoundedSettlement);
      break;
    case kHistoryEventPlague:
      add_deed(event.a, kLegendDeedEnduredPlague);
      break;
    case kHistoryEventMigration:
      add_deed(event.b, kLegendDeedLedMigration);
      add_deed(event.a, kLegendDeedWelcomedMigrants);
      break;
    default:
      break;
    }
  }

  // --- артефакты: по одному на поселение, основанное событием --------------
  // Ссылки проверяются по history.settlements и history.factions: событие без
  // валидного сайта/владельца артефакта не даёт.
  SplitMix64 artifact_rng(derive_seed(config_.seed, 0xA27FAC7ull));
  std::vector<Founding> foundings;
  for (const HistoryEvent& event : history.events) {
    if (event.kind != kHistoryEventSettlementFounded) {
      continue;
    }
    if (!std::binary_search(sites.begin(), sites.end(), event.site)) {
      continue;
    }
    if (event.a == 0 || id_to_index[event.a] < 0) {
      continue;
    }
    foundings.push_back(Founding{event.site, event.year, event.a});
  }
  std::sort(foundings.begin(), foundings.end(), founding_site_before);
  foundings.erase(
      std::unique(foundings.begin(), foundings.end(),
                  [](const Founding& a, const Founding& b) { return a.site == b.site; }),
      foundings.end());
  std::sort(foundings.begin(), foundings.end(), founding_year_before);

  for (const Founding& founding : foundings) {
    if (limit_reached(result.artifacts.size(), config_.max_artifacts)) {
      break;
    }
    Artifact artifact;
    artifact.name = make_artifact_name(artifact_rng);
    artifact.origin_site = founding.site;
    artifact.year = founding.year;
    artifact.owner_faction = founding.owner;
    result.artifacts.push_back(std::move(artifact));
    add_deed(founding.owner, kLegendDeedCommissionedArtifact);
  }

  // --- герои: по фракции, от активности её событий ------------------------
  SplitMix64 figure_rng(derive_seed(config_.seed, 0xF16B00Dull));
  std::uint32_t factions_with_figures = 0;
  for (std::size_t index = 0; index < aggregates.size(); ++index) {
    const FactionAggregate& aggregate = aggregates[index];
    if (aggregate.activity == 0u) {
      continue;
    }
    if (limit_reached(result.figures.size(), config_.max_figures)) {
      break;
    }

    std::uint32_t figure_count = 1u;
    if (aggregate.activity >= 6u) {
      figure_count = 2u;
    }
    if (aggregate.activity >= 16u) {
      figure_count = 3u;
    }
    if (config_.max_figures != 0u) {
      const std::size_t remaining =
          static_cast<std::size_t>(config_.max_figures) - result.figures.size();
      if (static_cast<std::size_t>(figure_count) > remaining) {
        figure_count = static_cast<std::uint32_t>(remaining);
      }
    }
    ++factions_with_figures;

    for (std::uint32_t slot = 0; slot < figure_count; ++slot) {
      LegendaryFigure figure;
      figure.faction = history.factions[index].id;

      // Рождение — незадолго до первого события фракции, смерть — после
      // последнего. Годы живут в шкале истории; seed добавляет разброс.
      const std::uint32_t lead = 1u + slot;
      figure.birth_year = aggregate.first_year > lead ? aggregate.first_year - lead : 0u;

      const std::uint64_t death_candidate =
          static_cast<std::uint64_t>(aggregate.last_year) + 1u + figure_rng.below(4u);
      std::uint64_t death = death_candidate;
      if (death > std::numeric_limits<std::uint32_t>::max()) {
        death = std::numeric_limits<std::uint32_t>::max();
      }
      std::uint32_t death_year = static_cast<std::uint32_t>(death);
      if (death_year <= figure.birth_year) {
        death_year = figure.birth_year + 1u;
      }
      figure.death_year = death_year;

      figure.deeds = aggregate.deeds;
      figure.name = make_figure_name(figure_rng);
      result.figures.push_back(std::move(figure));
    }
  }

  std::sort(result.sieges.begin(), result.sieges.end(), siege_before);

  result.stats.figures = static_cast<std::uint32_t>(result.figures.size());
  result.stats.artifacts = static_cast<std::uint32_t>(result.artifacts.size());
  result.stats.sieges = static_cast<std::uint32_t>(result.sieges.size());
  result.stats.factions_with_figures = factions_with_figures;
  return result;
}

const char* siege_outcome_name(SiegeOutcome outcome) noexcept {
  switch (outcome) {
  case SiegeOutcome::AttackerVictory:
    return "attacker_victory";
  case SiegeOutcome::DefenderHeld:
    return "defender_held";
  case SiegeOutcome::Stalemate:
    return "stalemate";
  default:
    break;
  }
  return "unknown";
}

} // namespace nd
