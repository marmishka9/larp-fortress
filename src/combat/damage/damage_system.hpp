#pragma once

// ---------------------------------------------------------------------------
// src/combat/damage/damage_system.hpp — броня, пробитие и применение ран
// (задача M7-DAMAGE-01).
//
// Зона: src/combat/damage/** (AGENTS.md §2). Контракты
// include/contracts/{combat,entities,data,core}.hpp не меняются: система
// принимает DamageEvent (combat.hpp), Body/Health/Wound (entities.hpp),
// материал — по DefId из data.hpp.
//
// Назначение (docs/SPEC.md §12.2–12.4):
//   * попадание приходит как combat::DamageEvent (энергия, penetration, часть
//     тела, локализованный слой ткани);
//   * броня проходит снаружи внутрь: слой, чьё покрытие закрывает локацию,
//     снимает часть penetration (resistance) и поглощает долю энергии. Если
//     для слоя penetration закончился — удар остановлен, в тело идёт только
//     тупая травма (доля поглощённой энергии); иначе внутрь идут остатки
//     энергии и penetration;
//   * остаток превращается в Wound (docs/SPEC.md §5.2): bleeding/pain/
//     infection/nerve_damage по типу раны, depth по penetration, tissue_layer
//     по толщинам слоёв части. Health обновляется кровопотерей первого тика и
//     суммарной болью; time-domain витал (shock/consciousness/свёртывание)
//     остаются за тиком entities::body — здесь их нет, как и лечения;
//   * броня деградирует: каждый слой теряет integrity пропорционально
//     поглощённой энергии. Лечения брони нет, износ только накапливается;
//   * система не лечит и не снимает раны: stop_bleeding/операции — медицина
//     (docs/SPEC.md §12.4), а не попадание.
//
// Граница с entities::body::HealthSystem (M5-BODY-01) сознательная:
// межмодульные включения src/<module>/** запрещены (AGENTS.md §2,
// docs/CONTRACTS.md §1), поэтому combat_damage не включает health_system.hpp.
// DamageSystem отвечает за боевую сторону (броня, пробитие, создание раны),
// HealthSystem — за медицинскую (тиканье кровотечения, смерть, лечение).
// Коэффициенты ран в DamageConfig можно подгонять под баланс, не меняя
// медицинскую модель.
//
// Горячий путь: apply() не аллоцирует, если у Health::wounds хватает
// capacity (раны вливаются в самую слабую при переполнении, как в
// entities::body), а покрытие слоя 1.0 не трогает Rng. Покрытие 0<coverage<1
// бросает один детерминированный бросок Rng системы (один экземпляр на
// систему, сид из DamageConfig::rng_seed).
// ---------------------------------------------------------------------------

#include <array>
#include <cstddef>
#include <cstdint>

#include "armor.hpp"
#include "contracts/combat.hpp"
#include "contracts/core.hpp"
#include "contracts/data.hpp"
#include "contracts/entities.hpp"

namespace nd::combat {

// Индекс раны, которой нет.
inline constexpr std::size_t kNoWoundIndex = static_cast<std::size_t>(-1);

// Что произошло с попаданием.
enum class DamageStatus : std::uint8_t {
  Applied = 0,   // рана создана (или влита в существующую)
  NoImpact = 1,  // энергия не положительна (NaN/0) — обрабатывать нечего
  NoBody = 2,    // в теле нет части с таким BodyPartId
  Stopped = 3,   // броня погасила удар, энергии на рану не хватило
  WoundLimit = 4 // max_wounds == 0: раны некуда писать
};

// Параметры модели. Единицы: метры, джоули, секунды, доли 0..1.
struct DamageConfig {
  // --- броня ---------------------------------------------------------------
  // resistance слоя = clamp01(hardness/reference_hardness *
  //                           thickness_m/reference_thickness_m) * integrity.
  // Твёрдость берётся из MaterialDef::hardness (Registry); если материала нет
  // (DefId 0 или реестр не подключён) — default_hardness.
  float reference_hardness = 500.0f;    // hardness, дающая resistance 1 при опорной толщине
  float reference_thickness_m = 0.010f; // 10 мм: опорная толщина слоя
  float default_hardness = 200.0f;      // материал не задан / реестра нет

  // Энергия, снимающая integrity опорного слоя (reference_thickness_m) до 0.
  // Лёгкий слой изнашивается быстрее: capacity масштабируется по толщине.
  float armor_energy_capacity_j = 400.0f;
  float min_layer_capacity_j = 10.0f; // нижний порог, чтобы тонкий слой был не вечным

