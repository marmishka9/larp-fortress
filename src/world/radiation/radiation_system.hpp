#pragma once

// ---------------------------------------------------------------------------
// src/world/radiation/radiation_system.hpp — радиация, дозы и заражение
// (M9-RADIATION-01/02).
//
// Зона: src/world/radiation/** (AGENTS.md §2). Заголовок внутренний: контракт
// world.hpp описывает только Tile/Chunk/World, поэтому `RadiationSystem` — API
// модуля world, а не контракт. Сим и его системы получают результат через
// `events()` и сами переопубликовывают его в EventBus (EventId — зона core).
//
// Модель (docs/SPEC.md §16 «Радиация: старые реакторы, изотопы, заражение,
// болезни», docs/PERFORMANCE.md §2 «Температура и газ», 2 мс):
//   * шаг 1 Гц (SystemRate::Hz1); update() копит dt и запускает ровно шаги по
//     options().tick_seconds (по умолчанию 1 с), tick() — один шаг;
//   * поле дозы хранится по тайлам плотным массивом float (4 байта на тайл) и
//     не дублируется в Tile: в 16-байтовом Tile нет места под радиацию, а сейв
//     тайлов от неё не зависит. Чанк-запрос (`chunk_max_dose`) считается по
//     полю, отдельной копии по чанкам нет;
//   * активное множество — только тайлы с ненулевым полем; шаг стоит
//     O(активных * 6 соседей). Диффузия — Gauss-Seidel по 6-соседству:
//     из «горячего» тайла уходит доля разницы, стабильная при
//     diffusion <= 1 (делим на 6). Новые тайлы добавляются в активное
//     множество и обрабатываются со следующего шага;
//   * защита: у материала тайла есть `shielding` 0..1; входящая в тайл доза
//     ослабляется на эту долю. Так стены и свинец режут поле, а воздух
//     (material == 0) не режет. Для загруженных MaterialDef защита выводится
//     из плотности (свинец 11340 кг/м3 — почти полная), источник — из
//     radioactivity_bq_kg. Поле тайла — уже ослабленная доза в нём, поэтому
//     житель поглощает именно поле (его стена защищает через перенос, а не
//     вторым множителем); личная защита жителя задаётся add_actor/
//     set_actor_shielding;
//   * источники: `add_source` (старый реактор/изотоп, rate единиц дозы/с),
//     `add_isotope` (распад по полураспаду) и `add_material_source`
//     (радиоактивный материал из Registry/MaterialDef). Источник в стене не
//     отключается, но его поле всё равно ослабляется защитой тайла;
//   * заражение (`emit`) — поверхностная активность на тайле. Она копится
//     отдельно от поля и каждый шаг добавляет свою дозу в поле, распадаясь с
//     `contamination_half_life_s`; `decontaminate`/`decontaminate_all` снижают
//     и заражение, и поле;
//   * жители: `add_actor`/`set_actor_position` регистрируют EntityId с
//     координатой и личной защитой 0..1. Шаг накапливает `actor_dose`
//     (единицы дозы) и `actor_dose_rate`; накопленная доза выводится
//     биологически (полураспад `dose_half_life_s`) и не растёт, пока житель
//     вне поля. Стадии (None/Mild/Sick/Severe/Lethal) считаются по порогам
//     `mild_dose`, `sickness_threshold`, `severe_dose`, `lethal_dose`;
//     `symptoms_for_dose`/`apply_symptoms` дают dizziness/nausea и падение
//     consciousness в Health. При достижении `sickness_threshold` — событие
//     Sickness один раз на эпизод (гистерезис 80% порога). Условие
//     `condition:radiation_sickness` (ConditionKind::Radiation) в Health
//     добавляет `sync_health()`: он идемпотентен и не дублирует Condition;
//     лечение/распад условия — зона sim/entities, система только выставляет
//     severity по накопленной дозе;
//   * событие Hazard — тайл пересёк `hazard_dose_rate`, один раз на эпизод;
//     Decontaminated — дезактивация конкретного тайла.
//
// Единицы: поле и источники — «единицы дозы в секунду» (относительные, как
// severity условий 0..1); накопленная доза — те же единицы за время. Порог
// болезни (50) и летальная доза (500) — настройки контента/сима.
//
// Память: поле — 4 байта/тайл, флаг Hazard — 1 байт/тайл; источники,
// заражение и жители — компактные векторы. После прогрева шаг аллоцирует только
// при появлении новых активных тайлов (push_back активного списка).
//
// Сборка: cmake --build build/tasks/M9-RADIATION-02 --target world_radiation
// Тесты:  ctest --test-dir build/tasks/M9-RADIATION-02 -R radiation
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <vector>

