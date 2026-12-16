#pragma once

// ---------------------------------------------------------------------------
// src/entities/body/health_system.hpp — раны, кровопотеря и смерть
// (задача M5-BODY-01).
//
// Зона: src/entities/body/** (AGENTS.md §2). Контракты не меняются:
//   * BodyPart/Health/Wound — из include/contracts/entities.hpp;
//   * nd::DamageEvent — из include/contracts/combat.hpp (только типы,
//     модуль combat для этого не нужен).
//
// Модель (docs/SPEC.md §5.2–5.3, DF-like):
//   * попадание локализовано в одной части и одном слое ткани. Вне диапазона
//     [0, tissue_count) слой считается ошибкой адресации, и рана не
//     создаётся — health не меняется (OOB не «угадывается»);
//   * Wound хранит depth/size в метрах, bleeding — долю объёма крови в секунду
//     (0..1/с), pain/infection/nerve_damage — 0..1, severed/arterial — флаги;
//   * tick идёт на 20 Гц (kBaseTickHz): bleeding уменьшает blood, боль утихает,
//     инфекция медленно растёт, shock/consciousness пересчитываются;
//   * смерть: blood <= blood_death_threshold, shock >= shock_death, либо
//     разрушение жизненно важной части. Жизненно важная часть, несущая
//     BodyFunction::Speech, в v0.2-планах отмечена как мозг/голова и даёт
//     DeathCause::Brain; прочие — DeathCause::VitalOrgan;
//   * Health в контракте не имеет флага «мёртв», поэтому признак смерти
//     хранится рядом в BodyState (модульная структура, не контракт). Системы,
//     которые ведут смерть сами, используют перегрузки Body&/Health& и
//     death_cause().
//
// В тике нет аллокаций: wounds уже принадлежат Health, а при переполнении
// kMaxWounds новая рана вливается в самую слабую (merge), а не вытесняет
// вектор в реаллокацию.
//
// Шрамы (M43-BODY-01). heal() — явное закрытие заживших (ушитых) ран, не тик:
//   * рана закрывается, только если кровотечение остановлено (bleeding не
//     выше min_bleeding) и инфекция ниже heal_max_infection; иначе рана
//     остаётся и попадает в HealOutcome::deferred;
//   * severed-рана не закрывается никогда: она и есть признак отделённой
//     части (part_severed/part_detached), а не открытая рана;
//   * глубокая рана или перелом (см. ScarRules) оставляет постоянный Scar в
//     BodyState::scars: один шрам на часть, повторная рана усиливает severity;
//   * решение о шраме считается по геометрии раны НА МОМЕНТ РАНЕНИЯ
//     (BodyState::wound_origins), а не по мутируемой Wound::depth/size:
//     медицинское заживление (MedicalSystem::tick) уменьшает depth/size прямо
//     в Health::wounds и обнуляет size, поэтому эрозия раны не должна стирать
//     шрам от изначально глубокой раны. Снимок привязан к ране стабильным
//     ключом (created_tick+part+type+severed), а не позицией: внешний
//     push/erase/resize health.wounds (medical::amputate, сейв, combat) не
//     обнуляет чужие снимки; рана без снимка судит о шраме по текущей
//     геометрии. Перегрузка heal(Body&, Health&, ...) без снимков вынуждена
//     читать текущую геометрию — для интеграции использовать перегрузку с
//     BodyState;
//   * шрам не лечится: heal его не удаляет и не уменьшает, а эффективность
//     функций части считает body_factory (part_efficiency/effective_functions);
//   * шрам не убивает: death_cause() считает только кровь, шок и ткани.
// Закрытие раны не восстанавливает integrity слоёв — рубец и есть остаточный
// ущерб, который виден через шрам.
// heal() — низкоуровневая операция «закрыть всё зажившее разом» без стоимости
// и времени; это не кнопка мгновенного лечения. Вызывать её должен
// медицинский проход с длительностью лечения, а не игрок напрямую.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "body_factory.hpp"
#include "contracts/combat.hpp"
#include "contracts/entities.hpp"

