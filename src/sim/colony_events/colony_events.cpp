// src/sim/colony_events/colony_events.cpp — генератор и разрешение событий
// колонии (M8-EVENTS-01).
//
// Зона: src/sim/colony_events/** (AGENTS.md §2).
// Контракты: contracts/sim.hpp, contracts/economy.hpp, contracts/core.hpp.
//
// Устройство:
//   * веса видов — чистая функция wealth/population; выбор идёт одним броском
//     next_float() по сумме весов;
//   * число людей — Rng::range по виду; важность — формула от вида и числа
//     людей (без лишних бросков), поэтому поток RNG короткий и стабильный;
//   * причина — индекс 0..reason_count-1, ключ берётся из статической таблицы;
//   * cooldown проверяется ДО броска шанса: в дни cooldown RNG не трогается,
//     поэтому одинаковые входы дают побитово одинаковую последовательность;
//   * resolve_event — чистая арифметика от полей события; ни RNG, ни таблиц.
//
// Строки — только статические литералы (std::string_view на таблицу), в
// горячем пути не строятся. Ручного выделения памяти нет.

#include "colony_events.hpp"

#include <algorithm>
#include <cstddef>
#include <iterator>

namespace nd {
namespace colony_events {
namespace {

// Причины по видам. Индекс — детерминированный номер причины из события.
constexpr std::string_view kPetitionReasons[] = {
    "colony.petition.drought",
    "colony.petition.war",
    "colony.petition.plague",
    "colony.petition.overcrowding",
};

constexpr std::string_view kRefugeeReasons[] = {
    "colony.refugees.war",
    "colony.refugees.flood",
    "colony.refugees.purge",
    "colony.refugees.plague",
};

constexpr std::string_view kTradeReasons[] = {
    "colony.trade.surplus",
    "colony.trade.demand",
    "colony.trade.festival",
};

constexpr std::string_view kRaidReasons[] = {
    "colony.raid.scouts",
    "colony.raid.grudge",
    "colony.raid.greed",
};

constexpr std::string_view kPlagueReasons[] = {
    "colony.plague.outbreak",
    "colony.plague.spoiled_food",
    "colony.plague.stranger",
};

constexpr std::string_view kDiseaseReasons[] = {
    "colony.disease.outbreak",
    "colony.disease.dirty_water",
    "colony.disease.crowding",
};

constexpr std::string_view kBlightReasons[] = {
    "colony.blight.fungus",
    "colony.blight.pests",
    "colony.blight.drought",
};

constexpr std::string_view kUnknownTextKey = "colony.unknown";

// Богатство в [0, 1]; NaN и отрицательные -> 0.
float clamp_unit(float value) noexcept {
  if (!(value > 0.0f)) {
    return 0.0f;
  }
  if (value > 1.0f) {
    return 1.0f;
  }
  return value;
}

} // namespace

std::string_view event_kind_key(ColonyEventKind kind) noexcept {
  switch (kind) {
  case ColonyEventKind::MigrantPetition:
    return "petition";
  case ColonyEventKind::Refugees:
    return "refugees";
  case ColonyEventKind::TradeOffer:
    return "trade";
  case ColonyEventKind::RaidWarning:
    return "raid";
  case ColonyEventKind::PlagueRumor:
    return "plague";
  case ColonyEventKind::DiseaseOutbreak:
    return "disease";
  case ColonyEventKind::CropBlight:
    return "blight";
  case ColonyEventKind::Count:
    break;
  }
  return "unknown";
}

std::uint8_t reason_count(ColonyEventKind kind) noexcept {
  switch (kind) {
  case ColonyEventKind::MigrantPetition:
    return static_cast<std::uint8_t>(std::size(kPetitionReasons));
  case ColonyEventKind::Refugees:
    return static_cast<std::uint8_t>(std::size(kRefugeeReasons));
  case ColonyEventKind::TradeOffer:
    return static_cast<std::uint8_t>(std::size(kTradeReasons));
  case ColonyEventKind::RaidWarning:
    return static_cast<std::uint8_t>(std::size(kRaidReasons));
  case ColonyEventKind::PlagueRumor:
    return static_cast<std::uint8_t>(std::size(kPlagueReasons));
  case ColonyEventKind::DiseaseOutbreak:
    return static_cast<std::uint8_t>(std::size(kDiseaseReasons));
  case ColonyEventKind::CropBlight:
    return static_cast<std::uint8_t>(std::size(kBlightReasons));
  case ColonyEventKind::Count:
    break;
  }
  return 0;
}

std::string_view event_text_key(ColonyEventKind kind, std::uint8_t reason_index) noexcept {
  switch (kind) {
  case ColonyEventKind::MigrantPetition:
    if (reason_index < std::size(kPetitionReasons)) {
      return kPetitionReasons[reason_index];
    }
    break;
  case ColonyEventKind::Refugees:
    if (reason_index < std::size(kRefugeeReasons)) {
      return kRefugeeReasons[reason_index];
    }
    break;
  case ColonyEventKind::TradeOffer:
    if (reason_index < std::size(kTradeReasons)) {
      return kTradeReasons[reason_index];
    }
    break;
  case ColonyEventKind::RaidWarning:
    if (reason_index < std::size(kRaidReasons)) {
      return kRaidReasons[reason_index];
    }
    break;
  case ColonyEventKind::PlagueRumor:
    if (reason_index < std::size(kPlagueReasons)) {
      return kPlagueReasons[reason_index];
    }
    break;
  case ColonyEventKind::DiseaseOutbreak:
    if (reason_index < std::size(kDiseaseReasons)) {
      return kDiseaseReasons[reason_index];
    }
    break;
  case ColonyEventKind::CropBlight:
    if (reason_index < std::size(kBlightReasons)) {
      return kBlightReasons[reason_index];
    }
    break;
  case ColonyEventKind::Count:
    break;
  }
  return kUnknownTextKey;
}

EventEffects resolve_event(const ColonyEvent& event, ColonyDecision decision) noexcept {
  if (decision != ColonyDecision::Accept && decision != ColonyDecision::Decline) {
    return EventEffects{};
  }
  const bool accept = decision == ColonyDecision::Accept;
  const auto people = static_cast<std::int32_t>(event.people);
  const auto severity = static_cast<std::int32_t>(event.severity);

  EventEffects effects;
  switch (event.kind) {
  case ColonyEventKind::MigrantPetition:
    if (accept) {
      effects.population_delta = people;
      effects.reputation_delta = 0.05f;
      effects.food_delta = -people; // паёк на каждого принятого
    } else {
      effects.reputation_delta = -0.03f;
    }
    break;
  case ColonyEventKind::Refugees:
    if (accept) {
      effects.population_delta = people;
      effects.reputation_delta = 0.10f;
      effects.food_delta = -people * 2; // беженцам нужен запас на обустройство
    } else {
      effects.reputation_delta = -0.06f;
    }
    break;
  case ColonyEventKind::TradeOffer:
    if (accept) {
      effects.reputation_delta = 0.04f;
      effects.food_delta = people + severity * 2; // привоз товара
    } else {
      effects.reputation_delta = -0.01f;
    }
    break;
  case ColonyEventKind::RaidWarning:
    if (accept) {
      effects.reputation_delta = 0.02f;
      effects.food_delta = -severity * 3; // подготовка/откуп
    } else {
      effects.population_delta = -severity;
      effects.reputation_delta = -0.05f;
      effects.food_delta = -severity * 2; // разграбленные запасы
    }
    break;
  case ColonyEventKind::PlagueRumor:
    if (accept) {
      effects.reputation_delta = 0.01f;
      effects.food_delta = -severity * 2; // карантин
    } else {
      effects.population_delta = -severity; // больные/ушедшие
      effects.reputation_delta = -0.02f;
    }
    break;
  case ColonyEventKind::DiseaseOutbreak:
    if (accept) {
      effects.population_delta = -severity;          // часть жителей слегла
      effects.reputation_delta = 0.02f;              // карантин/лечение
      effects.food_delta = -(people + severity * 2); // вода и еда на лечение
    } else {
      effects.population_delta = -(people + severity * 2); // больше больных
      effects.reputation_delta = -0.05f;
    }
    break;
  case ColonyEventKind::CropBlight:
    if (accept) {
      effects.reputation_delta = 0.01f;
      effects.food_delta = -(people + severity * 2); // сжигаем заражённые грядки
    } else {
      effects.reputation_delta = -0.03f;
      effects.food_delta = -(people * 2 + severity * 3); // порча разрастается
    }
    break;
  case ColonyEventKind::Count:
    break;
  }
  return effects;
}

EventGenerator::EventGenerator(Config config) noexcept : config_(config) {
  config_.event_chance = clamp_unit(config_.event_chance);
}

void EventGenerator::set_seed(std::uint64_t seed) noexcept {
  // Рассеиваем 0 и соседние сиды, как в economy/trade: поток не вырождается.
  rng_.state = seed ^ kDefaultSeed;
}

void EventGenerator::set_wealth(float wealth) noexcept {
  wealth_ = clamp_unit(wealth);
}

void EventGenerator::set_population(std::uint32_t population) noexcept {
  population_ = population;
}

void EventGenerator::set_cooldown_days(std::uint32_t days) noexcept {
  config_.cooldown_days = days;
  if (has_event_) {
    next_event_day_ = last_event_day_ + days;
  }
}

void EventGenerator::set_event_chance(float chance) noexcept {
  config_.event_chance = clamp_unit(chance);
}

void EventGenerator::set_faction_count(std::uint16_t count) noexcept {
  config_.faction_count = count;
}

std::uint32_t EventGenerator::cooldown_remaining(std::uint32_t day) const noexcept {
  if (!has_event_ || day >= next_event_day_) {
    return 0;
  }
  return next_event_day_ - day;
}

float EventGenerator::kind_weight(ColonyEventKind kind) const noexcept {
  const float wealth = wealth_;
  const float population = static_cast<float>(population_);
  switch (kind) {
  case ColonyEventKind::MigrantPetition:
    return 3.0f;
  case ColonyEventKind::Refugees:
    return 1.0f + 2.0f * (1.0f - wealth);
  case ColonyEventKind::TradeOffer:
    return 1.0f + 2.0f * wealth;
  case ColonyEventKind::RaidWarning:
    return 0.5f + 2.0f * wealth + std::min(2.0f, population / 20.0f);
  case ColonyEventKind::PlagueRumor:
    return 0.5f + std::min(2.0f, population / 30.0f);
  case ColonyEventKind::DiseaseOutbreak:
    // Скученность: в маленькой колонии вспышке неоткуда взяться.
    if (population_ < 4u) {
      return 0.0f;
    }
    return 0.4f + std::min(2.0f, population / 25.0f);
  case ColonyEventKind::CropBlight:
    // Бедная колония хуже хранит и защищает урожай — порча вероятнее.
    return 0.3f + 1.5f * (1.0f - wealth);
  case ColonyEventKind::Count:
    break;
  }
  return 0.0f;
}

ColonyEventKind EventGenerator::choose_kind(float unit) const noexcept {
  constexpr std::uint8_t kind_count = static_cast<std::uint8_t>(ColonyEventKind::Count);
  float total = 0.0f;
  for (std::uint8_t index = 0; index < kind_count; ++index) {
    total += kind_weight(static_cast<ColonyEventKind>(index));
  }
  if (!(total > 0.0f)) {
    return ColonyEventKind::MigrantPetition;
  }
  float target = unit * total;
  for (std::uint8_t index = 0; index + 1 < kind_count; ++index) {
    const auto kind = static_cast<ColonyEventKind>(index);
    const float weight = kind_weight(kind);
    if (target < weight) {
      return kind;
    }
    target -= weight;
  }
  // Хвост суммы (погрешность float) всегда отдаём последнему виду.
  return static_cast<ColonyEventKind>(kind_count - 1);
}

std::uint16_t EventGenerator::choose_people(ColonyEventKind kind) {
  switch (kind) {
  case ColonyEventKind::MigrantPetition:
    return static_cast<std::uint16_t>(rng_.range(1, 4));
  case ColonyEventKind::Refugees:
    return static_cast<std::uint16_t>(rng_.range(3, 12));
  case ColonyEventKind::TradeOffer:
    return static_cast<std::uint16_t>(rng_.range(1, 6));
  case ColonyEventKind::RaidWarning:
    return static_cast<std::uint16_t>(rng_.range(4, 16));
  case ColonyEventKind::PlagueRumor:
    return static_cast<std::uint16_t>(rng_.range(0, 6));
  case ColonyEventKind::DiseaseOutbreak:
    return static_cast<std::uint16_t>(rng_.range(2, 10));
  case ColonyEventKind::CropBlight:
    return static_cast<std::uint16_t>(rng_.range(1, 6));
  case ColonyEventKind::Count:
    break;
  }
  return 0;
}

std::uint8_t EventGenerator::severity_for(ColonyEventKind kind, std::uint16_t people) noexcept {
  std::uint32_t level = 1u + static_cast<std::uint32_t>(people) / 3u;
  if (kind == ColonyEventKind::RaidWarning || kind == ColonyEventKind::PlagueRumor ||
      kind == ColonyEventKind::DiseaseOutbreak) {
    ++level;
  }
  if (level > kMaxSeverity) {
    level = kMaxSeverity;
  }
  if (level < kMinSeverity) {
    level = kMinSeverity;
  }
  return static_cast<std::uint8_t>(level);
}

std::optional<ColonyEvent> EventGenerator::poll(std::uint32_t day) {
  if (has_event_ && day < next_event_day_) {
    return std::nullopt;
  }
  if (!(config_.event_chance > 0.0f)) {
    return std::nullopt;
  }
  if (rng_.next_float() >= config_.event_chance) {
    return std::nullopt;
  }

  const ColonyEventKind kind = choose_kind(rng_.next_float());
  const std::uint16_t people = choose_people(kind);
  const std::uint8_t severity = severity_for(kind, people);

  std::uint8_t reason = 0;
  const std::uint8_t reasons = reason_count(kind);
  if (reasons > 1) {
    reason = static_cast<std::uint8_t>(rng_.range(0, static_cast<int>(reasons) - 1));
  }

  FactionId faction = 0;
  if (config_.faction_count > 0) {
    faction = static_cast<FactionId>(rng_.range(1, static_cast<int>(config_.faction_count)));
  }

  ColonyEvent event;
  event.kind = kind;
  event.day = day;
  event.faction = faction;
  event.people = people;
  event.text_key = event_text_key(kind, reason);
  event.severity = severity;
  event.decision = ColonyDecision::Pending;

  has_event_ = true;
  last_event_day_ = day;
  next_event_day_ = day + config_.cooldown_days;
  return event;
}

} // namespace colony_events
} // namespace nd
