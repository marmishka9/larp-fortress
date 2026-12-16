#pragma once

// ---------------------------------------------------------------------------
// src/entities/medical/medical_system.hpp — медицина: триаж, остановка крови,
// антисептика, операции, естественное заживление и смерть (задача M7-MED-01).
//
// Зона: src/entities/medical/** (AGENTS.md §2). Контракты не меняются:
//   * Body / BodyPart / Health / Wound / Condition — include/contracts/entities.hpp;
//   * WoundType / BodyFunction — include/contracts/data.hpp;
//   * Tick / BodyPartId / kBaseTickHz — include/contracts/core.hpp.
// Своих зависимостей нет: ни EnTT-реестра, ни data-лоадера, ни Rng. Модуль не
// включает src/<другой модуль>/** (AGENTS.md §2), в том числе
// src/entities/body/**: единственная точка соприкосновения — контрактные
// Body/Health/Wound. Поэтому хелперы адресации частей (find_part,
// part_severed, part_detached, part_layers_destroyed) продублированы локально
// в medical_detail.hpp.
//
// Единицы (как в контракте):
//   * Wound::bleeding — доля объёма крови в секунду (0..1/с), не мл;
//   * Wound::depth/size — метры; depth нормирован контрактом как 0..size части,
//     поэтому доля depth / BodyPart::size безразмерна;
//   * Wound::infection/pain/nerve_damage — 0..1;
//   * Health::blood/shock/consciousness/grime — 0..1.
//
// Модель (docs/SPEC.md §12.4):
//   * триаж — чистая функция от Body+Health: приоритет (Minimal/Delayed/
//     Immediate/Expectant), оценка срочности 0..1 и самая тяжёлая рана.
//     Ничего не меняет и не аллоцирует;
//   * остановка кровотечения пошаговая: bandage (бинт) и pressure_dressing
//     (давящая повязка) уменьшают bleeding одной раны; артериальная рана
//     закрывается хуже (отдельные arterial-доли), tourniquet обнуляет bleeding
//     всех ран части и добавляет боль. Боль повязка не снимает;
//   * антисептик уменьшает Wound::infection; эффективность падает с грязью
//     тела (Health::grime). «Полеченного» флага в Wound нет, поэтому лечение —
//     мгновенное снижение, а не состояние;
//   * операция: extract_shard вынимает осколок из глубокой огнестрельной/
//     взрывной/колотой раны (depth не ниже доли размера части), уменьшает
//     кровотечение и глубину ниже порога осколка — повторная операция на той же
//     ране отклоняется (NoShard); stop_internal_bleeding ушивает сосуд
//     артериальной раны: снимает флаг arterial и оставляет малую долю
//     кровотечения;
//   * лекарства (M46-MED-01): administer() даёт системный эффект на всё тело —
//     обезболивающее снимает боль, антибиотик подавляет infection всех ран,
//     стимулятор поднимает сознание и снимает шок/симптомы. Эффект мгновенный:
//     фармакокинетики (полураспада дозы) в контрактном Health нет;
//   * дебридемент (M46-MED-01): debride() иссекает некротизированные и рваные
//     ткани — снижает infection и боль, слегка возобновляет кровотечение и
//     делает неструктурную рану мельче/уже, чтобы она закрылась без шрама;
//   * ампутация (M46-MED-01): amputate() добавляет severed-рану на часть;
//     функции части и потомков пропадают через ancestor-aware part_detached
//     (порт body::part_detached), а смерть от жизненно важной части считает
//     death_cause() той же ancestor-aware проверкой;
//   * лекарства — разовое вмешательство без фармакокинетики: расход дозы,
//     предмета или кулдауна — обязанность вызывающего (в контрактном Health
//     нет ни концентрации, ни таймера); повторный administer() даёт полный
//     эффект снова;
//   * риск шрама (M46-MED-01): scar_risk() повторяет пороги
//     entities::body::ScarRules по контрактным полям. Сам Scar принадлежит
//     body-зоне; medical только предсказывает последствие и умеет его избежать
//     дебридементом;
//   * естественное заживление в tick(): свёртывание bleeding, уменьшение
//     size/depth, затухание боли, рост infection (грязь ускоряет), лихорадка
//     от infection; severed-рана не заживает;
//   * владение Health::temperature_dk (D-004/D-015, ADR-0017): medical
//     управляет только лихорадочным диапазоном [kBodyTemperatureDk,
//     fever_target_dk]; значения выше fever_target_dk (внешний перегрев от
//     термальной/средовой системы) и ниже нормы (переохлаждение) tick() не
//     трогает даже при инфекции. Канонический владелец амбиентного дрейфа
//     температуры — будущая термальная система, medical лишь добавляет/снимает
//     лихорадку в своём диапазоне; шаг — явный 1 dK/тик при 20 Гц (D-022);
//   * смерть: BloodLoss / Shock / Sepsis / VitalOrgan / Brain. Флага «мёртв» в
//     контрактном Health нет, поэтому смерть — это death_cause()/is_dead(),
//     вычисляемые от Body+Health, как и в entities::body.
//
// Детерминизм: модели нет случайности вообще (ни Rng, ни времени). Одинаковые
// входные Body/Health/параметры дают побитово одинаковый результат, а порядок
// обхода wounds/parts фиксирован.
//
// Владение: MedicalSystem не владеет Body/Health; все методы константные и
// возвращают значения по стоимости. Тик не аллоцирует: wounds уже принадлежат
// Health, локальные отчёты — плоские структуры.
//
// Кровопотеря: по умолчанию medical её НЕ списывает. Канонический владелец
// Health::blood — entities::body::HealthSystem; medical::tick() при дефолтных
// параметрах только лечит и заживляет (свёртывание bleeding, size/depth,
// infection, боль), а blood не трогает. MedicalParams::advance_blood_loss = true
// включает списание blood внутри tick(); включать только если body-система на
// этом Health не тикает (автономный медицинский проход, тесты). Если тикают
// оба, кровь спишется дважды.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>

