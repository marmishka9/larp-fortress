#pragma once

// ---------------------------------------------------------------------------
// src/sim/colony_events/colony_events.hpp — события колонии.
// Задача M8-EVENTS-01.
//
// Зона: src/sim/colony_events/** (AGENTS.md §2).
// Контракты: contracts/sim.hpp, contracts/economy.hpp, contracts/core.hpp.
//
// Модель (docs/SPEC.md §6.6): у регионального/локального события есть вид,
// день, фракция, число участников, причина и важность; игрок или AI принимает
// решение Accept/Decline, а `resolve_event` даёт последствия — приращения
// населения, репутации фракции и еды.
//
// Виды событий:
//   * MigrantPetition — группа просит приёма (засуха, война, эпидемия,
//     перенаселение); принятие даёт людей, но требует еды;
//   * Refugees — беженцы (война, паводок, чистка, мор); дороже петиции;
//   * TradeOffer — торговое предложение (излишек, спрос, праздник);
//     принятие приносит еду и репутацию;
//   * RaidWarning — предупреждение о рейде (разведка, обида, жадность);
//     принятие = подготовка/откуп, отказ = потери;
//   * PlagueRumor — слух о море (вспышка, испорченная еда, чужаки);
//     принятие = карантин за еду, отказ = больные/ушедшие;
//   * DiseaseOutbreak — вспышка болезни (заражение, грязная вода, скученность);
//     принятие = лечение/карантин за воду и еду (часть жителей слегает),
//     отказ = болезнь распространяется, больных больше;
//   * CropBlight — порча урожая (грибок, вредители, засуха); принятие =
//     сжечь заражённые грядки/запас еды, отказ = порча разрастается.
//
// В контракте EventEffects нет отдельных полей здоровья/настроения, поэтому
// потеря здоровья жителей выражается через отрицательный population_delta
// (слегающие/нетрудоспособные), а трата воды учитывается в food_delta вместе с
// едой — как общий расход провизии на лечение.
//
// Детерминизм и владение:
//   * у каждого EventGenerator свой Rng; `set_seed` задаёт поток. Одинаковый
//     сид + одинаковые wealth/population/cooldown + одинаковая
//     последовательность вызовов poll(day) дают одинаковые события;
//   * глобального состояния нет: всё принадлежит экземпляру генератора;
//   * cooldown: между двумя выданными событиями минимум `cooldown_days` дней;
//     в остальные дни, когда cooldown истёк, генератор бросает event_chance;
//   * `text_key` — статическая строка-ключ локализации вида
//     "colony.<вид>.<причина>"; строки в горячем пути не строятся, аллокаций
//     нет;
//   * `resolve_event` — чистая функция от события и решения, RNG не трогает.
//
// Единицы: population_delta и food_delta — целые единицы (человек, еда);
// reputation_delta — приращение репутации фракции в шкале [-1, 1]. Применение
// дельт к миру — за вызывающей стороной.
// ---------------------------------------------------------------------------

#include <cstdint>
#include <optional>
#include <string_view>

#include "contracts/core.hpp"

namespace nd {
namespace colony_events {

// Важность события. Значения входят в UI/летопись; 1 — слабое, 5 — тяжёлое.
inline constexpr std::uint8_t kMinSeverity = 1;
inline constexpr std::uint8_t kMaxSeverity = 5;

// Вид события. Значения стабильны (порядок входит в формат); новые виды —
// перед Count, без перенумерации.
enum class ColonyEventKind : std::uint8_t {
  MigrantPetition = 0,
  Refugees = 1,
  TradeOffer = 2,
  RaidWarning = 3,
  PlagueRumor = 4,
  DiseaseOutbreak = 5,
  CropBlight = 6,
  Count = 7,
};

// Решение по событию. Pending — событие выдано, но ещё не разрешено.
enum class ColonyDecision : std::uint8_t {
  Pending = 0,
  Accept = 1,
  Decline = 2,
};

// Короткий ключ вида ("petition", "refugees", ...). Для UI/летописи.
std::string_view event_kind_key(ColonyEventKind kind) noexcept;

// Число причин у вида (>= 1). Индекс причины — 0..reason_count-1, детерминирован.
std::uint8_t reason_count(ColonyEventKind kind) noexcept;

// Ключ локализации причины: "colony.<вид>.<причина>". Возвращается статическая
// строка; индекс вне диапазона даёт "colony.unknown".
std::string_view event_text_key(ColonyEventKind kind, std::uint8_t reason_index) noexcept;

// Событие колонии. `decision` меняет только вызывающая сторона; resolve_event
// его не модифицирует.
struct ColonyEvent {
  ColonyEventKind kind = ColonyEventKind::MigrantPetition;
  std::uint32_t day = 0;
  FactionId faction = 0;                // 0 — фракция не определена
  std::uint16_t people = 0;             // участники: мигранты, беженцы, рейдеры...
  std::string_view text_key{};          // причина: "colony.petition.drought"
  std::uint8_t severity = kMinSeverity; // 1..5
  ColonyDecision decision = ColonyDecision::Pending;

