#include "medical_system.hpp"

#include <algorithm>

#include "medical_detail.hpp"

namespace nd::medical {

HealingReport MedicalSystem::tick(const Body& body, Health& health, float dt) const {
  HealingReport report;
  report.temperature_dk = health.temperature_dk;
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
    float worst_infection = 0.0f;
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
      if (wound.infection > 0.0f) {
        ++report.infected_wounds;
        if (wound.infection < 1.0f) {
          const float grown = wound.infection + growth_step;
          wound.infection = grown < 1.0f ? grown : 1.0f;
          ++report.infections_grew;
        }
      }
      if (wound.infection > worst_infection) {
        worst_infection = wound.infection;
      }
      if (wound.pain > 0.0f) {
        wound.pain *= pain_keep;
      }
      total_pain += wound.pain;
    }

    // Лихорадка (M46-MED-01): infection толкает температуру к fever_target_dk,
    // а спад infection возвращает её к норме. Медицина никогда не греет
    // остывшее тело: без лихорадки target не выше текущей температуры.
    //
    // Владение Health::temperature_dk: medical владеет только лихорадочным
    // диапазоном [kBodyTemperatureDk, fever_target_dk]. Значения выше
    // fever_target_dk (внешний перегрев от будущей термальной/средовой
    // системы) и ниже нормы (переохлаждение) тик не трогает — иначе
    // медицинский проход каждые 1/20 с сбивал бы тепловую травму к 3101.
    const float fever_threshold = detail::clamp01(params_.fever_infection_threshold);
    std::uint16_t target = kBodyTemperatureDk;
    if (worst_infection > fever_threshold) {
      const float span = 1.0f - fever_threshold;
      const float t =
          span > 0.0f ? detail::clamp01((worst_infection - fever_threshold) / span) : 1.0f;
      const float normal = static_cast<float>(kBodyTemperatureDk);
      const float fever_span = static_cast<float>(params_.fever_target_dk) - normal;
      const float fever = normal + t * (fever_span > 0.0f ? fever_span : 0.0f);
      target = static_cast<std::uint16_t>(fever);
    } else if (health.temperature_dk < kBodyTemperatureDk) {
      target = health.temperature_dk;
    }

    const std::uint16_t fever_ceiling =
        params_.fever_target_dk > kBodyTemperatureDk ? params_.fever_target_dk : kBodyTemperatureDk;
    // Владение температурой (D-004/D-015, ADR-0017): medical пишет только
    // внутри лихорадочного диапазона [kBodyTemperatureDk, fever_ceiling].
    // Внешний перегрев (> fever_ceiling) и переохлаждение (< kBodyTemperatureDk)
    // медицинский тик читает, но не меняет — это зона будущей термальной
    // системы. Даже инфекция не поднимает температуру из переохлаждения.
    const bool external_overheat = health.temperature_dk > fever_ceiling;
    const bool external_below_normal = health.temperature_dk < kBodyTemperatureDk;
    const bool temperature_owned = !external_overheat && !external_below_normal;
    // M47-MED-FOLLOWUP: температура — целое число dK, поэтому шаг лихорадки
    // квантуется до целых dK за тик честно: скорость задана в dK/с, а при
    // 20 Гц (kBaseTickHz) дефолтные 20 dK/с дают ровно 1 dK/тик. Дробный
    // остаток < 1 dK/тик не накапливается (в контрактном Health нет поля-
    // накопителя), поэтому параметры задаются кратными частоте тика; шаг
    // не подменяется принудительной единицей (прежний `step < 1 -> 1`
    // превращал 5 dK/с в 20 dK/с и делал динамику зависимой от частоты).
    if (temperature_owned && health.temperature_dk < target) {
      const int diff = static_cast<int>(target) - static_cast<int>(health.temperature_dk);
      const float step_f =
          params_.fever_rise_per_s * dt > 0.0f ? params_.fever_rise_per_s * dt : 0.0f;
      const int step = step_f >= static_cast<float>(diff) ? diff : static_cast<int>(step_f);
      health.temperature_dk = static_cast<std::uint16_t>(health.temperature_dk + step);
    } else if (temperature_owned && health.temperature_dk > target) {
      const int diff = static_cast<int>(health.temperature_dk) - static_cast<int>(target);
      const float step_f =
          params_.fever_fall_per_s * dt > 0.0f ? params_.fever_fall_per_s * dt : 0.0f;
      const int step = step_f >= static_cast<float>(diff) ? diff : static_cast<int>(step_f);
      health.temperature_dk = static_cast<std::uint16_t>(health.temperature_dk - step);
    }
    report.feverish = health.temperature_dk > kBodyTemperatureDk;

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

  report.temperature_dk = health.temperature_dk;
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
    if (!detail::part_layers_destroyed(body, part, health, params_.vital_destroyed_integrity)) {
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