#include "contracts/core.hpp"
#include "contracts/data.hpp"
#include "contracts/entities.hpp"

namespace nd::medical {

// Индекс раны, которой нет (в Health::wounds).
inline constexpr std::size_t kNoWoundIndex = static_cast<std::size_t>(-1);

// «Все части» для операций по телу. 0 — валидный parent (корень), поэтому
// сигнатура «все части» занимает верхнее значение BodyPartId.
inline constexpr BodyPartId kAllBodyParts = 0xFFFFu;

// Приоритет сортировки пострадавших (docs/SPEC.md §12.4).
enum class TriagePriority : std::uint8_t {
  Minimal = 0,   // лёгкие раны, помощь не срочна
  Delayed = 1,   // стабилен, но лечение откладывать нельзя надолго
  Immediate = 2, // кровотечение/шок: помощь сейчас
  Expectant = 3, // при текущих ресурсах безнадёжен
};

// Причина смерти на текущий момент. None — тело живо.
enum class DeathCause : std::uint8_t {
  None = 0,
  BloodLoss = 1,
  Shock = 2,
  Sepsis = 3,
  VitalOrgan = 4,
  Brain = 5,
};

// Почему уход за раной не применён. None — применён.
enum class CareReject : std::uint8_t {
  None = 0,
  BadIndex = 1,    // wound_index вне Health::wounds
  BadPart = 2,     // на части нет ни одной раны
  NothingToDo = 3, // кровотечения/инфекции уже нет
};

// Почему операция не выполнена. None — выполнена.
enum class SurgeryReject : std::uint8_t {
  None = 0,
  BadIndex = 1,           // wound_index вне Health::wounds
  NoPart = 2,             // в теле нет части раны
  Severed = 3,            // часть отделена, оперировать нечего
  NoShard = 4,            // в ране нет осколка
  NoInternalBleeding = 5, // нет артериального кровотечения
  NothingToDo = 6,        // дебридемент не нужен: чисто и шрам уже не грозит
  WoundLimit = 7,         // Health::wounds достиг MedicalParams::max_wounds
};

// Системное лекарство (M46-MED-01). Одна доза действует мгновенно на всё тело:
// в контрактном Health нет ни концентрации, ни таймера дозы, поэтому модель —
// разовое вмешательство, а не фармакокинетика.
enum class MedicationKind : std::uint8_t {
  Painkiller = 0, // обезболивающее: снимает боль тела и ран
  Antibiotic = 1, // антибиотик: подавляет infection всех ран
  Stimulant = 2,  // стимулятор: сознание вверх, шок/симптомы вниз
};

// Результат дозы лекарства.
struct MedicationOutcome {
  bool applied = false;
  CareReject reject = CareReject::None;
  MedicationKind kind = MedicationKind::Painkiller;
  float pain_before = 0.0f;
  float pain_after = 0.0f;
  float infection_before = 0.0f; // худшая infection среди ран
  float infection_after = 0.0f;
  float consciousness_before = 0.0f;
  float consciousness_after = 0.0f;
  std::uint32_t wounds_affected = 0;
};

// Предсказание шрама: повторяет пороги body::ScarRules по контрактным
// depth/size/tissue_layer. Сам Scar создаёт body-зона при закрытии раны;
// medical использует оценку, чтобы предложить дебридемент и не дать ране
// закрыться слишком глубокой.
struct ScarRisk {
  bool likely = false;   // рана оставит постоянный шрам
  float severity = 0.0f; // ожидаемая тяжесть 0..1
  std::uint8_t tissue_layer = kNoTissueLayer;
  bool structural = false; // рана дошла до структурного (последнего) слоя
};

// Результат триажа. Чистый снимок, без ссылок на Health.
struct TriageResult {
  TriagePriority priority = TriagePriority::Minimal;
  float score = 0.0f;                      // 0..1, срочность
  std::uint32_t open_wounds = 0;           // раны с size > 0 или bleeding > 0
  std::uint32_t critical_wounds = 0;       // раны немедленной очереди
  std::size_t worst_wound = kNoWoundIndex; // самая тяжёлая рана, если есть
};

// Результат ухода за раной (бинт/давление/жгут/антисептик).
struct TreatmentOutcome {
  bool applied = false;
  CareReject reject = CareReject::None;
  std::uint32_t wounds_treated = 0;
  float before = 0.0f; // bleeding или infection до ухода
  float after = 0.0f;  // то же поле после (для жгута — 0)
};

// Результат операции. Значения до/после — для лога, UI и тестов.
struct SurgeryOutcome {
  bool performed = false;
  SurgeryReject reject = SurgeryReject::None;
  std::size_t wound_index = kNoWoundIndex;
  float bleeding_before = 0.0f;
  float bleeding_after = 0.0f;
  float depth_before = 0.0f;
  float depth_after = 0.0f;
  bool cleared_arterial = false; // stop_internal_bleeding снял флаг arterial
};

// Что сделал один тик медицинской системы.
struct HealingReport {
  std::uint32_t wounds_healed = 0;                   // у скольких ран уменьшились size/depth
  std::uint32_t wounds_clotted = 0;                  // у скольких упало bleeding
  std::uint32_t wounds_closed = 0;                   // раны, закрывшиеся в этом тике
  std::uint32_t infections_grew = 0;                 // раны, где infection вырос
  std::uint32_t infected_wounds = 0;                 // раны с infection > 0
  float blood_lost = 0.0f;                           // доля объёма крови, потерянная за тик
  std::uint16_t temperature_dk = kBodyTemperatureDk; // температура после тика
  bool feverish = false;                             // лихорадка выше нормы
  bool dead = false;
  DeathCause cause = DeathCause::None;
};

// Параметры модели. Единицы: секунды, доли 0..1, метры.
struct MedicalParams {
  // --- триаж ---------------------------------------------------------------
  float triage_immediate_blood = 0.75f;     // кровь ниже — немедленная очередь
  float triage_immediate_bleeding = 0.004f; // 0.4 % объёма крови в секунду
  float triage_immediate_shock = 0.6f;
  float triage_delayed_bleeding = 0.0005f; // медленная, но реальная утечка
  float triage_delayed_infection = 0.4f;
  float triage_delayed_pain = 0.5f;
  std::uint16_t triage_delayed_fever_dk = 3110; // 37.9 °C: лихорадка — Delayed
  float triage_expectant_blood = 0.3f;          // ниже порога смерти и всё ещё течёт
  float triage_expectant_shock = 0.95f;

