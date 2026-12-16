#pragma once

// ---------------------------------------------------------------------------
// src/entities/medical/treatment_queue.hpp — очередь лечения (задача M30-MED-02).
//
// Зона: src/entities/medical/** (AGENTS.md §2). Контракты не меняются:
//   * Body / Health / Wound — include/contracts/entities.hpp;
//   * EntityId / Tick — include/contracts/core.hpp;
//   * TriagePriority и MedicalSystem — медицинская зона (medical_system.hpp).
//
// Модель:
//   * один врач ведёт одну задачу за раз: tick() продвигает только голову
//     очереди. Порядок головы: Immediate > Delayed > Minimal > Expectant
//     (Immediate > Delayed > Expectant — требование задачи; Minimal идёт
//     после Delayed, Expectant — последним, потому что при текущих ресурсах
//     безнадёжен). Внутри приоритета — FIFO по порядку enqueue();
//   * TreatmentTask не владеет Body/Health: указатели валидны до cancel().
//     Владелец обязан вызвать cancel() при уничтожении пациента; tick()
//     дополнительно выбрасывает задачу с patient == kNoEntity или
//     null-указателями, а также не применяет уход, если рана исчезла;
//   * duration — текущая длительность ухода (секунды) под навык последнего
//     tick(). Она зависит от CareKind, текущего состояния раны и навыка:
//     фактическое время = base(care, wound) * (2 - clamp01(skill01)).
//     До первого tick() duration равна базовой (skill01 == 1). progress —
//     оставшееся время в той же шкале;
//   * границы навыка: skill01 == 0 -> x2, skill01 == 1 -> x1, линейно между;
//     skill01 <= 0 (включая NaN) -> x2, skill01 >= 1 -> x1;
//   * tick() пересчитывает duration под doctor_skill01 с сохранением доли
//     прогресса и уменьшает progress на dt_seconds;
//   * при завершении CareKind применяется существующим MedicalSystem
//     (bandage / pressure_dressing / tourniquet / antiseptic / debride /
//     amputate), задача удаляется;
//   * M46-MED-01: suggest_care() подбирает уход по состоянию раны, а
//     suggest_care(Body&, Wound&) повышает его до дебридемента, если рана
//     иначе оставит шрам; enqueue_best() сам берёт самую срочную рану пациента
//     и приоритет из triage(); reprioritize() пересортировывает активные
//     задачи, когда состояние раненого изменилось.
//   * M47-MED-01: restore() восстанавливает активные задачи из sidecar v14
//     (care/priority/wound/remaining_s + patient/body/health/queued). Запись
//     проверяется целиком: невалидные care/priority/wound/patient, NaN или
//     remaining_s вне [0, kMaxRestoredRemainingS], дубликат пациента
//     отклоняются; пакетный restore() атомарен (false — очередь не меняется).
//     duration восстанавливаемой задачи = duration_for(care, wound,
//     doctor_skill01), progress = remaining_s в той же шкале навыка.
//
// Глобального состояния нет: все данные и MedicalSystem живут в экземпляре
// TreatmentQueue. Очередь не аллоцирует в tick() после того, как задачи уже
// добавлены (массивы по приоритету растут только в enqueue()/reprioritize()/
// restore()).
// ---------------------------------------------------------------------------

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "contracts/core.hpp"
#include "contracts/entities.hpp"
#include "medical_system.hpp"

namespace nd::medical {

// Какой уход выполняется по завершении задачи.
enum class CareKind : std::uint8_t {
  Bandage = 0,          // бинт: снижает bleeding одной раны
  PressureDressing = 1, // давящая повязка: сильнее бинта
  Tourniquet = 2,       // жгут: обнуляет bleeding частей раны, добавляет боль
  Antiseptic = 3,       // антисептик: снижает infection раны
  Debride = 4,          // дебридемент: infection/боль вниз, размеры ниже порога шрама
  Amputation = 5,       // ампутация части раны: severed-рана, функции теряются
};

// Число допустимых значений CareKind/TriagePriority (sidecar v14 пишет их
// как u8: care < 6, priority < 4) и верхняя граница remaining_s из спеки.
inline constexpr std::uint8_t kCareKindCount = 6;
inline constexpr std::uint8_t kTriagePriorityCount = 4;
inline constexpr float kMaxRestoredRemainingS = 3600.0f;

// Запись очереди для restore() (sidecar v14). Указатели body/health
// привязывает владелец после load (resident_vitals_); patient — EntityId
// жителя. remaining_s — оставшееся время в секундах в шкале doctor_skill01.
struct TreatmentSaveEntry {
  EntityId patient = kNoEntity;
  Body* body = nullptr;
  Health* health = nullptr;
  CareKind care = CareKind::Bandage;
  TriagePriority priority = TriagePriority::Minimal;
  std::size_t wound = kNoWoundIndex;
  float remaining_s = 0.0f;
  Tick queued = 0;
};

// Задача лечения. Не владеет Body/Health: это заимствованные указатели,
// валидные до cancel() или до уничтожения пациента (см. шапку файла).
struct TreatmentTask {
  EntityId patient = kNoEntity;
  Body* body = nullptr;
  Health* health = nullptr;
  TriagePriority priority = TriagePriority::Minimal;
  CareKind care = CareKind::Bandage;
  std::size_t wound = kNoWoundIndex;
  float progress = 0.0f; // оставшееся время, секунды (стартует с duration)
  float duration = 0.0f; // текущая длительность под навык tick(), секунды
  Tick queued = 0;       // тик постановки в очередь (метаданные/FIFO-лог;
                         // в Wound::created_tick не попадает)
};

// ---------------------------------------------------------------------------
// TreatmentQueue — приоритетная очередь лечения поверх MedicalSystem.
//
// Порядок вызовов: enqueue() на каждого раненого, затем tick() каждый
// медицинский тик; cancel() при удалении/смерти пациента. size()/active()/
// peek() — только чтение.
// ---------------------------------------------------------------------------
class TreatmentQueue {
public:
  explicit TreatmentQueue(MedicalParams params = {}) noexcept;

