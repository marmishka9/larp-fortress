// src/sim/memorial/memorial.cpp — могилы, похороны и скорбь (M5-MEMORIAL-01).
//
// Зона: src/sim/memorial/** (AGENTS.md §2). Контракты: contracts/core.hpp
// (EntityId), contracts/sim.hpp (Mood), contracts/worldgen.hpp (HistoryEvent).
//
// Никакого RNG и скрытого состояния: при одинаковых Grave/Mourner и tuning
// результат побайтово одинаков. Модуль не создаёт сущностей, поэтому призраков
// не порождает. Бюджет 1000 могил/скорбящих < 1 мс Debug держится на том, что
// add_grave — один push_back, а compute_grief — линейный проход без аллокаций
// (кроме роста out, который переиспользуется вызывающей стороной).
//
// Запросы M30-MEM-02 — только чтение: find_grave (первое вхождение по порядку
// захоронения), graves_sorted_by_year/name (стабильные срезы id с очисткой
// out), count_by_cause (6 слотов, сумма == size) и summary() (один проход,
// без аллокаций).

#include "memorial.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace nd {

namespace {

std::uint32_t clamp_capacity(std::uint32_t capacity) noexcept {
  if (capacity < 1u) {
    return 1u;
  }
  return capacity > kMaxMemorialCapacity ? kMaxMemorialCapacity : capacity;
}

std::int16_t clamp_opinion(std::int16_t value) noexcept {
  if (value < -100) {
    return -100;
  }
  if (value > 100) {
    return 100;
  }
  return value;
}

std::int16_t clamp_mood(std::int16_t value) noexcept {
  if (value < -100) {
    return -100;
  }
  if (value > 100) {
    return 100;
  }
  return value;
}

// Скорбь по одной связи. Значения подставляются из tuning; неизвестная связь
// трактуется как знакомый, чтобы не плодить скрытых веток.
GriefDelta grief_for(const MemorialTuning& tuning, GriefBond bond) noexcept {
  GriefDelta delta;
  delta.bond = bond;
  switch (bond) {
  case GriefBond::Relative:
    delta.mood_delta = tuning.relative_mood_delta;
    delta.opinion_delta = tuning.relative_opinion_delta;
    delta.memory_weight = tuning.relative_memory_weight;
    break;
  case GriefBond::Friend:
    delta.mood_delta = tuning.friend_mood_delta;
    delta.opinion_delta = tuning.friend_opinion_delta;
    delta.memory_weight = tuning.friend_memory_weight;
    break;
  case GriefBond::Acquaintance:
  case GriefBond::Count:
  default:
    delta.bond = GriefBond::Acquaintance;
    delta.mood_delta = tuning.acquaintance_mood_delta;
    delta.opinion_delta = tuning.acquaintance_opinion_delta;
    delta.memory_weight = tuning.acquaintance_memory_weight;
    break;
  }
  // Дельта настроения скорби всегда не положительная; дельта мнения — не
  // отрицательная. Контент не должен этим ломать инвариант.
  delta.mood_delta = delta.mood_delta > 0 ? 0 : clamp_mood(delta.mood_delta);
  delta.opinion_delta = delta.opinion_delta < 0 ? 0 : clamp_opinion(delta.opinion_delta);
  return delta;
}

} // namespace

MemorialSystem::MemorialSystem(std::uint32_t capacity, MemorialTuning tuning) noexcept
    : capacity_(clamp_capacity(capacity)), tuning_(tuning) {}

GraveId MemorialSystem::add_grave(const Grave& grave) {
  if (full()) {
    return kNoGrave;
  }
  const GraveId id = static_cast<GraveId>(graves_.size());
  graves_.push_back(grave);
  return id;
}

BurialResult MemorialSystem::bury(const Grave& grave, const Mourner* mourners,
                                  std::size_t mourner_count, std::vector<GriefDelta>& out_grief) {
  out_grief.clear();
  BurialResult result;
  result.grave = add_grave(grave);
  if (result.grave == kNoGrave) {
    return result;
  }
  result.buried = true;
  result.history = make_death_event(grave, result.grave);
  compute_grief(grave.deceased, mourners, mourner_count, out_grief);
  return result;
}

void MemorialSystem::compute_grief(EntityId deceased, const Mourner* mourners,
                                   std::size_t mourner_count, std::vector<GriefDelta>& out) const {
  out.clear();
  if (mourners == nullptr || mourner_count == 0) {
    return;
  }
  out.reserve(mourner_count);
  for (std::size_t i = 0; i < mourner_count; ++i) {
    const Mourner& mourner = mourners[i];
    if (mourner.who == kNoEntity) {
      continue;
    }
    // Мёртвый сам себя не оплакивает: защита от бессмысленной дельты.
    if (deceased != kNoEntity && mourner.who == deceased) {
      continue;
    }
    GriefDelta delta = grief_for(tuning_, mourner.bond);
    delta.mourner = mourner.who;
    out.push_back(delta);
  }
}

const Grave* MemorialSystem::get(GraveId id) const noexcept {
  if (id >= graves_.size()) {
    return nullptr;
  }
  return &graves_[id];
}