  // --- остановка кровотечения ---------------------------------------------
  float bandage_closure = 0.85f;         // доля снятого bleeding, неартериальная
  float bandage_arterial_closure = 0.4f; // артерию бинт держит плохо
  float pressure_closure = 0.97f;
  float pressure_arterial_closure = 0.8f;
  float tourniquet_pain_add = 0.1f; // жгут больно
  float min_bleeding = 1.0e-4f;     // ниже — считаем остановленным

  // --- антисептик ----------------------------------------------------------
  float antiseptic_efficacy = 0.7f;       // доля снятой infection при grime == 0
  float antiseptic_min_infection = 0.01f; // ниже лечить нечего

  // --- лекарства (M46-MED-01) ---------------------------------------------
  float painkiller_relief = 0.6f;             // доля снятой боли тела и ран
  float antibiotic_relief = 0.45f;            // доля снятой infection всех ран
  float antibiotic_min_infection = 0.01f;     // ниже антибиотик не нужен
  float stimulant_shock_relief = 0.35f;       // доля снятого шока
  float stimulant_symptom_relief = 0.5f;      // доля снятых dizziness/nausea
  float stimulant_consciousness_gain = 0.15f; // прибавка сознания за дозу

  // --- операции ------------------------------------------------------------
  float shard_depth_fraction = 0.35f;            // depth/size части — осколок в глубине
  float shard_bleeding_removed = 0.5f;           // доля bleeding, ушедшая с осколком
  float internal_bleeding_remaining = 0.2f;      // остаток после ушивания сосуда
  float surgery_residual_depth_fraction = 0.15f; // глубина после извлечения (< shard)
  float surgery_infection_relief = 0.2f;
  float surgery_pain_relief = 0.85f; // снятое давление осколка