  bool pending() const noexcept {
    return decision == ColonyDecision::Pending;
  }
};

// Последствия решения. Дельты могут быть отрицательными.
struct EventEffects {
  std::int32_t population_delta = 0;
  float reputation_delta = 0.0f;
  std::int32_t food_delta = 0;

  bool operator==(const EventEffects&) const noexcept = default;
};

// Последствия события при данном решении. Pending (и любое неизвестное
// значение) даёт нули. Чистая функция: зависит только от полей события.
EventEffects resolve_event(const ColonyEvent& event, ColonyDecision decision) noexcept;

// То же для решения, уже записанного в событие.
inline EventEffects resolve_event(const ColonyEvent& event) noexcept {
  return resolve_event(event, event.decision);
}

// Детерминированный генератор событий колонии. Состояние — только поля
// экземпляра; копирование допустимо и продолжает тот же поток RNG.
class EventGenerator {
public:
  // Сид по умолчанию — ненулевая константа (0 тоже допустим: он рассеивается).
  static constexpr std::uint64_t kDefaultSeed = 0x9E3779B97F4A7C15ull;

  struct Config {
    std::uint32_t cooldown_days = 3; // минимум дней между выданными событиями
    float event_chance = 0.35f;      // шанс события при истёкшем cooldown, [0, 1]
    std::uint16_t faction_count = 8; // фракции 1..faction_count; 0 — без фракции
  };

  EventGenerator() noexcept = default;
  explicit EventGenerator(Config config) noexcept;

  // Задаёт поток RNG; состояние cooldown не сбрасывается. 0 рассеивается
  // константой, чтобы соседние сиды не давали вырожденный поток.
  void set_seed(std::uint64_t seed) noexcept;

  // Богатство колонии, [0, 1] (clamp; NaN -> 0). Влияет на веса видов:
  // богатство тянет торговлю и рейды, бедность — беженцев.
  void set_wealth(float wealth) noexcept;

  // Население колонии; влияет на вес рейдов и слухов о море.
  void set_population(std::uint32_t population) noexcept;

  // Минимальный интервал между событиями в днях. Если событие уже было,
  // ближайший допустимый день пересчитывается от последнего события.
  void set_cooldown_days(std::uint32_t days) noexcept;
  void set_event_chance(float chance) noexcept; // clamp [0, 1]; NaN -> 0
  void set_faction_count(std::uint16_t count) noexcept;

  float wealth() const noexcept {
    return wealth_;
  }
  std::uint32_t population() const noexcept {
    return population_;
  }
  std::uint32_t cooldown_days() const noexcept {
    return config_.cooldown_days;
  }
  float event_chance() const noexcept {
    return config_.event_chance;
  }
  std::uint16_t faction_count() const noexcept {
    return config_.faction_count;
  }

  // Ближайший день, когда событие снова возможно; 0 — ещё не было события.
  std::uint32_t next_event_day() const noexcept {
    return has_event_ ? next_event_day_ : 0;
  }

  // Сколько дней осталось до возможности следующего события (0 — можно).
  std::uint32_t cooldown_remaining(std::uint32_t day) const noexcept;

  // Пробует выдать событие в день `day` (1-based; глобальные дни тоже
  // допустимы). nullopt — cooldown ещё не истёк или не прошёл бросок шанса.
  // Порядок обращений к RNG фиксирован: шанс, вид, люди, причина, фракция.
  std::optional<ColonyEvent> poll(std::uint32_t day);

private:
  float kind_weight(ColonyEventKind kind) const noexcept;
  ColonyEventKind choose_kind(float unit) const noexcept;
  std::uint16_t choose_people(ColonyEventKind kind);
  static std::uint8_t severity_for(ColonyEventKind kind, std::uint16_t people) noexcept;

  Config config_{};
  Rng rng_{kDefaultSeed};
  float wealth_ = 0.5f;
  std::uint32_t population_ = 0;
  bool has_event_ = false;
  std::uint32_t last_event_day_ = 0;
  std::uint32_t next_event_day_ = 0;
};

} // namespace colony_events
} // namespace nd