#include "contracts/core.hpp"
#include "contracts/data.hpp"
#include "contracts/entities.hpp"
#include "contracts/world.hpp"

namespace nd {

// Один шаг автомата радиации — 1 с (SystemRate::Hz1 = 20 базовых тиков 20 Гц).
inline constexpr float kRadiationTickSeconds = 1.0f;

// Максимум шагов за один update(): защита от «спирали» на огромном dt.
inline constexpr int kRadiationMaxStepsPerUpdate = 8;

// Предел очереди событий между вызовами events().
inline constexpr std::size_t kRadiationMaxQueuedEvents = 65536;

// Порог болезни по умолчанию (единицы накопленной дозы). Контент/сим задаёт
// своё значение через RadiationOptions::sickness_threshold.
inline constexpr float kRadiationSicknessDose = 50.0f;

// Летальная доза по умолчанию: severity условия доходит до 1.
inline constexpr float kRadiationLethalDose = 500.0f;

// Порог события Hazard по умолчанию (единицы дозы/с).
inline constexpr float kRadiationHazardDoseRate = 20.0f;

// --- M9-RADIATION-02: доза жителя, вывод и стадии поражения -----------------

// Период полувыведения накопленной дозы по умолчанию (биологическая очистка).
// 24 часа игрового времени: дозу нельзя сбросить мгновенно, но можно
// «пересидеть» заражение вне поля.
inline constexpr float kRadiationDoseHalfLifeSeconds = 86400.0f;

// Мягкий порог (единицы дозы): ниже болезни, но выше нуля — первые симптомы
// (головокружение). Контент/сим задаёт своё значение через options().
inline constexpr float kRadiationMildDose = 10.0f;

// Тяжёлый порог по умолчанию: половина летальной дозы — тошнота и падение
// сознания. Всегда зажимается в [sickness_threshold, lethal_dose].
inline constexpr float kRadiationSevereDose = 0.5f * kRadiationLethalDose;

// Доля порога болезни, ниже которой эпизод болезни считается законченным
// (гистерезис, чтобы is_sick() не мигал на границе округления).
inline constexpr float kRadiationSicknessClearFraction = 0.8f;

// Стадия поражения по накопленной дозе. Порядок — часть внутреннего API зоны;
// новые значения добавлять перед Count.
enum class RadiationDoseStage : std::uint8_t {
  None = 0,   // доза ниже mild_dose
  Mild = 1,   // головокружение, без условия
  Sick = 2,   // >= sickness_threshold: условие + тошнота
  Severe = 3, // >= severe_dose: сознание падает
  Lethal = 4, // >= lethal_dose
  Count = 5,
};

// Симптомы стадии в единицах Health (contracts/entities.hpp): 0..1.
// consciousness_loss — на сколько падает Health::consciousness.
struct RadiationSymptoms {
  float dizziness = 0.0f;
  float nausea = 0.0f;
  float consciousness_loss = 0.0f;
};

// Свойства материала в радиационной модели. Выводятся из MaterialDef либо
// задаются явно через set_material(); явные значения перекрывают деф.
struct RadiationMaterialProps {
  float source_rate = 0.0f; // доза/с, которую даёт один тайл материала
  float shielding = 0.0f;   // 0..1; доля входящей дозы, поглощаемая тайлом
};

// Настройки автомата. Меняются между тиками, в тике только читаются.
// Новые поля добавляются в конец: позиционная агрегатная инициализация
// существующих вызовов сохраняет смысл.
struct RadiationOptions {
  float tick_seconds = kRadiationTickSeconds; // шаг автомата, с
  float diffusion = 0.35f;                    // 0..1; на соседа уходит diffusion/6
  float field_decay_per_second = 0.02f;       // собственный распад поля, 0 = нет
  float contamination_half_life_s = 86400.0f; // период полураспада заражения
  float hazard_dose_rate = kRadiationHazardDoseRate;
  float sickness_threshold = kRadiationSicknessDose;
  float lethal_dose = kRadiationLethalDose;
  bool detect_hazards = true; // выключает проверку Hazard целиком