  // --- дебридемент (M46-MED-01) -------------------------------------------
  float debride_infection_relief = 0.6f; // доля снятой infection
  float debride_pain_relief = 0.3f;      // снятая боль иссечённых тканей
  float debride_bleeding_add = 0.001f;   // свежая рана после иссечения
  float debride_min_infection = 0.02f;   // ниже — решает только риск шрама
  float debride_depth_scale = 0.8f;      // доля порога шрама, до которой иссекаем
  float debride_size_scale = 0.8f;

  // --- ампутация (M46-MED-01) ---------------------------------------------
  float amputation_pain = 0.7f; // боль новой severed-раны
  std::size_t max_wounds = 64;  // предел Health::wounds для ампутации

  // --- риск шрама (M46-MED-01): пороги body::ScarRules ---------------------
  float scar_depth_fraction = 0.5f;  // depth/size части — шрам
  float scar_size_fraction = 0.25f;  // size/size части — шрам
  float scar_severity_floor = 0.35f; // минимальная тяжесть шрама (как ScarRules)

  // --- естественное заживление (на секунду) --------------------------------
  float natural_clot_per_s = 0.02f;
  float heal_size_m_per_s = 1.0e-5f;
  float heal_depth_m_per_s = 5.0e-6f;
  float pain_recovery_per_s = 0.005f;
  float infection_growth_per_s = 4.0e-5f;
  float closed_wound_size_m = 1.0e-5f;

  // --- лихорадка от infection (M46-MED-01) ---------------------------------
  // Температура целочисленная (deci-kelvin), поэтому шаг лихорадки
  // квантуется до целых dK за тик: при 20 Гц (kBaseTickHz) 20 dK/с == 1
  // dK/тик. Дробный остаток не накапливается — задавай скорости кратными
  // частоте тика (дефолт 20 dK/с согласован с 20 Гц).
  float fever_infection_threshold = 0.25f; // ниже infection лихорадки нет
  std::uint16_t fever_target_dk = 3120;    // 38.9 °C при infection 1.0
  float fever_rise_per_s = 20.0f;          // deci-kelvin в секунду (1 dK/тик при 20 Гц)
  float fever_fall_per_s = 20.0f;          // deci-kelvin в секунду (1 dK/тик при 20 Гц)

  // --- смерть --------------------------------------------------------------
  float blood_death_threshold = 0.35f;
  float shock_death = 0.98f;
  float sepsis_infection = 0.85f;
  float vital_destroyed_integrity = 0.15f;
  bool speech_marks_brain = true;  // часть с BodyFunction::Speech — мозг
  bool advance_blood_loss = false; // tick() списывает blood (см. шапку):
                                   // включать только без body-системы
};

// ---------------------------------------------------------------------------
// MedicalSystem — независимый медицинский проход поверх контрактных Body/Health.
//
// Все методы константные: состояние живёт в Body/Health, система лишь читает
// параметры. Порядок вызовов: сначала триаж (или сразу уход), затем уход/
// операции, затем tick() как медицинский проход времени.
// ---------------------------------------------------------------------------
class MedicalSystem {
public:
  explicit MedicalSystem(MedicalParams params = {}) noexcept : params_(params) {}