namespace nd::body {

// Индекс раны, которой нет.
inline constexpr std::size_t kInvalidWoundIndex = static_cast<std::size_t>(-1);

enum class DeathCause : std::uint8_t {
  None = 0,
  BloodLoss = 1,
  Shock = 2,
  VitalOrgan = 3,
  Brain = 4,
};

// Почему DamageEvent не превратился в рану. None — рана создана.
enum class DamageReject : std::uint8_t {
  None = 0,
  NoPart = 1,       // в теле нет BodyPart с таким id
  BadLayer = 2,     // tissue_layer вне [0, tissue_count)
  DetachedPart = 3, // часть уже отделена/разрушена
  DeadBody = 4,     // BodyState уже мёртв
  WoundLimit = 5,   // max_wounds == 0
};

// Параметры модели. Единицы: секунды, доли 0..1, джоули.
struct HealthParams {
  float tick_seconds = 1.0f / static_cast<float>(kBaseTickHz); // 0.05 с

  float reference_energy_j = 100.0f; // энергия удара, дающая d = 1
  float bleeding_scale = 0.01f;      // доля объёма крови в секунду при severity 1
  float arterial_multiplier = 6.0f;
  float natural_clot_per_s = 0.02f; // естественное замедление кровотечения
  float infection_growth_per_s = 0.00002f;
  float pain_recovery_per_s = 0.005f;
  float shock_response_per_s = 2.0f;
  float shock_decay_per_s = 0.1f;

  float blood_death_threshold = 0.35f;
  float shock_death = 0.98f;
  float consciousness_blood_floor = 0.55f;
  float blood_consciousness_penalty = 1.5f;

  float sever_penetration = 0.9f;
  float sever_energy_fraction = 0.75f;
  float sever_depth_fraction = 0.8f;

  float vital_destroyed_integrity = kLayerDestroyedIntegrity;
  bool speech_marks_brain = true;

  // Заживление и шрамы (M43-BODY-01).
  float heal_max_infection = 0.5f; // рана с infection не ниже порога не закрывается
  // Не выше порога кровотечение считается остановленным. Дефолт синхронизирован
  // с medical::MedicalParams::min_bleeding (1e-4): оба модуля должны считать
  // «кровь остановилась» одинаково, иначе heal закрывает/откладывает раны не по
  // правилу medical. При смене порога в медицине менять и здесь.
  float min_bleeding = 1.0e-4f;
  ScarRules scar_rules{};          // пороги «закрытая рана оставляет шрам»

  std::uint32_t max_wounds = 64;
};

// Геометрия раны на момент ранения (M43-BODY-01). Wound — save-format и
// контракт, поэтому «исходные» depth/size/tissue_layer хранятся рядом, в
// BodyState. Снимок привязан к ране стабильным ключом (created_tick + part +
// type + severed — поля, которые не меняет лечение), а НЕ позицией в
// health.wounds: внешний код (medical::amputate, загрузка сейва, combat)
// может добавить/убрать/переставить раны напрямую, и это не должно обнулять
// снимки чужих ран. Рана без снимка (внешний push, старый сейв) судит о шраме
// по текущей геометрии; снимок без своей раны отбрасывается при следующей
// операции модуля. `captured == false` означает, что геометрии на момент
// ранения нет — решение о шраме падает на текущую геометрию раны.
struct WoundOrigin {
  float depth = 0.0f;
  float size = 0.0f;
  std::uint8_t tissue_layer = kNoTissueLayer;
  std::uint32_t created_tick = 0; // ключ раны: не меняется лечением
  BodyPartId part = 0;            // ключ раны
  WoundType type = WoundType::Blunt; // ключ раны (merge берёт тип входящей)
  bool severed = false;               // ключ раны
  bool captured = false;
  // Транзиентный индекс сопоставления; kInvalidWoundIndex вне прохода.
  std::size_t match_index = kInvalidWoundIndex;
};

// Тело + здоровье + признак смерти. Контракты остаются чистыми: BodyState —
// удобная обёртка модуля для систем и тестов. `scars` — постоянные шрамы
// (Scar из body_factory.hpp): heal() их только добавляет/усиливает.
// Инвариант `wound_origins`: это набор снимков захваченных ран (не более
// одного на рану), сопоставляемых с health.wounds по ключу, а не по позиции.
// apply_damage/ heal согласуют набор с текущими ранами (снимки без раны
// отбрасываются, новые раны без снимка получают fallback на текущую
// геометрию); число снимков может быть меньше числа ран. heal компактизирует
// снимки на месте, без аллокаций и временных векторов.
struct BodyState {
  Body body;
  Health health;
  std::vector<Scar> scars;
  std::vector<WoundOrigin> wound_origins;
  Tick tick = 0;
  bool dead = false;
  DeathCause cause = DeathCause::None;
  Tick death_tick = 0;
};

// Что сделал heal(): закрытие заживших ран и шрамы.
struct HealOutcome {
  std::uint32_t closed = 0;         // ран закрыто
  std::uint32_t deferred = 0;       // раны в зоне, но закрывать ещё нельзя
  std::uint32_t new_scars = 0;      // шрамов создано
  std::uint32_t worsened_scars = 0; // существующих шрамов усилено
};

struct DamageOutcome {
  bool applied = false;
  DamageReject reject = DamageReject::None;
  std::size_t wound_index = kInvalidWoundIndex;
  bool lethal = false;
  DeathCause cause = DeathCause::None;
};

class HealthSystem {
public:
  explicit HealthSystem(HealthParams params = {}) noexcept : params_(params) {}

