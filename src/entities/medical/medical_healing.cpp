#include "medical_system.hpp"

#include "medical_detail.hpp"

namespace nd::medical {

HealingReport MedicalSystem::tick(const Body& body, Health& health, float dt) const {
  HealingReport report;
  if (dt > 0.0f) {
    // Всё, что не зависит от раны, считается один раз: тик — горячий путь
    // (1000 тел × 8 ран), лишние clamp01/функции на рану не нужны.
    const float clot_keep = 1.0f - detail::clamp01(params_.natural_clot_per_s * dt);
    const float pain_keep = 1.0f - detail::clamp01(params_.pain_recovery_per_s * dt);
    const float size_step = params_.heal_size_m_per_s * dt;
    const float depth_step = params_.heal_depth_m_per_s * dt;
    const float growth_step =
        params_.infection_growth_per_s * dt * (1.0f + 2.0f * detail::clamp01(health.grime));
    const float healing_base = 0.5f + 0.5f * detail::clamp01(health.blood);

    float total_bleeding = 0.0f;
    float total_pain = 0.0f;
    for (Wound& wound : health.wounds) {
      if (wound.bleeding > 0.0f) {
        wound.bleeding *= clot_keep;
        if (wound.bleeding <= params_.min_bleeding) {
          wound.bleeding = 0.0f;
        } else {
          ++report.wounds_clotted;
        }
      }
      total_bleeding += wound.bleeding;

      // Заживление идёт только у неотделённой раны; инфекция тормозит его,
      // кровопотеря — тоже (0.5 при blood == 0, 1.0 при blood == 1).
      const float open = 1.0f - wound.infection;
      const float healing = (open > 0.0f ? open : 0.0f) * healing_base;
      if (!wound.severed) {
        if (wound.size > 0.0f) {
          wound.size -= size_step * healing;
          if (!(wound.size > params_.closed_wound_size_m)) { // <= и NaN
            wound.size = 0.0f;
            ++report.wounds_closed;
          } else {
            ++report.wounds_healed;
          }
        }
        if (wound.depth > 0.0f) {
          wound.depth -= depth_step * healing;
          if (!(wound.depth > 0.0f)) {
            wound.depth = 0.0f;
          }
        }
      }

      // Без лечения infection растёт; грязь тела ускоряет рост.
      if (wound.infection > 0.0f && wound.infection < 1.0f) {
        const float grown = wound.infection + growth_step;
        wound.infection = grown < 1.0f ? grown : 1.0f;
        ++report.infections_grew;
      }
      if (wound.pain > 0.0f) {
        wound.pain *= pain_keep;
      }
      total_pain += wound.pain;
    }

    if (params_.advance_blood_loss && total_bleeding > 0.0f && health.blood > 0.0f) {
      const float loss = total_bleeding * dt;
      if (loss >= health.blood) {
        report.blood_lost = health.blood;
        health.blood = 0.0f;
      } else {
        report.blood_lost = loss;
        health.blood -= loss;
      }
    }
    health.pain = total_pain < 1.0f ? total_pain : 1.0f;
  }

  report.cause = death_cause(body, health);
  report.dead = report.cause != DeathCause::None;
  return report;
}

DeathCause MedicalSystem::death_cause(const Body& body, const Health& health) const {
  if (health.blood <= params_.blood_death_threshold) {
    return DeathCause::BloodLoss;
  }
  if (health.shock >= params_.shock_death) {
    return DeathCause::Shock;
  }

  float worst_infection = 0.0f;
  for (const Wound& wound : health.wounds) {
    if (wound.infection > worst_infection) {
      worst_infection = wound.infection;
    }
  }
  if (worst_infection >= params_.sepsis_infection) {
    return DeathCause::Sepsis;
  }

  for (const BodyPart& part : body.parts) {
    if (!part.vital) {
      continue;
    }
    if (!detail::part_layers_destroyed(part, health, params_.vital_destroyed_integrity)) {
      continue;
    }
    if (params_.speech_marks_brain &&
        (part.functions & detail::function_bit(BodyFunction::Speech)) != 0) {
      return DeathCause::Brain;
    }
    return DeathCause::VitalOrgan;
  }
  return DeathCause::None;
}

} // namespace nd::medical