  const MedicalParams& params() const noexcept {
    return params_;
  }

  // Приоритет, срочность и худшая рана. Health не меняется.
  TriageResult triage(const Body& body, const Health& health) const;

  // Бинт на одну рану: уменьшает bleeding по bandage_closure
  // (bandage_arterial_closure для arterial).
  TreatmentOutcome bandage(Health& health, std::size_t wound_index) const;

  // Давящая повязка: сильнее бинта, arterial закрывает лучше.
  TreatmentOutcome pressure_dressing(Health& health, std::size_t wound_index) const;

  // Жгут на часть (или на всё тело): обнуляет bleeding всех её ран и добавляет
  // tourniquet_pain_add к боли каждой. Боль не снимает.
  TreatmentOutcome tourniquet(Health& health, BodyPartId part = kAllBodyParts) const;

  // Антисептик на одну рану: снижает infection. Грязь тела ослабляет эффект.
  TreatmentOutcome antiseptic(Health& health, std::size_t wound_index) const;

  // Одна доза системного лекарства на всё тело. Эффект мгновенный, потому что
  // в контрактном Health нет концентрации/таймера дозы. NothingToDo, если
  // воздействовать не на что.
  MedicationOutcome administer(Health& health, MedicationKind kind) const;

  // true, если рана глубокая и огнестрельная/взрывная/колотая: в тканях
  // остался осколок. Часть ищется в Body по Wound::part.
  bool has_embedded_shard(const Body& body, const Wound& wound) const;

  // true, если рана открыла артерию и всё ещё течёт (кандидат на операцию).
  bool is_internal_bleeding(const Wound& wound) const;

  // Предсказание постоянного шрама при закрытии раны. Пороги повторяют
  // body::ScarRules (структурный слой, доли depth/size от размера части), но
  // запись Scar остаётся у body-зоны.
  ScarRisk scar_risk(const Body& body, const Wound& wound) const;

  // Извлечение осколка. Глубина раны уходит ниже порога осколка, повторная
  // операция на той же ране отклоняется (NoShard).
  SurgeryOutcome extract_shard(const Body& body, Health& health, std::size_t wound_index) const;

  // Ушивание сосуда: снимает arterial и оставляет internal_bleeding_remaining
  // от текущего кровотечения.
  SurgeryOutcome stop_internal_bleeding(const Body& body, Health& health,
                                        std::size_t wound_index) const;

  // Дебридемент: иссечение некротизированных/рваных тканей. Снижает infection
  // и боль, слегка возобновляет кровотечение. Неструктурную рану делает
  // мельче/уже порогов шрама, поэтому она закрывается без Scar; структурную
  // (перелом) от шрама не спасает. NothingToDo, если чисто и шрам не грозит.
  SurgeryOutcome debride(const Body& body, Health& health, std::size_t wound_index) const;

  // Ампутация части: добавляет severed-рану (часть и потомки теряют функции).
  // Смерть от жизненно важной части вычисляет death_cause(). Часть уже
  // отделена сама или её предок (ancestor-aware part_detached) -> Severed;
  // wound-limit -> WoundLimit. `now` пишется в Wound::created_tick severed-
  // раны как тик завершения операции (0 — неизвестен).
  SurgeryOutcome amputate(const Body& body, Health& health, BodyPartId part, Tick now = 0) const;

  // Один медицинский проход времени dt (обычно 1/20 с): свёртывание,
  // заживление, инфекция, боль, кровопотеря, смерть.
  HealingReport tick(const Body& body, Health& health, float dt) const;

  // Причина смерти на текущий момент (None, пока тело живо). Порядок проверок:
  // кровопотеря -> шок -> сепсис -> жизненно важная часть.
  DeathCause death_cause(const Body& body, const Health& health) const;

  bool is_dead(const Body& body, const Health& health) const {
    return death_cause(body, health) != DeathCause::None;
  }

private:
  MedicalParams params_;
};

} // namespace nd::medical
