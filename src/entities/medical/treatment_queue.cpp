#include "treatment_queue.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

#include "medical_detail.hpp"

namespace nd::medical {
namespace {

// Базовое время ухода при skill01 == 1, секунды. Значения выбраны так, чтобы
// жгут был самым быстрым, а давящая повязка — самым долгим из «кровяных».
constexpr float kBandageBaseSeconds = 4.0f;
constexpr float kPressureBaseSeconds = 7.0f;
constexpr float kTourniquetBaseSeconds = 2.0f;
constexpr float kAntisepticBaseSeconds = 5.0f;
constexpr float kDebrideBaseSeconds = 9.0f;
constexpr float kAmputationBaseSeconds = 12.0f;

// Кровотечение 0.02 (2 % объёма крови в секунду) считаем «тяжёлым»: фактор
// раны упирается в верхнюю границу. Меньшие раны лечатся быстрее.
constexpr float kBleedingReference = 0.02f;

using detail::clamp01;

float bleeding_factor(const Wound& wound) noexcept {
  return 0.5f + 2.0f * clamp01(wound.bleeding / kBleedingReference);
}

float infection_factor(const Wound& wound) noexcept {
  return 0.5f + 1.5f * clamp01(wound.infection);
}

bool valid_save_entry(const TreatmentSaveEntry& entry) noexcept {
  if (entry.patient == kNoEntity || entry.body == nullptr || entry.health == nullptr) {
    return false;
  }
  if (static_cast<std::uint8_t>(entry.care) >= kCareKindCount ||
      static_cast<std::uint8_t>(entry.priority) >= kTriagePriorityCount) {
    return false;
  }
  if (entry.wound >= entry.health->wounds.size()) {
    return false;
  }
  if (!std::isfinite(entry.remaining_s) || entry.remaining_s < 0.0f ||
      entry.remaining_s > kMaxRestoredRemainingS) {
    return false;
  }
  return true;
}

} // namespace

TreatmentQueue::TreatmentQueue(MedicalParams params) noexcept : system_(params) {}

int TreatmentQueue::priority_rank(TriagePriority priority) noexcept {
  switch (priority) {
  case TriagePriority::Immediate:
    return 3;
  case TriagePriority::Delayed:
    return 2;
  case TriagePriority::Minimal:
    return 1;
  case TriagePriority::Expectant:
    return 0;
  }
  return 0;
}

float TreatmentQueue::skill_multiplier(float skill01) noexcept {
  return 2.0f - clamp01(skill01);
}

float TreatmentQueue::base_duration(CareKind care, const Wound& wound) noexcept {
  switch (care) {
  case CareKind::Bandage:
    return kBandageBaseSeconds * bleeding_factor(wound);
  case CareKind::PressureDressing:
    return kPressureBaseSeconds * bleeding_factor(wound);
  case CareKind::Tourniquet:
    return kTourniquetBaseSeconds * bleeding_factor(wound);
  case CareKind::Antiseptic:
    return kAntisepticBaseSeconds * infection_factor(wound);
  case CareKind::Debride:
    return kDebrideBaseSeconds * infection_factor(wound);
  case CareKind::Amputation:
    return kAmputationBaseSeconds * bleeding_factor(wound);
  }
  return kBandageBaseSeconds;
}

float TreatmentQueue::duration_for(CareKind care, const Wound& wound, float skill01) noexcept {
  return base_duration(care, wound) * skill_multiplier(skill01);
}

CareKind TreatmentQueue::suggest_care(const Wound& wound) const noexcept {
  const MedicalParams& params = system_.params();
  if (wound.severed) {
    return CareKind::Antiseptic; // культя: остаётся только чистота
  }
  if (wound.bleeding > params.min_bleeding) {
    return wound.arterial ? CareKind::PressureDressing : CareKind::Bandage;
  }
  if (wound.infection > params.antiseptic_min_infection) {
    return CareKind::Antiseptic;
  }
  return CareKind::Bandage;
}

CareKind TreatmentQueue::suggest_care(const Body& body, const Wound& wound) const {
  const CareKind care = suggest_care(wound);
  if (wound.severed || wound.bleeding > system_.params().min_bleeding) {
    return care; // сначала останавливаем кровь, шрам подождёт
  }
  const ScarRisk risk = system_.scar_risk(body, wound);
  if (risk.likely && !risk.structural) {
    return CareKind::Debride; // рана заживёт шрамом, если не иссечь её
  }
  return care;
}

bool TreatmentQueue::enqueue(EntityId patient, Body* body, Health* health, TriagePriority priority,
                             CareKind care, std::size_t wound, Tick queued) {
  if (patient == kNoEntity || body == nullptr || health == nullptr) {
    return false;
  }
  if (active(patient)) {
    return false;
  }
  if (wound >= health->wounds.size()) {
    return false;
  }

  TreatmentTask task;
  task.patient = patient;
  task.body = body;
  task.health = health;
  task.priority = priority;
  task.care = care;
  task.wound = wound;
  task.duration = base_duration(care, health->wounds[wound]);
  task.progress = task.duration;
  task.queued = queued;

  const std::size_t bucket = static_cast<std::size_t>(priority_rank(priority));
  buckets_[bucket].push_back(task);
  return true;
}

bool TreatmentQueue::enqueue_best(EntityId patient, Body* body, Health* health, Tick queued) {
  if (patient == kNoEntity || body == nullptr || health == nullptr) {
    return false;
  }
  const MedicalParams& params = system_.params();

  // Самая срочная рана, которой реально нужен уход. Боль сама по себе уходом
  // не снимается (это administer(Painkiller)), поэтому её не считаем поводом.
  std::size_t best = kNoWoundIndex;
  float best_score = 0.0f;
  for (std::size_t i = 0; i < health->wounds.size(); ++i) {
    const Wound& wound = health->wounds[i];
    if (wound.severed) {
      continue;
    }
    const ScarRisk risk = system_.scar_risk(*body, wound);
    const bool needs = wound.bleeding > params.min_bleeding ||
                       wound.infection > params.antiseptic_min_infection || risk.likely;
    if (!needs) {
      continue;
    }
    float score = wound.bleeding / std::max(params.triage_immediate_bleeding, 1.0e-6f);
    score += 1.5f * wound.infection + 0.5f * wound.pain;
    if (wound.arterial) {
      score += 1.0f;
    }
    if (risk.likely) {
      score += 0.25f; // шрам — тоже повод не откладывать
    }
    if (score > best_score) {
      best_score = score;
      best = i;
    }
  }
  if (best == kNoWoundIndex) {
    return false;
  }

  const TriagePriority priority = system_.triage(*body, *health).priority;
  const CareKind care = suggest_care(*body, health->wounds[best]);
  return enqueue(patient, body, health, priority, care, best, queued);
}

bool TreatmentQueue::cancel(EntityId patient) {
  for (std::size_t b = 0; b < kPriorityBuckets; ++b) {
    std::vector<TreatmentTask>& bucket = buckets_[b];
    for (std::size_t i = heads_[b]; i < bucket.size(); ++i) {
      if (bucket[i].patient != patient) {
        continue;
      }
      bucket.erase(bucket.begin() + static_cast<std::ptrdiff_t>(i));
      normalize(bucket, heads_[b]);
      return true;
    }
  }
  return false;
}

std::size_t TreatmentQueue::reprioritize() {
  std::array<std::vector<TreatmentTask>, kPriorityBuckets> next;
  std::size_t moved = 0;
  for (std::size_t b = 0; b < kPriorityBuckets; ++b) {
    std::vector<TreatmentTask>& bucket = buckets_[b];
    for (std::size_t i = heads_[b]; i < bucket.size(); ++i) {
      TreatmentTask task = bucket[i];
      if (task.body != nullptr && task.health != nullptr) {
        const TriagePriority fresh = system_.triage(*task.body, *task.health).priority;
        if (fresh != task.priority) {
          task.priority = fresh;
          ++moved;
        }
      }
      next[static_cast<std::size_t>(priority_rank(task.priority))].push_back(std::move(task));
    }
  }
  for (std::size_t b = 0; b < kPriorityBuckets; ++b) {
    buckets_[b] = std::move(next[b]);
    heads_[b] = 0;
  }
  return moved;
}

bool TreatmentQueue::restore(const TreatmentSaveEntry& entry, float doctor_skill01) {
  return restore(std::span<const TreatmentSaveEntry>(&entry, 1), doctor_skill01);
}

bool TreatmentQueue::restore(std::span<const TreatmentSaveEntry> entries, float doctor_skill01) {
  // Сначала проверяем весь пакет: при ошибке очередь остаётся нетронутой
  // (main обязан отвергнуть весь sidecar, а не применять его частично).
  for (std::size_t i = 0; i < entries.size(); ++i) {
    const TreatmentSaveEntry& entry = entries[i];
    if (!valid_save_entry(entry) || active(entry.patient)) {
      return false;
    }
    // remaining_s хранится в шкале переданного doctor_skill01: значение больше
    // полной длительности текущей задачи — битый/чужешкальный sidecar.
    const float duration =
        duration_for(entry.care, entry.health->wounds[entry.wound], doctor_skill01);
    if (!(duration > 0.0f) || entry.remaining_s > duration + 1e-3f) {
      return false;
    }
    for (std::size_t j = 0; j < i; ++j) {
      if (entries[j].patient == entry.patient) {
        return false;
      }
    }
  }

  for (const TreatmentSaveEntry& entry : entries) {
    TreatmentTask task;
    task.patient = entry.patient;
    task.body = entry.body;
    task.health = entry.health;
    task.priority = entry.priority;
    task.care = entry.care;
    task.wound = entry.wound;
    task.duration = duration_for(entry.care, entry.health->wounds[entry.wound], doctor_skill01);
    task.progress = entry.remaining_s;
    task.queued = entry.queued;
    const std::size_t bucket = static_cast<std::size_t>(priority_rank(entry.priority));
    buckets_[bucket].push_back(task);
  }
  return true;
}

bool TreatmentQueue::tick(float dt_seconds, float doctor_skill01, Tick now) {
  if (!(dt_seconds > 0.0f)) {
    return false;
  }

  // duration пересчитывается под навык с сохранением доли прогресса, поэтому
  // skill 0 удваивает и duration, и оставшееся время, skill 1 оставляет базу.
  const float multiplier = skill_multiplier(doctor_skill01);
  float remaining = dt_seconds;
  bool completed = false;

  while (remaining > 0.0f) {
    const std::size_t b = front_bucket();
    if (b >= kPriorityBuckets) {
      break;
    }
    std::vector<TreatmentTask>& bucket = buckets_[b];
    std::size_t& head = heads_[b];
    TreatmentTask& task = bucket[head];

    // Пациент исчез (владелец обнулил указатели) — слот освобождается без
    // применения ухода.
    if (task.patient == kNoEntity || task.body == nullptr || task.health == nullptr) {
      ++head;
      normalize(bucket, head);
      continue;
    }

    // Защита от задачи с нулевым/отрицательным прогрессом: завершаем сразу.
    if (!(task.progress > 0.0f)) {
      apply(task, now);
      ++head;
      normalize(bucket, head);
      completed = true;
      continue;
    }

    // Текущий навык мог смениться: сохраняем пройденную долю, меняя шкалу.
    if (task.wound < task.health->wounds.size()) {
      const float scaled = base_duration(task.care, task.health->wounds[task.wound]) * multiplier;
      if (scaled != task.duration && task.duration > 0.0f) {
        const float remaining_fraction = task.progress / task.duration;
        task.duration = scaled;
        task.progress = scaled * remaining_fraction;
      }
    }

    if (remaining < task.progress) {
      task.progress -= remaining;
      remaining = 0.0f;
      break;
    }

    remaining -= task.progress;
    task.progress = 0.0f;
    apply(task, now);
    ++head;
    normalize(bucket, head);
    completed = true;
  }

  return completed;
}

std::size_t TreatmentQueue::size() const noexcept {
  std::size_t total = 0;
  for (std::size_t b = 0; b < kPriorityBuckets; ++b) {
    total += buckets_[b].size() - heads_[b];
  }
  return total;
}

bool TreatmentQueue::active(EntityId patient) const noexcept {
  for (std::size_t b = 0; b < kPriorityBuckets; ++b) {
    const std::vector<TreatmentTask>& bucket = buckets_[b];
    for (std::size_t i = heads_[b]; i < bucket.size(); ++i) {
      if (bucket[i].patient == patient) {
        return true;
      }
    }
  }
  return false;
}

const TreatmentTask* TreatmentQueue::peek() const noexcept {
  const std::size_t b = front_bucket();
  if (b >= kPriorityBuckets) {
    return nullptr;
  }
  return &buckets_[b][heads_[b]];
}

std::size_t TreatmentQueue::front_bucket() const noexcept {
  for (std::size_t i = kPriorityBuckets; i > 0; --i) {
    const std::size_t b = i - 1;
    if (heads_[b] < buckets_[b].size()) {
      return b;
    }
  }
  return kPriorityBuckets;
}

void TreatmentQueue::apply(const TreatmentTask& task, Tick now) {
  if (task.health == nullptr) {
    return;
  }
  Health& health = *task.health;
  if (task.wound >= health.wounds.size()) {
    return; // рана исчезла, пока лечили: задачу просто выбрасываем
  }

  switch (task.care) {
  case CareKind::Bandage:
    system_.bandage(health, task.wound);
    break;
  case CareKind::PressureDressing:
    system_.pressure_dressing(health, task.wound);
    break;
  case CareKind::Tourniquet:
    // Жгут ставится на часть раны, как и в MedicalSystem.
    system_.tourniquet(health, health.wounds[task.wound].part);
    break;
  case CareKind::Antiseptic:
    system_.antiseptic(health, task.wound);
    break;
  case CareKind::Debride:
    system_.debride(*task.body, health, task.wound);
    break;
  case CareKind::Amputation:
    // created_tick severed-раны — тик завершения операции (now), а не
    // task.queued: рана появляется именно сейчас.
    system_.amputate(*task.body, health, health.wounds[task.wound].part, now);
    break;
  }
}

void TreatmentQueue::normalize(std::vector<TreatmentTask>& bucket, std::size_t& head) {
  if (head >= bucket.size()) {
    bucket.clear();
    head = 0;
    return;
  }
  // Завершённые задачи копятся в префиксе. Уплотняем редко, чтобы tick()
  // оставался O(1) на задачу, а память не росла бесконечно.
  if (head > 64 && head * 2 >= bucket.size()) {
    bucket.erase(bucket.begin(), bucket.begin() + static_cast<std::ptrdiff_t>(head));
    head = 0;
  }
}

} // namespace nd::medical