MemorialSummary MemorialSystem::summary() const noexcept {
  MemorialSummary result;
  result.size = size();
  result.capacity = capacity_;
  result.empty = graves_.empty();
  if (result.empty) {
    return result;
  }
  // Годы не обязаны быть монотонными по порядку захоронения (даты приходят из
  // контента/сейва), поэтому ищем минимум и максимум одним проходом.
  std::uint32_t oldest = graves_.front().year;
  std::uint32_t newest = oldest;
  for (std::size_t i = 1; i < graves_.size(); ++i) {
    const std::uint32_t year = graves_[i].year;
    if (year < oldest) {
      oldest = year;
    }
    if (year > newest) {
      newest = year;
    }
  }
  result.oldest_year = oldest;
  result.newest_year = newest;
  return result;
}

void MemorialSystem::clear() noexcept {
  graves_.clear();
}

GraveId find_grave(const MemorialSystem& memorial, EntityId deceased) noexcept {
  // Безымянная могила (deceased == kNoEntity) сущностью не адресуется: иначе
  // запрос «найди могилу неизвестного» возвращал бы произвольную запись.
  if (deceased == kNoEntity) {
    return kNoGrave;
  }
  const std::vector<Grave>& graves = memorial.graves();
  for (std::size_t i = 0; i < graves.size(); ++i) {
    if (graves[i].deceased == deceased) {
      return static_cast<GraveId>(i);
    }
  }
  return kNoGrave;
}

void graves_sorted_by_year(const MemorialSystem& memorial, std::vector<GraveId>& out) {
  const std::vector<Grave>& graves = memorial.graves();
  out.clear();
  out.reserve(graves.size());
  for (std::size_t i = 0; i < graves.size(); ++i) {
    out.push_back(static_cast<GraveId>(i));
  }
  // (year, id): год смерти, затем порядок захоронения. id уникален, поэтому
  // результат детерминирован независимо от устойчивости сортировки.
  std::stable_sort(out.begin(), out.end(), [&graves](GraveId lhs, GraveId rhs) {
    const std::uint32_t lhs_year = graves[lhs].year;
    const std::uint32_t rhs_year = graves[rhs].year;
    if (lhs_year != rhs_year) {
      return lhs_year < rhs_year;
    }
    return lhs < rhs;
  });
}

void graves_sorted_by_name(const MemorialSystem& memorial, std::vector<GraveId>& out) {
  const std::vector<Grave>& graves = memorial.graves();
  out.clear();
  out.reserve(graves.size());
  for (std::size_t i = 0; i < graves.size(); ++i) {
    out.push_back(static_cast<GraveId>(i));
  }
  // (name, id): побайтовое сравнение std::string, затем порядок захоронения.
  std::stable_sort(out.begin(), out.end(), [&graves](GraveId lhs, GraveId rhs) {
    const std::string& lhs_name = graves[lhs].name;
    const std::string& rhs_name = graves[rhs].name;
    if (lhs_name != rhs_name) {
      return lhs_name < rhs_name;
    }
    return lhs < rhs;
  });
}

MemorialCounts count_by_cause(const MemorialSystem& memorial) noexcept {
  MemorialCounts counts;
  constexpr std::size_t kSlots = static_cast<std::size_t>(GraveCause::Count);
  for (const Grave& grave : memorial.graves()) {
    const auto slot = static_cast<std::size_t>(static_cast<std::uint16_t>(grave.cause));
    // Мусорная причина вне enum не теряется: попадает в Unknown, чтобы
    // инвариант «сумма == size()» держался на любых данных.
    ++counts.by_cause[slot < kSlots ? slot : 0u];
  }
  return counts;
}

HistoryEvent make_death_event(const Grave& grave, GraveId id) noexcept {
  HistoryEvent event;
  event.year = grave.year;
  event.kind = kMemorialHistoryEventDeath;
  event.a = 0;
  event.b = 0;
  event.site = grave.site;
  event.payload =
      (static_cast<std::uint32_t>(grave.cause) << 16u) | (static_cast<std::uint32_t>(id) & 0xFFFFu);
  return event;
}

void apply_grief_to_mood(const GriefDelta& delta, Mood& mood) noexcept {
  int next = static_cast<int>(mood.mood) + static_cast<int>(delta.mood_delta);
  if (next < -100) {
    next = -100;
  } else if (next > 100) {
    next = 100;
  }
  mood.mood = static_cast<std::int16_t>(next);
}

const char* death_cause_name(GraveCause cause) noexcept {
  switch (cause) {
  case GraveCause::Unknown:
    return "unknown";
  case GraveCause::Illness:
    return "illness";
  case GraveCause::Violence:
    return "violence";
  case GraveCause::Starvation:
    return "starvation";
  case GraveCause::Accident:
    return "accident";
  case GraveCause::OldAge:
    return "old_age";
  case GraveCause::Count:
    break;
  }
  return "unknown";
}

const char* grief_bond_name(GriefBond bond) noexcept {
  switch (bond) {
  case GriefBond::Relative:
    return "relative";
  case GriefBond::Friend:
    return "friend";
  case GriefBond::Acquaintance:
    return "acquaintance";
  case GriefBond::Count:
    break;
  }
  return "unknown";
}

} // namespace nd
