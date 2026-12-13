#include "medical_system.hpp"

#include <algorithm>

#include "medical_detail.hpp"

namespace nd::medical {
namespace {

using detail::clamp01;
using detail::find_part;

// Общий проход ухода за кровотечением: bandage и pressure_dressing отличаются
// только долями закрытия. Боль повязка не снимает (обезболивание — отдельная
// механика, в контракте его нет).
TreatmentOutcome dress_wound(Health& health, std::size_t wound_index, float closure,
                             float arterial_closure, float min_bleeding) {
  TreatmentOutcome out;
  if (wound_index >= health.wounds.size()) {
    out.reject = CareReject::BadIndex;
    return out;
  }
  Wound& wound = health.wounds[wound_index];
  out.before = wound.bleeding;
  out.after = wound.bleeding;
  if (!(wound.bleeding > min_bleeding)) {
    out.reject = CareReject::NothingToDo;
    return out;
  }
  const float applied = wound.arterial ? arterial_closure : closure;
  const float remaining = wound.bleeding * (1.0f - applied);
  wound.bleeding = remaining > min_bleeding ? remaining : 0.0f;
  out.applied = true;
  out.wounds_treated = 1;
  out.after = wound.bleeding;
  return out;
}

} // namespace

TriageResult MedicalSystem::triage(const Body& body, const Health& health) const {
  TriageResult out;

  float total_bleeding = 0.0f;
  float worst_infection = 0.0f;
  float worst_severity = 0.0f;
  bool any_severed = false;

  for (std::size_t i = 0; i < health.wounds.size(); ++i) {
    const Wound& wound = health.wounds[i];
    total_bleeding += wound.bleeding;
    if (wound.infection > worst_infection) {
      worst_infection = wound.infection;
    }
    if (wound.size > 0.0f || wound.bleeding > 0.0f) {
      ++out.open_wounds;
    }
    if (wound.severed) {
      any_severed = true;
    }
    if (wound.bleeding >= params_.triage_immediate_bleeding ||
        (wound.arterial && wound.bleeding > params_.min_bleeding)) {
      ++out.critical_wounds;
    }

    // Срочность раны: 1.0 == немедленная очередь по кровотечению.
    float severity = wound.bleeding / std::max(params_.triage_immediate_bleeding, 1.0e-6f);
    severity += wound.infection * 1.5f;
    severity += wound.pain * 0.5f;
    if (wound.arterial) {
      severity *= 2.0f;
    }
    if (wound.severed) {
      severity += 1.0f;
    }
    if (severity > worst_severity) {
      worst_severity = severity;
      out.worst_wound = i;
    }
  }

  const float blood = clamp01(health.blood);
  out.score = clamp01((1.0f - blood) + clamp01(health.shock) + 4.0f * total_bleeding +
                      0.3f * worst_infection);

  const bool dying = death_cause(body, health) != DeathCause::None;
  const bool expectant =
      dying || health.shock >= params_.triage_expectant_shock ||
      (health.blood <= params_.triage_expectant_blood && total_bleeding > params_.min_bleeding);

  if (expectant) {
    out.priority = TriagePriority::Expectant;
  } else if (total_bleeding >= params_.triage_immediate_bleeding ||
             health.blood <= params_.triage_immediate_blood ||
             health.shock >= params_.triage_immediate_shock || out.critical_wounds > 0) {
    out.priority = TriagePriority::Immediate;
  } else if (total_bleeding >= params_.triage_delayed_bleeding ||
             worst_infection >= params_.triage_delayed_infection ||
             health.pain >= params_.triage_delayed_pain || any_severed) {
    out.priority = TriagePriority::Delayed;
  } else {
    out.priority = TriagePriority::Minimal;
  }
  return out;
}

TreatmentOutcome MedicalSystem::bandage(Health& health, std::size_t wound_index) const {
  return dress_wound(health, wound_index, params_.bandage_closure, params_.bandage_arterial_closure,
                     params_.min_bleeding);
}

TreatmentOutcome MedicalSystem::pressure_dressing(Health& health, std::size_t wound_index) const {
  return dress_wound(health, wound_index, params_.pressure_closure,
                     params_.pressure_arterial_closure, params_.min_bleeding);
}

TreatmentOutcome MedicalSystem::tourniquet(Health& health, BodyPartId part) const {
  TreatmentOutcome out;
  bool part_seen = part == kAllBodyParts;
  bool any_bleeding = false;
  for (Wound& wound : health.wounds) {
    if (part != kAllBodyParts && wound.part != part) {
      continue;
    }
    part_seen = true;
    if (!(wound.bleeding > params_.min_bleeding)) {
      continue;
    }
    any_bleeding = true;
    out.before += wound.bleeding;
    wound.bleeding = 0.0f;
    wound.pain = clamp01(wound.pain + params_.tourniquet_pain_add);
    ++out.wounds_treated;
  }
  if (!part_seen) {
    out.reject = CareReject::BadPart;
    out.before = 0.0f;
    return out;
  }
  if (!any_bleeding) {
    out.reject = CareReject::NothingToDo;
    out.before = 0.0f;
    return out;
  }
  out.applied = true;
  out.after = 0.0f;
  return out;
}

TreatmentOutcome MedicalSystem::antiseptic(Health& health, std::size_t wound_index) const {
  TreatmentOutcome out;
  if (wound_index >= health.wounds.size()) {
    out.reject = CareReject::BadIndex;
    return out;
  }
  Wound& wound = health.wounds[wound_index];
  out.before = wound.infection;
  out.after = wound.infection;
  if (!(wound.infection > params_.antiseptic_min_infection)) {
    out.reject = CareReject::NothingToDo;
    return out;
  }
  const float effectiveness = params_.antiseptic_efficacy * (1.0f - 0.5f * clamp01(health.grime));
  wound.infection = clamp01(wound.infection * (1.0f - effectiveness));
  out.applied = true;
  out.wounds_treated = 1;
  out.after = wound.infection;
  return out;
}

bool MedicalSystem::has_embedded_shard(const Body& body, const Wound& wound) const {
  if (wound.severed) {
    return false;
  }
  if (wound.type != WoundType::Gunshot && wound.type != WoundType::Explosive &&
      wound.type != WoundType::Stab) {
    return false;
  }
  const BodyPart* part = find_part(body, wound.part);
  if (part == nullptr) {
    return false;
  }
  const float size = part->size > 0.0f ? part->size : 1.0f;
  return wound.depth >= size * params_.shard_depth_fraction;
}

bool MedicalSystem::is_internal_bleeding(const Wound& wound) const {
  return !wound.severed && wound.arterial && wound.bleeding > params_.min_bleeding;
}

SurgeryOutcome MedicalSystem::extract_shard(const Body& body, Health& health,
                                            std::size_t wound_index) const {
  SurgeryOutcome out;
  if (wound_index >= health.wounds.size()) {
    out.reject = SurgeryReject::BadIndex;
    return out;
  }
  out.wound_index = wound_index;
  Wound& wound = health.wounds[wound_index];
  const BodyPart* part = find_part(body, wound.part);
  if (part == nullptr) {
    out.reject = SurgeryReject::NoPart;
    return out;
  }
  if (wound.severed) {
    out.reject = SurgeryReject::Severed;
    return out;
  }
  if (!has_embedded_shard(body, wound)) {
    out.reject = SurgeryReject::NoShard;
    return out;
  }

  out.bleeding_before = wound.bleeding;
  out.depth_before = wound.depth;
  const float size = part->size > 0.0f ? part->size : 1.0f;
  wound.depth = std::min(wound.depth, size * params_.surgery_residual_depth_fraction);
  const float remaining = wound.bleeding * (1.0f - params_.shard_bleeding_removed);
  wound.bleeding = remaining > params_.min_bleeding ? remaining : 0.0f;
  wound.infection = clamp01(wound.infection * (1.0f - params_.surgery_infection_relief));
  wound.pain = clamp01(wound.pain * params_.surgery_pain_relief);
  out.depth_after = wound.depth;
  out.bleeding_after = wound.bleeding;
  out.performed = true;
  return out;
}

SurgeryOutcome MedicalSystem::stop_internal_bleeding(const Body& body, Health& health,
                                                     std::size_t wound_index) const {
  SurgeryOutcome out;
  if (wound_index >= health.wounds.size()) {
    out.reject = SurgeryReject::BadIndex;
    return out;
  }
  out.wound_index = wound_index;
  Wound& wound = health.wounds[wound_index];
  if (find_part(body, wound.part) == nullptr) {
    out.reject = SurgeryReject::NoPart;
    return out;
  }
  if (wound.severed) {
    out.reject = SurgeryReject::Severed;
    return out;
  }
  if (!is_internal_bleeding(wound)) {
    out.reject = SurgeryReject::NoInternalBleeding;
    return out;
  }

  out.bleeding_before = wound.bleeding;
  out.depth_before = wound.depth;
  const float remaining = wound.bleeding * params_.internal_bleeding_remaining;
  wound.bleeding = remaining > params_.min_bleeding ? remaining : 0.0f;
  wound.arterial = false;
  wound.pain = clamp01(wound.pain * params_.surgery_pain_relief);
  out.cleared_arterial = true;
  out.bleeding_after = wound.bleeding;
  out.depth_after = wound.depth;
  out.performed = true;
  return out;
}

} // namespace nd::medical