  const HealthParams& params() const noexcept {
    return params_;
  }

  // Применяет попадание. При reject == None body/health изменены атомарно:
  // сначала проверки адресации, потом рана и пересчёт витальных.
  DamageOutcome apply_damage(Body& body, Health& health, const DamageEvent& event,
                             Tick tick = 0) const;
  DamageOutcome apply_damage(BodyState& state, const DamageEvent& event) const;

  // Один тик 20 Гц (dt = params().tick_seconds). false — тело мертво.
  bool tick(Body& body, Health& health, float dt) const;
  bool tick(BodyState& state) const;

  // Причина смерти на текущий момент (None, пока тело живо).
  DeathCause death_cause(const Body& body, const Health& health) const;

  // Останавливает кровотечение (жгут/давящая повязка) на части или на всём
  // теле. Возвращает число обработанных ран; боль не убирает.
  std::uint32_t stop_bleeding(Health& health, BodyPartId part = kAllBodyParts) const;
  std::uint32_t stop_bleeding(BodyState& state, BodyPartId part = kAllBodyParts) const;

  // Закрывает зажившие раны и оставляет шрамы от глубоких (M43-BODY-01).
  // Закрываются только неотделённые раны с остановленным кровотечением
  // (bleeding <= min_bleeding) и инфекцией ниже heal_max_infection; шрамы не
  // удаляются никогда. Перегрузка без BodyState читает текущую геометрию
  // Wound (после медицинской эрозии шрам может не появиться) — предпочитать
  // перегрузку с BodyState, которая помнит геометрию на момент ранения.
  HealOutcome heal(Body& body, Health& health, std::vector<Scar>& scars,
                   BodyPartId part = kAllBodyParts) const;
  HealOutcome heal(BodyState& state, BodyPartId part = kAllBodyParts) const;

private:
  void advance(Health& health, float dt) const;
  void refresh_vitals(Health& health, float dt) const;
  float consciousness_of(const Health& health) const;
  std::size_t merge_slot(const Health& health) const;

  // Помечает снимки индексом раны (match_index), с которой они совпали по
  // ключу created_tick+part+type+severed; несопоставленные получают
  // kInvalidWoundIndex. Аллокаций нет.
  void assign_origins_to_wounds(BodyState& state) const;

  // Обновляет снимок геометрии раны после apply_damage(BodyState&).
  void record_wound_origin(BodyState& state, std::size_t wounds_before,
                           std::size_t wound_index) const;

  // Общая часть heal: origins != nullptr — набор снимков с уже расставленным
  // match_index (индекс их раны). Снимки читаются по ключу и компактизируются
  // на месте под незакрытые раны; временных векторов и аллокаций нет.
  HealOutcome heal_impl(Body& body, Health& health, std::vector<Scar>& scars,
                        std::vector<WoundOrigin>* origins, BodyPartId part) const;

  HealthParams params_;
};

} // namespace nd::body