  // --- M9-RADIATION-02 ---
  float dose_half_life_s = kRadiationDoseHalfLifeSeconds; // вывод дозы; <= 0 — нет
  float mild_dose = kRadiationMildDose;                   // первый порог симптомов
  float severe_dose = kRadiationSevereDose;               // зажимается в [sickness, lethal]
};

// Что случилось на тайле/с жителем. Порядок — часть внутреннего API зоны
// (sim маппит его на свои EventId); новые значения добавлять перед Count.
enum class RadiationEventKind : std::uint8_t {
  Hazard = 0,         // тайл пересёк порог опасной дозы
  Sickness = 1,       // житель накопил порог болезни
  Decontaminated = 2, // тайл дезактивирован
  Count = 3,
};

// Событие радиации за один шаг. Владелец — RadiationSystem, события валидны до
// clear_events()/reset(); копируйте то, что нужно хранить дольше.
struct RadiationEvent {
  Vec3i pos{};
  RadiationEventKind kind = RadiationEventKind::Hazard;
  float dose_rate = 0.0f; // поле в момент события (для Sickness — доза/с жителя)
  float dose = 0.0f;      // накопленная доза жителя (для Hazard/очистки — 0)
};

// Автомат радиации. Не копируется и не переносится: поле и активное множество
// держат индексы в собственных массивах, вызовы мутируют состояние.
class RadiationSystem {
public:
  RadiationSystem() = default;
  ~RadiationSystem() = default;
  RadiationSystem(const RadiationSystem&) = delete;
  RadiationSystem& operator=(const RadiationSystem&) = delete;
  RadiationSystem(RadiationSystem&&) = delete;
  RadiationSystem& operator=(RadiationSystem&&) = delete;

  // --- настройка -----------------------------------------------------------
  void set_options(const RadiationOptions& options) noexcept {
    options_ = options;
  }
  const RadiationOptions& options() const noexcept {
    return options_;
  }

  // Реестр заимствованный и должен жить дольше системы. Из MaterialDef
  // выводятся source_rate (radioactivity_bq_kg) и shielding (плотность).
  // Если condition:radiation_sickness ещё не задан, он ищется в реестре.
  void set_registry(const Registry& registry);

  // Явные свойства материала. Перекрывают вывод из MaterialDef.
  void set_material(DefId material, const RadiationMaterialProps& props);

  // Вариант «прочитать»: nullptr для material == 0. Указатель живёт до
  // следующего set_material()/set_registry() или роста таблицы материалов
  // (запрос нового материала через material()/set_material()).
  const RadiationMaterialProps* material(DefId material);

  // DefId условия ConditionKind::Radiation. 0 = условие не выставляется.
  void set_sickness_condition(DefId condition) noexcept {
    sickness_condition_ = condition;
  }
  DefId sickness_condition() const noexcept {
    return sickness_condition_;
  }

  // --- источники (приток) --------------------------------------------------
  // Добавляет rate единиц дозы/с в тайл pos. ticks == 0 — бесконечно; иначе
  // источник исчерпывается после ticks шагов.
  bool add_source(Vec3i pos, float rate, std::uint32_t ticks = 0);

