#pragma once

// ---------------------------------------------------------------------------
// src/sim/memorial/memorial.hpp — могилы, похороны и скорбь (M5-MEMORIAL-01).
//
// Зона: src/sim/memorial/** (AGENTS.md §2). Контракты-типы берутся только из
// include/contracts/**: EntityId/Tick/FactionId (core.hpp), Mood (sim.hpp),
// HistoryEvent (worldgen.hpp). Контракты не меняются, межмодульных включений
// из src/<module>/** нет.
//
// Модель (docs/SPEC.md §6.5, M5-MEMORIAL-01):
//   * могила (Grave) — неизменяемая запись о мёртвом: имя, год смерти, причина,
//     место (site). Могильник — ограниченная ёмкость (capacity), могилы не
//     удаляются и не замещаются: при заполнении новый add_grave отклоняется;
//   * похороны (bury) — атомарное действие: могила + скорбь близких + запись в
//     историю. Если могильник полон, ничего не меняется и событие не выдаётся;
//   * скорбь (GriefDelta) — не мутация чужого состояния, а чистые дельты:
//     настроение mourner'а падает, мнение о погибшем растёт (память чтут),
//     memory_weight — вес будущего воспоминания/мысли. Применение к Mood —
//     apply_grief_to_mood(); мнение применяет владелец графа отношений;
//   * запись в историю — HistoryEvent с appended-kind
//     kMemorialHistoryEventDeath (6, после kind-ов worldgen history 1..5).
//     payload = (cause << 16) | grave_id; site/year берутся из могилы.
//
// Запросы (M30-MEM-02, только чтение, состояние не меняется):
//   * find_grave — первый (минимальный GraveId, т.е. самое раннее захоронение)
//     могила погибшего; kNoGrave, если такого нет или deceased == kNoEntity;
//   * graves_sorted_by_year / graves_sorted_by_name — стабильные срезы id
//     (year, id) и (name, id); out очищается, graves() не переупорядочивается;
//   * count_by_cause — 6 счётчиков по GraveCause, сумма == size();
//   * MemorialSystem::summary() — size/capacity/диапазон годов без аллокаций.
//
// Гарантии:
//   * призраков нет: модуль не создаёт сущностей и не хранит ссылок на жизнь;
//     Grave::deceased — только стабильный raw-идентификатор для фильтрации;
//   * детерминизм: никакого RNG, хеш-таблиц и адресов памяти. Порядок скорби —
//     порядок массива mourner'ов, очистка/копирование побитово воспроизводимы;
//   * 1000 могил + 1000 скорбящих < 1 мс Debug: add_grave — push_back в
//     vector, compute_grief — линейный проход без аллокаций при достаточной
//     ёмкости out.
// ---------------------------------------------------------------------------

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "contracts/core.hpp"
#include "contracts/sim.hpp"
#include "contracts/worldgen.hpp"