  // Доля поглощённой броней энергии, ушедшая в тело как тупая травма, если
  // удар остановлен. 0.15: 150 Дж пули в пластину — это ~22 Дж ушиба.
  float stop_blunt_fraction = 0.15f;

  // --- пробитие ------------------------------------------------------------
  float penetration_depth_m = 0.30f; // глубина тканей при penetration == 1
  float min_wound_energy_j = 1.0f;   // ниже — раны нет (только след/ушиб)

  // --- рана ----------------------------------------------------------------
  float reference_energy_j = 100.0f; // энергия, дающая damage 1
  float bleeding_scale = 0.01f;      // доля объёма крови в секунду при severity 1
  float arterial_multiplier = 6.0f;  // артериальное кровотечение
  float tick_seconds = 1.0f / static_cast<float>(kBaseTickHz); // первый тик потери крови

  float sever_penetration = 0.9f;      // penetration для отделения части
  float sever_energy_fraction = 0.75f; // damage для отделения части
  float sever_depth_fraction = 0.8f;   // depth/size для отделения части

  std::uint32_t max_wounds = 64;                  // потолок ран на Health (иначе merge)
  std::uint64_t rng_seed = 0x9E3779B97F4A7C15ull; // покрытие слоёв < 1.0
};

// Результат одного слоя брони (для отладки, UI и тестов).
struct ArmorLayerResult {
  std::uint8_t layer = 0;  // индекс слоя в ArmorSpec
  bool struck = false;     // слой покрыл локацию и был пробит/поглотил
  float resistance = 0.0f; // 0..1 на момент удара (с учётом integrity)
  float absorbed_j = 0.0f; // сколько энергии поглотил слой
  float integrity = 0.0f;  // integrity после удара
};

// Результат попадания.
struct DamageResult {
  DamageStatus status = DamageStatus::NoImpact;
  bool applied = false;  // рана создана/влита
  bool covered = false;  // хотя бы один слой брони закрыл локацию
  bool stopped = false;  // броня погасила penetration полностью
  bool severed = false;  // попадание отделило часть
  bool arterial = false; // рана открыла артерию

  float energy_in_j = 0.0f;     // энергия события
  float energy_out_j = 0.0f;    // энергия, дошедшая до тела
  float penetration_in = 0.0f;  // 0..1
  float penetration_out = 0.0f; // 0..1 после брони
  float absorbed_j = 0.0f;      // всего поглощено бронёй

  std::uint8_t layers_struck = 0;
  std::array<ArmorLayerResult, kMaxArmorLayers> layers{};

  WoundType wound_type = WoundType::Blunt; // тип созданной раны
  std::uint8_t tissue_layer = kNoTissueLayer;
  std::size_t wound_index = kNoWoundIndex;
};

// ---------------------------------------------------------------------------
// DamageSystem — применение DamageEvent с учётом брони.
//
// Registry — borrowed: система не владеет дефами и не переживает их
// перезагрузку (см. data.hpp). nullptr допустим: тогда все слои используют
// DamageConfig::default_hardness (тесты и сцены без загруженных дефов).
// ---------------------------------------------------------------------------
class DamageSystem {
public:
  DamageSystem() noexcept;
  explicit DamageSystem(DamageConfig config, const Registry* registry = nullptr) noexcept;

  DamageConfig& config() noexcept {
    return config_;
  }
  const DamageConfig& config() const noexcept {
    return config_;
  }

  void set_registry(const Registry* registry) noexcept {
    registry_ = registry;
  }
  const Registry* registry() const noexcept {
    return registry_;
  }

  // Твёрдость материала слоя (MaterialDef::hardness) или default_hardness.
  float material_hardness(DefId material) const noexcept;

  // Сброс Rng к config().rng_seed; состояние копируется в сцены/replay.
  void reset_rng() noexcept;
  std::uint64_t rng_state() const noexcept {
    return rng_.state;
  }
  void set_rng_state(std::uint64_t state) noexcept {
    rng_.state = state;
  }

  // Обрабатывает попадание в тело с бронёй.
  //
  // `armor` изменяется (деградация слоёв), `body` — только слои тканей
  // (integrity) задетых частей, `health` — раны, боль и кровопотеря первого
  // тика. Идемпотентность не гарантируется: повторное событие — второе
  // попадание. Возвращает, что именно произошло и сколько энергии дошло.
  DamageResult apply(const DamageEvent& event, Body& body, Health& health, ArmorSpec& armor,
                     Tick tick = 0);

  // То же без брони (нет слоёв -> нет деградации).
  DamageResult apply(const DamageEvent& event, Body& body, Health& health, Tick tick = 0);

private:
  DamageConfig config_{};
  const Registry* registry_ = nullptr; // borrowed
  Rng rng_{};
};

} // namespace nd::combat