  // Изотоп: rate уменьшается вдвое за half_life_s (<= 0 — без распада).
  bool add_isotope(Vec3i pos, float rate, float half_life_s, std::uint32_t ticks = 0);

  // Радиоактивный материал: rate = RadiationMaterialProps::source_rate *
  // kilograms. false — материал не радиоактивен или неизвестен.
  bool add_material_source(Vec3i pos, DefId material, float kilograms = 1.0f);

  // Снимает все источники в тайле; возвращает число снятых.
  std::size_t clear_sources(Vec3i pos);
  std::size_t source_count() const noexcept {
    return sources_.size();
  }

  // --- заражение (поверхностная активность) --------------------------------
  // Разово добавляет amount поверхностной активности (и столько же в поле).
  // false — вне сетки или нулевая доза.
  bool emit(World& world, Vec3i pos, float amount);

  // Снижает заражение и поле тайла на fraction (0..1). true — что-то изменилось.
  bool decontaminate(World& world, Vec3i pos, float fraction);

  // Дезактивирует все заражённые тайлы и поле на fraction. Возвращает число
  // заражённых тайлов, у которых активность уменьшилась.
  std::size_t decontaminate_all(World& world, float fraction);

  float contamination_at(Vec3i pos) const noexcept;
  std::size_t contaminated_tiles() const noexcept;

  // --- жители --------------------------------------------------------------
  bool add_actor(EntityId id, Vec3i pos, float shielding = 0.0f);
  bool set_actor_position(EntityId id, Vec3i pos);
  // Личная защита 0..1 (костюм/укрытие): меняется без перерегистрации жителя.
  bool set_actor_shielding(EntityId id, float shielding);
  bool remove_actor(EntityId id);
  std::size_t actor_count() const noexcept {
    return actors_.size();
  }

  // Накопленная доза и текущая мощность дозы. Мощность считается из поля и
  // личной защиты жителя в момент вызова, поэтому не устаревает после
  // дезактивации/смены костюма; 0 для неизвестного EntityId.
  float actor_dose(EntityId id) const noexcept;
  float actor_dose_rate(EntityId id) const noexcept;
  // Болезнь: true после пересечения sickness_threshold, пока доза не упадёт
  // ниже kRadiationSicknessClearFraction порога (гистерезис эпизода).
  bool is_sick(EntityId id) const noexcept;

  // --- доза: стадии и симптомы (M9-RADIATION-02) ----------------------------
  // Стадия по накопленной дозе: None < mild_dose <= Mild < sickness_threshold
  // <= Sick < severe_dose <= Severe < lethal_dose <= Lethal.
  RadiationDoseStage stage_for_dose(float dose) const noexcept;
  RadiationDoseStage actor_stage(EntityId id) const noexcept;

  // Симптомы стадии: dizziness/nausea растут, consciousness_loss — потеря
  // сознания. Значения 0..1 в единицах Health (contracts/entities.hpp).
  RadiationSymptoms symptoms_for_dose(float dose) const noexcept;
  RadiationSymptoms actor_symptoms(EntityId id) const noexcept;

  // Идемпотентно вносит симптомы в Health: dizziness/nausea только растут,
  // consciousness только падает; чужие условия и раны не трогаются. false —
  // житель неизвестен или доза ниже mild_dose.
  bool apply_symptoms(EntityId id, Health& health) const;

  // Выставляет/обновляет Condition с set_sickness_condition() в Health по
  // накопленной дозе. Идемпотентен: существующее условие не дублируется,
  // severity только растёт. false — житель неизвестен, доза ниже порога или
  // условие не задано.
  bool sync_health(EntityId id, Health& health) const;

  // --- поле дозы -----------------------------------------------------------
  float dose_rate_at(Vec3i pos) const noexcept;

  // Максимум поля в чанке (16x16x16). Отдельной копии по чанкам нет.
  float chunk_max_dose(ChunkPos chunk) const noexcept;