namespace nd {

// Индекс могилы в могильнике. Могилы не удаляются, поэтому индекс стабилен до
// clear(). kNoGrave — отказ (могильник полон / невалидный аргумент).
using GraveId = std::uint32_t;
inline constexpr GraveId kNoGrave = 0xFFFFFFFFu;

// Id события истории «смерть/похороны». Дописывается после kind-ов
// worldgen history (1..5) и не переиспользует их: legends-lite неизвестный
// kind игнорирует, поэтому старые легенды не ломаются.
inline constexpr std::uint16_t kMemorialHistoryEventDeath = 6;

// Причина смерти на уровне мемориала. Значения стабильны, только дописывать.
// Не путать с body:: / medical::DeathCause: это независимый слой памяти.
enum class GraveCause : std::uint16_t {
  Unknown = 0,
  Illness = 1,
  Violence = 2,
  Starvation = 3,
  Accident = 4,
  OldAge = 5,
  Count = 6,
};

// Одна могила. name — только на границе (похороны/UI); в горячем пути её не
// трогают. deceased может быть kNoEntity (безымянный/неизвестный, но запись
// всё равно валидна). site — индекс ячейки/места, 0 = «нет конкретного места».
struct Grave {
  EntityId deceased = kNoEntity;
  std::string name;
  std::uint32_t year = 0;
  GraveCause cause = GraveCause::Unknown;
  std::uint32_t site = 0;
};

// Близость mourner'а к погибшему. Порядок стабилен, только дописывать.
enum class GriefBond : std::uint8_t {
  Relative = 0,
  Friend = 1,
  Acquaintance = 2,
  Count = 3,
};

// Один скорбящий. Идентификатор — стабильный raw EntityId.
struct Mourner {
  EntityId who = kNoEntity;
  GriefBond bond = GriefBond::Acquaintance;
};

// Чистая дельта скорби. mood_delta всегда <= 0; opinion_delta — прирост
// мнения о погибшем (>= 0). memory_weight 0..100 — вес воспоминания.
struct GriefDelta {
  EntityId mourner = kNoEntity;
  GriefBond bond = GriefBond::Acquaintance;
  std::int16_t mood_delta = 0;
  std::int16_t opinion_delta = 0;
  std::uint8_t memory_weight = 0;
};

// Параметры скорби. Значения — абсолютные дельты (не проценты), mood в
// -100..100, opinion в -100..100. Настраиваются контентом через set_tuning().
struct MemorialTuning {
  std::int16_t relative_mood_delta = -40;
  std::int16_t friend_mood_delta = -20;
  std::int16_t acquaintance_mood_delta = -5;
  std::int16_t relative_opinion_delta = 20;
  std::int16_t friend_opinion_delta = 10;
  std::int16_t acquaintance_opinion_delta = 0;
  std::uint8_t relative_memory_weight = 90;
  std::uint8_t friend_memory_weight = 60;
  std::uint8_t acquaintance_memory_weight = 20;
};

inline constexpr std::uint32_t kDefaultMemorialCapacity = 256;
inline constexpr std::uint32_t kMaxMemorialCapacity = 65535;

// Результат похорон. history валиден только при buried == true.
struct BurialResult {
  GraveId grave = kNoGrave;
  bool buried = false;
  HistoryEvent history{};
};

// Число могил по каждой причине смерти. by_cause индексируется значением
// GraveCause в порядке enum (Unknown..OldAge, 6 слотов). Причина вне
// диапазона (мусор в данных) учитывается как Unknown. Сумма элементов всегда
// равна size() могильника, поэтому счётчики годятся для отчётов и баланса.
struct MemorialCounts {
  std::array<std::uint32_t, static_cast<std::size_t>(GraveCause::Count)> by_cause{};
};

// Сводка могильника без аллокаций: размер, ёмкость и диапазон годов.
// У пустого могильника oldest_year == newest_year == 0 и empty == true.
struct MemorialSummary {
  std::uint32_t size = 0;
  std::uint32_t capacity = 0;
  std::uint32_t oldest_year = 0;
  std::uint32_t newest_year = 0;
  bool empty = true;
};

// Могильник и система памяти мёртвых. Состояние — только vector<Grave> и
// параметры; копируется/перемещается как value-type. Не владеет сущностями,
// поэтому не порождает призраков.
class MemorialSystem {
public:
  // capacity клампится в [1, kMaxMemorialCapacity]: могильник всегда конечен.
  explicit MemorialSystem(std::uint32_t capacity = kDefaultMemorialCapacity,
                          MemorialTuning tuning = {}) noexcept;

  std::uint32_t capacity() const noexcept {
    return capacity_;
  }
  std::uint32_t size() const noexcept {
    return static_cast<std::uint32_t>(graves_.size());
  }
  bool empty() const noexcept {
    return graves_.empty();
  }
  bool full() const noexcept {
    return size() >= capacity_;
  }

