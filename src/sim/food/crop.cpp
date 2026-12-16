// src/sim/food/crop.cpp — модель грядки: рост, засуха, мороз, урожай
// (M28-FOOD-02).
//
// Зона: src/sim/food/** (AGENTS.md §2). Контракты: include/contracts/core.hpp.
//
// Ключевые правила:
//   * порядок проверок в tick_crop() фиксирован: пустая/мёртвая грядка →
//     мороз → созревание → засуха → плодородие → рост;
//   * growth всегда лежит в 0..1; вниз его двигает только засуха, и упор в 0
//     означает гибель, поэтому отрицательного роста не бывает;
//   * mature ставится один раз — на шаге, где growth дошёл до 1; созревшая
//     культура больше не растёт и ждёт harvest_crop();
//   * мороз убивает на любой стадии, включая созревшую: с мёртвой грядки
//     урожая нет;
//   * harvest_crop() отдаёт урожай ровно один раз и возвращает грядку в
//     состояние «не посеяно» (planted_tick = 0).
//
// Детерминизм: нет глобального состояния, нет выделения памяти, нет ветвлений
// по платформе. Вход санитизируется (NaN/отрицательные значения не протекают
// в состояние), поэтому одинаковый вход даёт одинаковый выход.

#include "crop.hpp"

#include <cmath>

namespace nd {

namespace {

// Нормализованный вход погоды/почвы: мусор (NaN, бесконечность, минус) — 0,
// значения выше единицы зажимаются, чтобы множители не разгоняли рост.
float clamp_unit(float value) noexcept {
  if (!std::isfinite(value) || value <= 0.0f) {
    return 0.0f;
  }
  return value >= 1.0f ? 1.0f : value;
}

bool finite_positive(float value) noexcept {
  return value > 0.0f && std::isfinite(value);
}

} // namespace

CropKind normalize_crop_kind(CropKind kind) noexcept {
  switch (kind) {
  case CropKind::Grain:
  case CropKind::Vegetable:
    return kind;
  default:
    return CropKind::Grain;
  }
}

CropProfile crop_profile(CropKind kind) noexcept {
  CropProfile profile;
  switch (kind) {
  case CropKind::Vegetable:
    profile.kind = CropKind::Vegetable;
    profile.growth_per_day = 0.50f;
    profile.harvest_amount = 3;
    profile.shelf_life_days = kFreshShelfLifeDays;
    profile.bucket = FoodBucket::Fresh;
    return profile;
  case CropKind::Grain:
  default:
    profile.kind = CropKind::Grain;
    profile.growth_per_day = 0.35f;
    profile.harvest_amount = 3;
    profile.shelf_life_days = kStoredShelfLifeDays;
    profile.bucket = FoodBucket::Stored;
    return profile;
  }
}

CropParams crop_params(CropKind kind) noexcept {
  const CropProfile profile = crop_profile(kind);
  CropParams params;
  params.growth_per_day = profile.growth_per_day;
  params.harvest_amount = profile.harvest_amount;
  return params;
}

bool plant_crop(CropState& state, std::uint32_t tick) noexcept {
  if (tick == 0) {
    return false;
  }
  state.growth = 0.0f;
  state.mature = false;
  state.dead = false;
  state.planted_tick = tick;
  return true;
}

CropTickResult tick_crop(CropState& state, const CropClimate& climate, float game_days,
                         const CropParams& params) noexcept {
  CropTickResult result;
  if (!state.planted() || state.dead || !finite_positive(game_days)) {
    return result;
  }

  // 1. Мороз: культура гибнет целиком, урожая не будет.
  if (climate.temp_dk <= params.frost_temp_dk) {
    result.growth_delta = -state.growth;
    state.growth = 0.0f;
    state.mature = false;
    state.dead = true;
    result.died = true;
    return result;
  }

  // 2. Созревшая культура ждёт сбора: не растёт и засуху переживает.
  if (state.mature) {
    return result;
  }

  const float water = clamp_unit(climate.water);
  const float soil = clamp_unit(climate.soil);
  const float weather = clamp_unit(climate.weather_growth_mult);

  // 3. Засуха: урон пропорционален времени, гибель — когда рост кончился.
  if (water < params.water_min) {
    const float drought = finite_positive(params.drought_damage) ? params.drought_damage : 0.0f;
    const float damage = drought * game_days;
    const float before = state.growth;
    if (before - damage <= 0.0f) {
      state.growth = 0.0f;
      state.dead = true;
      result.growth_delta = -before;
      result.died = true;
      return result;
    }
    state.growth = before - damage;
    result.growth_delta = -damage;
    return result;
  }

  // 4. Бесплодная почва: вода есть, роста нет.
  if (soil < params.soil_min) {
    return result;
  }

  // 5. Рост: качество воды и почвы задаёт долю от номинала, погода — множитель.
  const float per_day = finite_positive(params.growth_per_day) ? params.growth_per_day : 0.0f;
  const float rate = per_day * water * soil * weather;
  if (!(rate > 0.0f)) {
    return result;
  }

  const float before = state.growth;
  float grown = before + rate * game_days;
  if (grown >= 1.0f) {
    grown = 1.0f;
  }
  state.growth = grown;
  result.growth_delta = grown - before;
  if (grown >= 1.0f) {
    state.mature = true;
    result.matured = true;
  }
  return result;
}

std::uint32_t harvest_crop(CropState& state, const CropParams& params) noexcept {
  if (state.dead || !state.mature) {
    return 0;
  }
  const std::uint32_t amount = params.harvest_amount;
  state.growth = 0.0f;
  state.mature = false;
  state.dead = false;
  state.planted_tick = 0;
  return amount;
}

} // namespace nd