  std::uint32_t active_tiles() const noexcept {
    return static_cast<std::uint32_t>(active_.size());
  }
  bool is_active(Vec3i pos) const noexcept;
  float total_field() const noexcept;

  // --- запуск --------------------------------------------------------------
  // Копит dt и запускает шаги по options().tick_seconds (1 Гц по умолчанию).
  void update(World& world, float dt_seconds);

  // Один шаг автомата (детерминизм в тестах и при фиксированном шаге sim).
  void tick(World& world);

  // --- события и статистика ------------------------------------------------
  const std::vector<RadiationEvent>& events() const noexcept {
    return events_;
  }
  void clear_events() noexcept {
    events_.clear();
  }
  std::uint32_t dropped_events() const noexcept {
    return dropped_events_;
  }

  std::uint64_t ticks() const noexcept {
    return ticks_;
  }
  std::uint64_t emitted_units() const noexcept {
    return emitted_units_;
  }
  float absorbed_dose() const noexcept {
    return absorbed_dose_;
  }

  // Сбрасывает поле, активное множество, источники, заражение, жителей,
  // события и статистику. Настройки (options, материалы, реестр, условие)
  // сохраняются — это «новый мир».
  void reset();

private:
  struct MaterialEntry {
    RadiationMaterialProps props{};
    bool resolved = false;
    bool explicit_set = false;
  };

  struct Source {
    Vec3i pos{};
    float rate = 0.0f;
    float half_life_s = 0.0f; // <= 0 — без распада
    std::uint32_t ticks_left = 0;
    bool alive = true;
  };

  struct ContaminationCell {
    Vec3i pos{};
    float amount = 0.0f;
    bool alive = true;
  };

  struct Actor {
    EntityId id = kNoEntity;
    Vec3i pos{};
    float shielding = 0.0f; // 0..1
    float dose = 0.0f;
    bool sickness_reported = false;
  };

  MaterialEntry entry_for(DefId material);
  // Горячий путь: ссылка на разрешённую запись без копирования. Вектор может
  // расти внутри вызова; ссылка валидна до следующего обращения к материалу.
  const MaterialEntry& resolved_entry(DefId material);
  float material_shielding(DefId material);
  float tile_shielding(World& world, Vec3i pos);

  void step_once(World& world, float dt_seconds);
  void ensure_grid(const World& world);
  bool in_grid(Vec3i p) const noexcept;
  std::size_t linear(Vec3i p) const noexcept;
  Vec3i pos_of(std::size_t index) const noexcept;

  void mark_active(std::size_t index);
  void apply_sources(World& world, float dt_seconds);
  void apply_contamination(float dt_seconds);
  void decay_field(float dt_seconds);
  void diffuse(World& world);
  void compact_field();
  void detect_hazards();
  void step_actors(float dt_seconds);

  void compact_sources();
  void compact_contamination();

  Actor* find_actor(EntityId id) noexcept;
  const Actor* find_actor(EntityId id) const noexcept;

  void push_event(const RadiationEvent& event);

  RadiationOptions options_{};
  Registry registry_{};
  bool has_registry_ = false;
  DefId sickness_condition_ = kInvalidDef;

  std::vector<MaterialEntry> by_material_;

  std::vector<Source> sources_;
  std::vector<ContaminationCell> contamination_;
  std::vector<Actor> actors_;

  // Поле дозы: плотный массив по тайлам. active_ хранит линейные индексы
  // тайлов с field > 0 (инвариант поддерживается compact_field()).
  std::vector<float> field_;
  std::vector<std::uint32_t> active_;
  std::vector<std::uint8_t> hazard_reported_;
  Vec3i size_{};

  std::vector<RadiationEvent> events_;
  std::uint32_t dropped_events_ = 0;

  float accumulator_ = 0.0f;
  std::uint64_t ticks_ = 0;
  std::uint64_t emitted_units_ = 0;
  float absorbed_dose_ = 0.0f;
};

} // namespace nd