  // Поставить пациента в очередь. false, если пациент уже в очереди, если
  // Body/Health == nullptr, patient == kNoEntity или wound вне Health::wounds.
  // duration/progress вычисляются здесь; повторный enqueue после завершения
  // или cancel() разрешён.
  bool enqueue(EntityId patient, Body* body, Health* health, TriagePriority priority, CareKind care,
               std::size_t wound, Tick queued = 0);

  // Убрать пациента из очереди. true, если он там был. Уход не применяется.
  bool cancel(EntityId patient);

  // Поставить в очередь самую срочную (по triage) рану пациента и подобрать
  // уход. false, если ставить нечего (нет Body/Health, нет ран, нужен только
  // уход за уже закрытой раной). Приоритет берётся из MedicalSystem::triage.
  bool enqueue_best(EntityId patient, Body* body, Health* health, Tick queued = 0);

  // Пересортировать активные задачи по свежему triage их Health. Задачи,
  // которым уход всё ещё нужен, сохраняются; порядок внутри приоритета
  // стабилен. Возвращает число задач, сменивших приоритет.
  std::size_t reprioritize();

  // Восстановить одну задачу из сохранения (sidecar v14). false и очередь не
  // меняется, если patient == kNoEntity, body/health == nullptr, care или
  // priority вне допустимых значений, wound >= health->wounds.size(),
  // remaining_s не конечен или вне [0, kMaxRestoredRemainingS], либо пациент
  // уже активен. duration = duration_for(care, wound, doctor_skill01),
  // progress = remaining_s (шкала того же навыка).
  bool restore(const TreatmentSaveEntry& entry, float doctor_skill01);

  // Пакетное восстановление: атомарно — любая невалидная запись или дубликат
  // пациента (в пакете либо уже активный) возвращает false и не меняет очередь.
  bool restore(std::span<const TreatmentSaveEntry> entries, float doctor_skill01);

  // Продвинуть голову очереди на dt_seconds. true, если хотя бы одна задача
  // завершилась и уход был применён. Остаток dt переносится на следующую
  // задачу, поэтому большой dt может завершить несколько задач за вызов.
  // `now` — номер тика, на котором применяется завершённый уход: он идёт в
  // Wound::created_tick severed-раны при ампутации (тик завершения операции,
  // а не task.queued; 0 — тик неизвестен).
  bool tick(float dt_seconds, float doctor_skill01, Tick now = 0);

  // Сколько задач ещё активно (без завершённых «дырок»).
  std::size_t size() const noexcept;

  bool active(EntityId patient) const noexcept;

  // Голова очереди или nullptr. Указатель валиден до следующей мутации.
  const TreatmentTask* peek() const noexcept;

  // Ранг приоритета: Immediate=3, Delayed=2, Minimal=1, Expectant=0.
  static int priority_rank(TriagePriority priority) noexcept;

  // Множитель времени от навыка: 2 - clamp01(skill01) в [1, 2].
  static float skill_multiplier(float skill01) noexcept;

  // Базовая длительность ухода при skill01 == 1. Зависит от CareKind и раны.
  static float base_duration(CareKind care, const Wound& wound) noexcept;

  // Итоговая длительность при заданном навыке: base * skill_multiplier().
  static float duration_for(CareKind care, const Wound& wound, float skill01) noexcept;

  // Уход по одной ране без Body: кровотечение -> бинт/давление (артерия),
  // иначе infection -> антисептик, иначе бинт как безопасный минимум.
  CareKind suggest_care(const Wound& wound) const noexcept;

  // То же, но с Body: если рана оставит шрам, предлагается дебридемент
  // (кроме случая, когда рана уже чистая и структурная — тогда Antiseptic).
  CareKind suggest_care(const Body& body, const Wound& wound) const;

private:
  static constexpr std::size_t kPriorityBuckets = 4;

  std::size_t front_bucket() const noexcept;
  void apply(const TreatmentTask& task, Tick now);
  static void normalize(std::vector<TreatmentTask>& bucket, std::size_t& head);

  MedicalSystem system_;
  std::array<std::vector<TreatmentTask>, kPriorityBuckets> buckets_{};
  std::array<std::size_t, kPriorityBuckets> heads_{};
};

} // namespace nd::medical
