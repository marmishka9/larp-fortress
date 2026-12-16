#pragma once

// ---------------------------------------------------------------------------
// src/sim/food/crop.hpp — модель грядки: рост, засуха, мороз, урожай
// (M28-FOOD-02).
//
// Зона: src/sim/food/** (AGENTS.md §2). Контракты: include/contracts/core.hpp
// (kRoomTemperatureDk, единицы деци-кельвина), include/contracts/data.hpp
// (DefId культур), include/contracts/world.hpp (Tile::temperature_dk — та же
// единица). Модуль не владеет миром и ECS: наружу отдаются только значения.
//
// Единицы:
//   * CropState::growth — доля роста 0..1, 1.0 = культура созрела;
//   * CropClimate::water/soil — нормализованные запасы 0..1 (1 = идеал);
//   * CropClimate::temp_dk — температура в деци-кельвинах: 0 °C = 2732,
//     комнатные 20 °C = kRoomTemperatureDk (2932);
//   * CropClimate::weather_growth_mult — множитель роста от погоды, 1 = норма,
//     0 = рост стоит (засуха, буря, ночь);
//   * CropParams::growth_per_day — прирост growth за игровые сутки при идеале;
//   * CropParams::drought_damage — урон growth за игровые сутки засухи;
//   * game_days — прошедшие игровые сутки, дробные (тик может быть < суток).
//
// Модель (порядок проверок фиксирован, см. crop.cpp):
//   1) непосеянная (planted_tick == 0) и мёртвая грядка не меняются;
//   2) мороз (temp_dk <= frost_temp_dk) убивает культуру на любой стадии;
//   3) созревшая культура ждёт сбора: не растёт и не получает урон от засухи;
//   4) засуха (water < water_min) отнимает drought_damage за сутки и убивает
//      культуру, когда growth упирается в 0;
//   5) на бесплодной почве (soil < soil_min) роста нет;
//   6) иначе growth += growth_per_day * water * soil * weather * game_days
//      с зажимом в 0..1; при достижении 1 культура помечается созревшей.
//
// Детерминизм: глобального состояния нет, память не выделяется, функции
// чистые по отношению к аргументам — одинаковый вход даёт одинаковый выход.
// ---------------------------------------------------------------------------

#include <cstdint>

#include "contracts/core.hpp"
#include "food.hpp"

namespace nd {

// Параметры культуры. Значения по умолчанию — «средняя» культура: 10 игровых
// суток до созревания в идеальных условиях, гибель от засухи за 4 суток,
// урожай 3 штуки.
struct CropParams {
  float growth_per_day = 0.1f;
  float water_min = 0.2f;        // ниже порога — засуха и урон
  float soil_min = 0.2f;         // ниже порога — роста нет
  float frost_temp_dk = 2732.0f; // 0.0 °C: <= — мороз, культура гибнет
  float drought_damage = 0.25f;  // урон growth за игровые сутки засухи
  std::uint32_t harvest_amount = 3;
};

// --- Профили культур (M47-FOOD-01, D-012) ---------------------------------
// Вид культуры задаёт темп роста, урожай, срок хранения и ведро склада:
//   * Grain (пшеница/рожь) — growth_per_day 0.35, harvest 3, срок 180 суток,
//     ведро stored (медленнее, но не портится); выбор витрины по умолчанию;
//   * Vegetable (овощи/репа) — growth_per_day 0.50, harvest 3, срок 14 суток,
//     ведро fresh (+43% темпа, но склад свежего портится за 14 суток).
// Неизвестное/битое значение enum нормализуется в Grain.
enum class CropKind : std::uint8_t { Grain = 0, Vegetable = 1 };

struct CropProfile {
  CropKind kind = CropKind::Grain;
  float growth_per_day = 0.35f;
  std::uint32_t harvest_amount = 3;
  float shelf_life_days = 180.0f;
  FoodBucket bucket = FoodBucket::Stored;
};

// Неизвестный/битый kind -> Grain.
CropKind normalize_crop_kind(CropKind kind) noexcept;

// Профиль культуры; неизвестный/битый kind -> профиль Grain.
CropProfile crop_profile(CropKind kind) noexcept;

// Готовые CropParams (рост + урожай) из профиля культуры для tick_crop/
// harvest_crop; остальные параметры — значения CropParams по умолчанию.
CropParams crop_params(CropKind kind) noexcept;

// Условия на один шаг: почва, вода и погода текущего тайла/дня.
struct CropClimate {
  float water = 1.0f;
  float soil = 1.0f;
  float temp_dk = static_cast<float>(kRoomTemperatureDk);
  float weather_growth_mult = 1.0f;
};

// Состояние одной грядки. `planted_tick` — тик посева; 0 означает «не
// посеяно» (пустая грядка или только что собранная), поэтому tick_crop() для
// такого состояния ничего не делает, а после сбора нужен plant_crop().
struct CropState {
  float growth = 0.0f;
  bool mature = false;
  bool dead = false;
  std::uint32_t planted_tick = 0;

  bool planted() const noexcept {
    return planted_tick != 0;
  }
};

// Итог одного шага роста. `growth_delta` — изменение growth за шаг: > 0 рост,
// < 0 потеря (урон от засухи или гибель от мороза), 0 — шаг ничего не изменил.
// Флаги отмечают событие именно этого шага (созревание/гибель), а не текущее
// состояние грядки.
struct CropTickResult {
  float growth_delta = 0.0f;
  bool matured = false;
  bool died = false;
};

// Сажает культуру: growth = 0, mature/dead сброшены, planted_tick = tick.
// false (и никаких изменений), если tick == 0: 0 — признак «не посеяно».
bool plant_crop(CropState& state, std::uint32_t tick) noexcept;

// Один шаг роста за game_days игровых суток. game_days <= 0 или NaN — no-op,
// как и для пустой/мёртвой грядки. params по умолчанию — CropParams{}, поэтому
// рабочая форма вызова остаётся tick_crop(state, climate, days).
CropTickResult tick_crop(CropState& state, const CropClimate& climate, float game_days,
                         const CropParams& params = CropParams{}) noexcept;

// Собирает урожай созревшей культуры: возвращает params.harvest_amount ровно
// один раз и сбрасывает грядку в «не посеяно» (growth = 0, mature/dead = false,
// planted_tick = 0). Повторный вызов до нового посева, сбор с незрелой или
// мёртвой грядки — 0 без изменений.
std::uint32_t harvest_crop(CropState& state, const CropParams& params = CropParams{}) noexcept;

} // namespace nd