  const MemorialTuning& tuning() const noexcept {
    return tuning_;
  }
  void set_tuning(MemorialTuning tuning) noexcept {
    tuning_ = tuning;
  }

  // Добавляет могилу. Возвращает GraveId (индекс) или kNoGrave, если могильник
  // полон. Копирует Grave (имя — на границе, не в горячем пути).
  GraveId add_grave(const Grave& grave);

  // Похороны: add_grave + скорбь + событие истории, атомарно. out_grief
  // очищается и заполняется дельтами для mourner'ов в их порядке; mourner с
  // kNoEntity и сам погибший пропускаются. При отказе (полный могильник)
  // buried == false, out_grief пуст, history нулевой.
  BurialResult bury(const Grave& grave, const Mourner* mourners, std::size_t mourner_count,
                    std::vector<GriefDelta>& out_grief);

  // Чистая скорбь без захоронения. out очищается; deceased профильтрован (сам
  // себя не оплакивает). Невалидные mourner'ы (kNoEntity) пропускаются.
  void compute_grief(EntityId deceased, const Mourner* mourners, std::size_t mourner_count,
                     std::vector<GriefDelta>& out) const;

  const Grave* get(GraveId id) const noexcept;
  const std::vector<Grave>& graves() const noexcept {
    return graves_;
  }

  // Сводка колонии: size/capacity и минимальный/максимальный год смерти.
  // Один линейный проход, без аллокаций и без изменения состояния; безопасна
  // в горячем пути (65535 могил — доли миллисекунды Debug).
  MemorialSummary summary() const noexcept;

  void clear() noexcept;

private:
  std::vector<Grave> graves_;
  std::uint32_t capacity_;
  MemorialTuning tuning_;
};

// Событие истории о смерти. payload = (cause << 16) | (grave_id & 0xFFFF).
// a/b = 0: мемориал не знает фракций; site/year — из могилы.
HistoryEvent make_death_event(const Grave& grave, GraveId id) noexcept;

// Поиск могилы погибшего. Порядок — порядок захоронения, поэтому находится
// ПЕРВАЯ (минимальный GraveId) запись о deceased; повторные могилы того же
// EntityId не перетирают более раннюю. deceased == kNoEntity не ищется:
// безымянная могила не адресуется сущностью, поэтому kNoGrave. Не мутирует
// могильник и ничего не аллоцирует.
GraveId find_grave(const MemorialSystem& memorial, EntityId deceased) noexcept;

// Стабильные срезы id могил; out очищается и заполняется индексами graves().
// Порядок: по возрастанию (year, GraveId) / по возрастанию (name, GraveId).
// Имена сравниваются побайтово (std::string::operator<), поэтому результат
// детерминирован между платформами. Сам могильник не меняется. Аллокация —
// только рост out у вызывающей стороны.
void graves_sorted_by_year(const MemorialSystem& memorial, std::vector<GraveId>& out);
void graves_sorted_by_name(const MemorialSystem& memorial, std::vector<GraveId>& out);

// Счётчики по причинам смерти. Сумма by_cause == memorial.size() всегда.
MemorialCounts count_by_cause(const MemorialSystem& memorial) noexcept;

constexpr GraveCause death_event_cause(std::uint32_t payload) noexcept {
  return static_cast<GraveCause>(static_cast<std::uint16_t>(payload >> 16));
}
constexpr GraveId death_event_grave(std::uint32_t payload) noexcept {
  return static_cast<GraveId>(payload & 0xFFFFu);
}

// Сразу применяет mood-дельту скорби к настроению (clamp -100..100). Мнение и
// память применяет владелец графа отношений: мемориал не зависит от
// relationship_graph.hpp.
void apply_grief_to_mood(const GriefDelta& delta, Mood& mood) noexcept;

// Имена для отладки/отчётов; неизвестное значение -> "unknown".
const char* death_cause_name(GraveCause cause) noexcept;
const char* grief_bond_name(GriefBond bond) noexcept;

} // namespace nd
