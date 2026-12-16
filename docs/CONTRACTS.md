# CONTRACTS — модули, зоны, интерфейсы

Документ описывает **границы между модулями** «Глубины». Кодеры работают
против этих интерфейсов и не меняют их. Изменения — только через `architect`
и отдельную задачу (см. `AGENTS.md` §3).

Статус: **v0.1, provisional до M2-гейта (2026-12-12)**. Заголовки —
`include/contracts/*.hpp`, схемы — `data/schema/*.schema.json`.

> v0.1 исправляет нереализуемость v0: у stateful-подсистем появился opaque
> `Impl`, `EntityId` больше не зависит от `__has_include`, EventBus получил
> per-thread арены и барьерный `dispatch()`, `SystemRate` покрывает 2 Гц и
> 0.1 Гц, JobBoard умеет `query`/`release`, поиск пути продолжается между
> тиками, единицы температуры/скоростей сведены к одному источнику. Полный
> список — §17.

---

## 1. Модули и зависимости

| Модуль | Заголовок | Зависит от | Кто владеет |
|---|---|---|---|
| core | `contracts/core.hpp` | — | core-кодер |
| data | `contracts/data.hpp` | core | data-кодер |
| world | `contracts/world.hpp` | core, data | world-кодер |
| worldgen | `contracts/worldgen.hpp` | core, data, world | worldgen-кодер |
| sim | `contracts/sim.hpp` | core, data, world, entities | sim-кодер |
| entities | `contracts/entities.hpp` | core, data | entities-кодер |
| industry | `contracts/industry.hpp` | core, data, world, entities | industry-кодер |
| combat | `contracts/combat.hpp` | core, data, world, entities, sim | combat-кодер |
| economy | `contracts/economy.hpp` | core, data, worldgen | economy-кодер |
| render | `contracts/render.hpp` | core, world | render-кодер |
| ui_bridge | `contracts/ui_bridge.hpp` | всё | ui-кодер + integrator |
| ml | `contracts/ml.hpp` | core | ml-кодер |
| modding | `contracts/modding.hpp` | core, data | modding-кодер |
| save | `contracts/save.hpp` | всё | save-кодер |

Запрещённые зависимости:

- `world` не знает про `combat`;
- `industry` не знает про `ui_bridge`;
- `render` не мутирует мир;
- `ml` не вызывается из горячего цикла синхронно;
- `sim` не лезет во внутренности `industry`, только через контракт;
- межмодульные включения — только `include/contracts/**`, не `src/<module>/**`.

### 1.1. Уровни стабильности

| Уровень | Контракты | Правило изменения |
|---|---|---|
| `provisional` (M2-гейт) | `core`, `data` (v0.2), `world`, `sim` | Остаются provisional до гейта M2. До гейта допустимы ломающие правки отдельной задачей архитектора + пересборка зон. После M2 гейта замораживаются: только задача архитектора + перезапуск затронутых задач с новым baseline |
| `provisional` | остальные | Можно менять без перезапуска, если сигнатуры не ломаются; пересборка зон обязательна |

Уровень указан в шапке каждого заголовка. Это компромисс: горячие контракты
(тик, мир, работы, данные) станут frozen на гейте M2, остальные остаются
версионируемыми, чтобы не сжигать батчи на каждой правке. До M2 ни один
контракт не считается frozen: заглушки T0.9 ещё не покрывают поведение, а
`data`/`industry` уже получили borrowed `Impl` (зона B) и могут меняться без
перезапуска задач. `data` сейчас **v0.2** (DF-grounded body/material/creature/
recipe/machine/faction + syndrome/interaction/plant), но по-прежнему
provisional до M2.

---

## 2. core.hpp (provisional до M2)

Базовые типы, время, события, RNG, задачи, архив, доступы.

```cpp
#include <entt/entt.hpp>

using EntityId = entt::entity;      // безусловно; fallback удалён (ADR-0012)
using DefId = std::uint16_t;        // стабильный id внутри набора дефов
using Tick = std::uint64_t;         // 20 Гц база
using JobId = std::uint32_t;
using TagId = std::uint16_t;
using BodyPlanId = std::uint16_t;
using BodyPartId = std::uint16_t;
using FactionId = std::uint16_t;
using SkillId = std::uint16_t;
using SignalId = std::uint16_t;

inline constexpr std::uint32_t kBaseTickHz = 20;
inline constexpr DefId kInvalidDef = 0;             // id 0 = «нет»
inline constexpr EntityId kNoEntity = entt::null;   // == 0xFFFFFFFF

// Единицы: хранение — тайлы (Vec3i + Vec2f), физика — метры (Vec3f).
struct Vec3i { std::int16_t x = 0, y = 0, z = 0; }; // тайлы
struct Vec2f { float x = 0.0f, y = 0.0f; };         // смещение в тайлах
struct Vec3f { float x = 0.0f, y = 0.0f, z = 0.0f; }; // метры / м/с

// Температура: единый источник единиц в core.hpp, не в world.hpp.
inline constexpr double kKelvinPerDeciKelvin = 0.1;
inline constexpr std::uint16_t kInvalidTemperatureDk = 0xFFFF; // «не отслеживается»
inline constexpr std::uint16_t kMaxTemperatureDk = 0xFFFE;     // 6553.4 K
inline constexpr std::uint16_t kRoomTemperatureDk = 2932;      // 20.0 °C
constexpr double dk_to_kelvin(std::uint16_t);
constexpr std::uint16_t kelvin_to_dk(double);   // клампится в [0, kMaxTemperatureDk]

// Archive: владеет storage в обе стороны, проверяет границы, не бросает.
inline constexpr std::uint32_t kArchiveEndianTag = 0x01020304u;
struct Archive {
  bool writing = false;
  bool failed = false;               // sticky; выставляется при выходе за границы
  std::vector<std::byte> storage;
  std::size_t position = 0;
  void bytes(void* data, std::size_t size);
  template <class T> void field(T& value) { bytes(&value, sizeof(T)); }
  void string(std::string& value);
  bool ok() const noexcept;
  bool bounds(std::size_t count) const noexcept;
};

struct Rng {                       // не потокобезопасен, свой на систему
  std::uint64_t state = 0;
  std::uint32_t next_u32();
  float next_float();              // [0,1)
  int range(int lo, int hi);       // включительно
};

enum class EventId : std::uint16_t {
  None = 0, TickBegin = 1, TickEnd = 2, SaveRequested = 3, LoadCompleted = 4,
};  // 1..999 — core; модули получают диапазоны с 1000

struct EventBus {                  // stateful: per-thread арены + dispatch на барьере
  struct Impl; Impl* impl = nullptr;
  EventBus() noexcept = default;
  ~EventBus();
  EventBus(const EventBus&) = delete;
  EventBus& operator=(const EventBus&) = delete;
  EventBus(EventBus&&) noexcept;
  EventBus& operator=(EventBus&&) noexcept;

  using Handler = void (*)(void* owner, const void* payload, std::size_t size);
  void publish(EventId id, const void* payload, std::size_t size); // копия в арену потока
  void subscribe(EventId id, void* owner, Handler fn);
  void unsubscribe(EventId id, void* owner);
  void dispatch();                 // мерж арен и вызов хендлеров на потоке-диспетчере
  template <class T> void publish(EventId id, const T& payload);
};

enum class TaskPriority : std::uint8_t { High = 0, Normal = 1, Low = 2 };
using TaskFn = void (*)(void* context);   // context не бывает null

struct TaskPool {                  // stateful: потоки/очереди за Impl
  struct Impl; Impl* impl = nullptr;
  TaskPool() noexcept = default;
  ~TaskPool();
  TaskPool(const TaskPool&) = delete;
  TaskPool& operator=(const TaskPool&) = delete;
  TaskPool(TaskPool&&) noexcept;
  TaskPool& operator=(TaskPool&&) noexcept;

  void submit(TaskFn fn, TaskPriority prio = TaskPriority::Normal);
  void submit(TaskFn fn, void* context, TaskPriority prio = TaskPriority::Normal);
  void wait_all();
};

enum class SystemRate : std::uint8_t {
  Hz20 = 0, Hz10 = 1, Hz4 = 2, Hz1 = 3, HzHalf = 4,
  Hz2 = 5,      // каждые 10 тиков: работа, переноска, стройка
  HzTenth = 6,  // каждые 200 тиков: растения и животные
};
std::uint32_t system_rate_interval_ticks(SystemRate) noexcept;  // в тиках 20 Гц
float system_rate_hz(SystemRate) noexcept;

struct AccessSet {                // отсортированные уникальные component id
  std::vector<std::uint32_t> components;
  bool contains(std::uint32_t component) const noexcept;
};

struct Clock {
  Tick tick = 0;
  std::uint32_t tick_in_day = 0;  // 0..1199
  std::uint32_t day = 1;          // 1..28
  std::uint32_t month = 1;        // 1..12
  std::uint32_t year = 1;
};
```

Правила:

- `EntityId` — всегда `entt::entity`; EnTT приходит через FetchContent
  (`neon_deps`), fallback `uint32_t` и `ND_CONTRACTS_HAVE_ENTT` удалены.
  `kNoEntity == entt::null`.
- `EntityId` не хранится дольше сущности; EnTT хранит version сам. В
  долгоживущих структурах (пути, задания) хранится числовое значение и
  проверяется через реестр перед использованием.
- `DefId` стабилен только внутри набора дефов; в сохранении пишется строка
  `namespace:name` и хеш набора.
- `Archive` не шарится между потоками; модуль пишет и читает поля симметрично,
  версия формата — в `SaveHeader`. Выход за границы выставляет `failed`;
  вызывающий проверяет `ok()`/`bounds()` и отбрасывает блок.
- Payload события копируется в **арену потока-публикатора** и живёт до
  `dispatch()` на барьере тика. Хендлеры выполняются на потоке-диспетчере, а не
  на потоке-публикаторе; подписчик обязан снять копию, если хранит данные
  дольше тика. `subscribe`/`unsubscribe` — только до тика или на барьере.
- `Rng` — отдельный экземпляр на систему с явным сидом.
- `TaskFn` не блокируется и не бросает; контекст выделяет планировщик.
- Stateful-подсистемы делятся на два вида владения:
  * **владеющие** (`EventBus`, `TaskPool`, `World`, `SpatialIndex`,
    `PathSearch`, `JobBoard`, `Scheduler`, `SaveWriter`): `struct Impl;
    Impl* impl`; создаёт/освобождает модуль-владелец; копирование запрещено,
    перемещение разрешено;
  * **borrowed view** (`data::Registry`, `industry::PowerGrid`/`PipeNetwork`/
    `SignalNetwork`): приватный `Impl*`/`const Impl*`, handle копируется, но
    состояние принадлежит модулю и контрактом не освобождается.
  `Impl` объявлен, но не определён в контракте — реализация живёт в
  `src/<module>`.

---

## 3. data.hpp v0.2 (provisional до M2; заголовок правит зона B)

Дефы и реестр. Все записи неизменяемы после загрузки; `key` — строка только на
границе, в горячем коде — `(DefKind, DefId)`. `DefId` стабилен только внутри
своего namespace; полный ключ — `namespace:name`. `Registry` — borrowed-вид на
состояние, которым владеет data-модуль (`const Impl*`): handle копируется, но
дефы и таблицы контракт не освобождает. v0.2 добавляет DF-композицию тела,
атаки/физиологию существ, фазы/прочность материалов, селекторы реагентов,
порты станков, политику фракций и реестры `Syndrome`/`Interaction`/`Plant`.
Схемы данных — 19 (см. §14).

### 3.1. Вспомогательные перечисления

```cpp
using TraitId = std::uint16_t;
using BodyPartCategoryId = std::uint16_t; // registry-assigned, 0 = none
using BodyPartTypeId = std::uint16_t;     // registry-assigned, 0 = none

enum class DefKind : std::uint8_t {   // один DefId-space на namespace
  Material, Item, Creature, Recipe, Machine, Faction, BodyPlan,
  Condition, Thought, Skill, Fluid, Gas, Tool, Event,
  Syndrome, Interaction, Plant, Count
};
constexpr bool is_valid_def_kind(DefKind) noexcept;
constexpr const char* def_kind_prefix(DefKind) noexcept;  // "material", ...

enum class ItemCategory : std::uint8_t { Misc, Weapon, Ammo, Tool, Food, Drink,
  Medicine, Material, Component, Container, Clothing, Armor, Fuel, Electronics,
  Blueprint, Count };
enum class WoundType : std::uint8_t { Blunt, Cut, Stab, Gunshot, Burn, Frostbite,
  Crush, Explosive, Bite, Acid, Count };
enum class NeedKind : std::uint8_t { Hunger, Thirst, Sleep, Comfort, Hygiene,
  Social, Fun, Safety, Count };
enum class Diet : std::uint8_t { Herbivore, Carnivore, Omnivore };
enum class BodyFunction : std::uint32_t { /* 9 битов, см. data.hpp */ };
enum class ContractKind : std::uint8_t { Delivery, Escort, Purchase, Hunt, Recon, Count };
enum class PowerNodeKind : std::uint8_t { Generator, Battery, Substation };
enum class ConditionKind : std::uint8_t { Bleeding, Pain, Shock, Infection,
  Necrosis, Sepsis, Fracture, Dislocation, Concussion, Edema, Dehydration,
  Starvation, Hypothermia, Hyperthermia, Poisoning, Radiation, Addiction,
  MentalBreak, Count };
enum class EventCategory : std::uint8_t { Local, Settlement, Regional, Count };

// v0.2 enums
enum class MaterialState : std::uint8_t { Solid, Liquid, Gas, Powder, Count };
enum class EdibleFlag : std::uint8_t { Raw = 1u << 0, Cooked = 1u << 1, Vermin = 1u << 2 };
enum class BodyPartSide : std::uint8_t { None, Left, Right, Center };
enum class BodyPartPosition : std::uint8_t { None, Above, Below, Front, Back,
  Embedded, Internal, Socket, Aperture };
enum class BodyPartRelation : std::uint16_t { /* mask: ConnectsToParent,
  ConnectsToCategory, Contains, AttachedTo, Grasp, Stance, Thought, Sight,
  Smell, Breathe, Circulation, Nervous, Skeleton, Digit, Small */ };
enum class TissueShape : std::uint8_t { Layer, Strands, Scales, Feathers, Count };
enum class TissueFlag : std::uint16_t { /* Vascular, Pain, Insulation,
  Structural, Functional, Connects, Cosmetic, Settable, Splintable */ };
enum class BodySelectorBy : std::uint8_t { Part, Category, Type };
enum class AttackPriority : std::uint8_t { Main, Second, Third };
enum class AttackFlag : std::uint16_t { Edge = 1u << 0, Latch = 1u << 1, NoMulti = 1u << 2 };
enum class GaitKind : std::uint8_t { Walk, Run, Sprint, Crawl, Climb, Swim, Fly, Count };
enum class CreatureAbility : std::uint8_t { Fly, Swim, Amphibious, Climb, Web,
  FireImmune, Venom, Echolocation, Count };
enum class BreathMedium : std::uint8_t { Air, Water };
enum class ProductUnits : std::uint8_t { Count, Milliliters, Liters, Grams };
enum class MachinePortKind : std::uint8_t { Item, Fluid, Gas };
enum class FactionSuccession : std::uint8_t { Appointment, Inheritance, Election, Trial, Count };
enum class FactionResponsibility : std::uint16_t { /* mask: Leadership, Military,
  Trade, Justice, Diplomacy, Religion, Labor, Research */ };
enum class SyndromeRoute : std::uint8_t { Injected = 1u << 0, Inhaled = 1u << 1,
  Ingested = 1u << 2, Contact = 1u << 3 };
enum class InteractionSource : std::uint8_t { CreatureAction, Count };
enum class InteractionEffect : std::uint8_t { Clean, Contact, MaterialEmission, Hide, Count };
enum class SeasonFlag : std::uint8_t { Spring = 1u << 0, Summer = 1u << 1,
  Autumn = 1u << 2, Winter = 1u << 3 };

struct NeedRate { NeedKind need; float per_game_hour; };  // пункты/игровой час
```

Значения перечислений входят в формат дефов: добавлять перед `Count`, не
перенумеровывать. `NeedKind::Count` также значит «мысль не привязана к
потребности» в `ThoughtDef::need`.

### 3.2. Записи

Все «крупные» дефы имеют `DefId id`, `key` и `name_key`; у большинства есть
`desc_key`. Полные поля — в `data.hpp`, здесь — контрактные акценты.

```cpp
// Фазы материала: solid/liquid/gas/powder, каждая с name_key/color/density.
struct MaterialPhase { std::string name_key; std::uint32_t color; float density_kg_m3; };
struct StressProps { float yield_pa, fracture_pa, strain_at_yield; };
struct ReactionProduct { std::uint16_t reaction_class; DefId material; };
struct PhaseLinks { DefId liquid_fluid; DefId gas_fluid; };

struct MaterialDef {
  // идентичность + базовые SI-поля (density, hardness, elastic_modulus_pa,
  // melting_k/boiling_k/ignition_k, conductivity_*, specific_heat_*, radiation,
  // toxicity, value, color);
  // прочность: tensile/compressive/shear + fracture/strain + torsion/bending/impact;
  // max_edge, absorption, heat_damage_k, cold_damage_k, fixed_temp_k;
  // phases[4] (MaterialState), reaction_classes[], reaction_products[],
  // rots, miasma, edible (EdibleMask), phase_links, tags;
};

struct ItemStack { /* 12 байт: def, material, quality, count, durability, record */ };
struct ItemRecord { DefId recipe; EntityId maker; Tick created_tick; std::uint16_t origin_site; };

struct WeaponDef { float damage, penetration, accuracy, range_m, fire_rate_per_s;
                   std::uint16_t magazine; std::string ammo; };
struct FoodDef { float calories_kcal, water_ml, spoilage_s; };
struct ToolStats { SkillId skill; float efficiency; };  // per-item, в ItemDef
struct ContainerDef { float capacity_l; std::uint16_t slots; };
struct ItemDef { /* category, mass_kg, volume_l, stack_max, max_durability,
                    color, tags; optional weapon/food/tool/container */ };

// --- Body plans: композиция + ткани -------------------------------------
struct TissueTemplateRef {
  DefId tissue_template; // 0 = anonymous layer
  DefId material;        // 0 = материал шаблона
  float thickness_relative;
  std::uint8_t order;
  TissueShape shape;
  TissueFlagMask flags;
};
struct BodyPartDef {
  BodyPartId id, parent;              // parent 0 = корень
  std::string name_key;
  BodyPartCategoryId category;        // 0 = none
  BodyPartTypeId type;                // 0 = none
  BodyPartSide side;
  BodyPartPosition position;
  BodyPartRelationMask relations;     // mask
  float relative_size;
  std::vector<TissueTemplateRef> tissues; // упорядочены снаружи внутрь
  bool has_fast_tissues;              // стандартный humanoid fast path
  std::uint32_t functions;            // mask BodyFunction
  bool vital;
};
struct BodyPlanDef {
  BodyPlanId id; std::string key, name_key, desc_key;
  std::vector<BodyPlanId> includes;   // композиция, загружается раньше
  std::vector<BodyPartDef> parts;
};

// --- Creatures -----------------------------------------------------------
struct BodyPartSelector { BodySelectorBy by; BodyPartId part;
                          BodyPartCategoryId category; BodyPartTypeId type; };
struct AttackInject { DefId material; MaterialState state; std::uint16_t amount;
                      std::uint8_t pct; };
struct CreatureAttack {
  std::string verb, verb_plural; SkillId skill; BodyPartSelector selector;
  std::uint8_t contact_pct, penetration_pct, prepare_ticks, recover_ticks;
  AttackPriority priority; AttackFlagMask flags; float velocity_mod;
  std::optional<AttackInject> inject;
};
struct GaitDef { GaitKind kind; float speed_m_s[6]; }; // walk/run/sprint/crawl/climb/swim
struct BodySizePoint { std::uint16_t year, day; float size; };
struct CasteDef { DefId id; std::string key, name_key; bool male, female;
                  float size_multiplier; std::vector<TraitId> traits; };
struct TemperatureBand { std::uint16_t min_dk, max_dk; };
struct VisionDef { float range_m, low_light_m; };
struct BreathDef { BreathMedium medium; float capacity_l; };

struct CreatureDef {
  // body, size, need_rates, traits, diet, move_speed_m_s;
  // attacks[] (CreatureAttack), gaits[] (GaitDef), body_size_curve[],
  // max_age (years), castes[], homeotherm_dk (0 = ectotherm),
  // comfort_band_dk (TemperatureBand), vision, breath, abilities[], tags;
};

// --- Recipes: селекторы реагентов и вероятностные продукты --------------
struct ReagentSelector {
  DefKind kind;              // Item, Fluid, Gas, Material
  DefId def, material; TagId tag; std::uint16_t reaction_class, body_component;
  DefId contains; std::uint16_t count;
  bool empty, unrotten, has_edge, preserve;
};
struct ProductDef {
  std::uint8_t probability_pct; std::uint16_t count;
  DefKind kind; DefId def, material; std::uint8_t from_reagent;
  bool to_container; ProductUnits units;
};
struct RecipeDef {
  std::string key, name_key, desc_key;
  std::vector<ReagentSelector> inputs;
  std::vector<ProductDef> outputs, byproducts;
  bool fuel; std::vector<DefId> tools;
  float heat_required_k, work_seconds, power_w, heat_w;
  SkillId skill; std::uint8_t skill_level;
  std::vector<TagId> categories, machine_tags;
};

// --- Machines ------------------------------------------------------------
struct MachinePort { Vec3i direction; MachinePortKind kind; float capacity;
                     std::vector<TagId> filter_tags; };
struct MachineDef {
  std::string key, name_key, desc_key; Vec3i size;
  /* build_cost: массив stack-строк {kind,def,material,count}; build_labor */
  std::uint32_t build_labor;
  SkillId build_skill; Vec3i work_location;
  float power_produce_w, power_demand_w, heat_w;
  std::uint16_t operating_temp_dk;
  std::int16_t fuel_slot;   // -1 = нет
  std::uint8_t tool_slots;
  std::vector<MachinePort> ports;
  std::vector<SkillId> allowed_skills;
  std::uint16_t queue;
  std::vector<TagId> recipe_tags, tags;
};

// --- Factions ------------------------------------------------------------
struct FactionPosition {
  std::uint16_t number; FactionSuccession succession;
  FactionResponsibilityMask responsibilities;
  std::uint16_t appointed_by; bool squad; std::vector<TagId> requirements;
};
struct FactionDef {
  std::string key, name_key, desc_key, archetype;
  float aggression, trade; std::uint8_t tech_level;
  std::vector<std::uint16_t> ethics, values;
  std::vector<FactionPosition> positions;
  std::vector<DefId> currencies;
  std::vector<std::uint16_t> permitted_jobs; // JobKind как uint16
  /* equipment: массив stack-строк {kind,def,material,count} */
  std::vector<std::uint16_t> sites, biomes, religions;
  std::uint32_t max_pop;
  std::vector<TagId> tags;
};

// --- Conditions / thoughts / skills / fluids / gases / tools / events ---
struct ConditionDef { ConditionKind kind; float max_severity, decay_per_hour;
                      bool lethal; std::vector<TagId> tags; };
struct ThoughtDef { std::int16_t weight; float decay_per_day;
                    std::uint32_t duration_ticks; NeedKind need;
                    std::vector<TagId> tags; };
struct SkillDef { SkillId id; std::uint8_t max_level; std::vector<TagId> tags; };
struct FluidDef { float density_kg_m3, viscosity_mpa_s, specific_heat_j_kgk,
                  thermal_conductivity_w_mk, freezing_k, boiling_k,
                  toxicity, flammability; std::uint32_t color;
                  std::vector<TagId> tags; };
struct GasDef { float molar_mass_g_mol, density_kg_m3, ignition_k, toxicity;
                bool asphyxiant; std::uint32_t color; std::vector<TagId> tags; };
struct ToolDef { SkillId skill; float efficiency; std::vector<TagId> tags; };
struct EventDef { EventCategory category; float weight;
                  std::uint32_t cooldown_days; std::vector<TagId> tags; };

// --- Syndrome / interaction / plant (v0.2) -------------------------------
struct SyndromeEffect {
  DefId condition; std::uint8_t severity, probability_pct;
  std::uint16_t start_ticks, peak_ticks, end_ticks; // end 0 = never ends
  bool resistable, size_dilutes; BodyPartSelector body_selector;
};
struct SyndromeDef {
  SyndromeRouteMask routes; std::vector<DefId> immune_creatures;
  std::vector<std::uint16_t> immune_classes; std::uint32_t dose;
  std::vector<SyndromeEffect> effects; std::vector<TagId> tags;
};
struct InteractionTarget { std::uint8_t role; DefKind kind;
                           std::uint16_t location; bool manual_input; };
struct InteractionDef { InteractionSource source;
                        std::vector<InteractionTarget> targets;
                        InteractionEffect effect; std::vector<TagId> tags; };
struct PlantGrowth { std::uint8_t stage; std::uint32_t grow_ticks;
                     DefId item, material; };
struct PlantSeed { DefId item; std::uint16_t amount; SkillId skill; };
struct PlantDef { std::vector<PlantGrowth> growths; SeasonMask seasons;
                  std::vector<std::uint16_t> biomes;
                  std::vector<PlantSeed> seeds;
                  /* byproducts: массив stack-строк {kind,def,material,count} */
                  std::vector<TagId> tags; };

// 17 альтернатив: Material…Event + Syndrome/Interaction/Plant.
using DefRef = std::variant<const MaterialDef*, /* ... */, const PlantDef*>;

class Registry {                              // borrowed view над data-модулем
 public:
  struct Impl;
  Registry() noexcept = default;
  explicit constexpr Registry(const Impl* impl) noexcept; // handle копируется

  const MaterialDef* material(DefId) const;
  const ItemDef* item(DefId) const;
  const CreatureDef* creature(DefId) const;
  const RecipeDef* recipe(DefId) const;
  const MachineDef* machine(DefId) const;
  const FactionDef* faction(DefId) const;
  const BodyPlanDef* body_plan(BodyPlanId) const;
  const ConditionDef* condition(DefId) const;
  const ThoughtDef* thought(DefId) const;
  const SkillDef* skill(SkillId) const;
  const FluidDef* fluid(DefId) const;
  const GasDef* gas(DefId) const;
  const ToolDef* tool(DefId) const;
  const EventDef* event(DefId) const;
  const SyndromeDef* syndrome(DefId) const;
  const InteractionDef* interaction(DefId) const;
  const PlantDef* plant(DefId) const;
  const TagId* tag(std::string_view key) const;

  std::optional<DefRef> def(DefKind kind, DefId id) const;
  DefId find(std::string_view key) const;             // "material:steel"
  DefId find(DefKind kind, std::string_view name) const;
};
```

`ItemStack`: `def/material` — 16-битные id, `quality` 0..4, `count` 1..255,
`durability` 0 — без износа, `record` — 1-based индекс `ItemRecord` (0 = нет).
`sizeof`/`alignof` зафиксированы `static_assert` (12/4). Простая строка
`{kind,def,material,count}` — 8 байт, `kind` выбирает namespace; используется
для стоимости постройки, снаряжения фракций и побочных продуктов растений, а
не для рецептов (там `ReagentSelector`/`ProductDef`).

---

## 4. world.hpp (provisional до M2)

Тайлы — плотные массивы, не сущности. Чанк 16×16×16. Хранение координат —
тайлы; физика — метры.

```cpp
// Физический размер тайла (SPEC §2.2). Хранение — тайлы, физика — метры.
inline constexpr float kTileSizeX = 2.0f;  // м
inline constexpr float kTileSizeY = 2.0f;  // м
inline constexpr float kTileSizeZ = 2.5f;  // м

struct Tile {                    // 16 байт, static_assert по размеру и offsetof
  std::uint8_t type, liquid, liquid_level, gas, gas_conc, light;
  std::uint16_t flags;
  std::uint16_t material;        // MaterialId
  std::uint16_t temperature_dk = kRoomTemperatureDk; // деци-Кельвин
  std::uint32_t reserved;
};

// Единицы и конвертеры температуры — в core.hpp (единый источник):
//   kInvalidTemperatureDk = 0xFFFF, kMaxTemperatureDk = 0xFFFE,
//   kRoomTemperatureDk = 2932 (20.0 °C), dk_to_kelvin/kelvin_to_dk.
// Tile по умолчанию создаётся при комнатной температуре.

struct ChunkPos { std::int16_t x, y, z; };
struct Chunk {
  static constexpr int SIZE = 16;
  static constexpr int TILE_COUNT = 4096;
  std::array<Tile, TILE_COUNT> tiles;
  std::vector<std::uint16_t> fluid_active, temp_active, gas_active;
  std::uint32_t version;
  std::uint16_t flags;           // kChunkFlagDirty/Sleeping/HasEntities
};

struct World {                   // stateful: чанки и активные множества за Impl
  struct Impl; Impl* impl = nullptr;
  Vec3i size;
  World() noexcept = default;
  ~World();
  World(const World&) = delete;
  World& operator=(const World&) = delete;
  World(World&&) noexcept;
  World& operator=(World&&) noexcept;

  Tile& at(Vec3i); const Tile& at(Vec3i) const;
  Chunk* chunk(ChunkPos);
  bool in_bounds(Vec3i) const;
  void mark_dirty(Vec3i);
};

using PathSearchId = std::uint32_t;
inline constexpr PathSearchId kInvalidPathSearch = 0;

struct PathRequest {             // admission control; состояние не теряется
  PathSearchId search_id;        // выдан PathService, 0 = ещё не назначен
  Vec3i from, to;
  std::uint32_t agent;           // числовое значение EntityId, проверить в реестре
  std::uint16_t max_cost;
  std::uint8_t traffic_class;
  std::uint8_t priority;         // 0 = высокий
  std::uint32_t deadline_tick;   // после — отмена
  std::uint32_t budget_nodes;    // квота узлов на этот тик
};
struct PathResult {
  PathSearchId search_id = kInvalidPathSearch; // связь с PathSearch
  std::vector<Vec3i> points;     // во владении результата
  std::uint32_t cost;
  bool found;
  bool partial;                  // time-sliced: продолжить на следующем тике
};

struct PathSearch {              // resumable: open set/parent links за Impl
  struct Impl; Impl* impl = nullptr;
  PathSearchId search_id;
  bool done = false;
  PathSearch() noexcept = default;
  ~PathSearch();
  PathSearch(const PathSearch&) = delete;
  PathSearch& operator=(const PathSearch&) = delete;
  PathSearch(PathSearch&&) noexcept;
  PathSearch& operator=(PathSearch&&) noexcept;

  // Расширяет не более budget_nodes узлов и возвращает срез; между тиками
  // объект сохраняется, поэтому partial-поиск продолжается, а не начинается заново.
  PathResult step(std::uint32_t budget_nodes);
};

struct SpatialIndex {            // stateful: hash/grid за Impl
  struct Impl; Impl* impl = nullptr;
  SpatialIndex() noexcept = default;
  ~SpatialIndex();
  SpatialIndex(const SpatialIndex&) = delete;
  SpatialIndex& operator=(const SpatialIndex&) = delete;
  SpatialIndex(SpatialIndex&&) noexcept;
  SpatialIndex& operator=(SpatialIndex&&) noexcept;

  void insert(EntityId, Vec3i);
  void update(EntityId, Vec3i);
  void remove(EntityId);
  void query_radius(Vec3i center, float radius, std::vector<EntityId>& out) const;
};
```

Флаги чанка: `kChunkFlagDirty = 1<<0`, `kChunkFlagSleeping = 1<<1`,
`kChunkFlagHasEntities = 1<<2`.

Диффузия температуры считает `float`-аккумулятор на активный чанк, иначе
приращения меньше 0.1 K «застревают». JSON и UI используют K/°C. `Tile`
инициализируется `kRoomTemperatureDk`; `kInvalidTemperatureDk` — только
маркер «не отслеживается», а не физическое значение.

---

## 4a. worldgen.hpp (provisional)

```cpp
struct SiteParams { Vec3i size; std::uint64_t seed; std::int16_t surface_z; std::uint32_t region_cell; };
struct WorldCell {
  std::uint8_t biome;
  std::uint16_t elevation_m, moisture, temperature_dk;
  FactionId faction;             // 0 = ничья
  std::uint32_t site_flags;
};
struct WorldMap { std::int32_t width, height; std::vector<WorldCell> cells; };
struct HistoryEvent {
  std::uint32_t year; std::uint16_t kind; FactionId a, b;
  std::uint32_t site, payload;
};
```

`worldgen` не зависит от `sim` и `combat`; только `core`, `data`, `world`.

---

## 5. sim.hpp (provisional до M2)

```cpp
struct Needs {                    // 8 байт; порядок = NeedKind
  std::uint8_t hunger, thirst, sleep, comfort, hygiene, social, fun, safety;
};
struct Mood  { std::int16_t stress, mood; };            // 0..100, -100..100
struct Personality { std::array<std::uint8_t,50> facets; std::array<std::uint8_t,12> values; };
struct Thought { DefId id; std::int16_t weight; Tick expires_tick; EntityId about; };

enum class JobKind : std::uint16_t {
  Dig, Chop, Build, Deconstruct, Smooth, Haul, Clean, Cook, Farm, Craft,
  Repair, Medical, Train, Patrol, Guard, Study, Rest, Count
};
struct JobRegion { Vec3i center; std::uint16_t radius; }; // radius 0 = без границ
struct Job {
  JobId id; JobKind kind; EntityId assignee; Vec3i target;
  std::uint32_t work_total, work_done;
  std::uint8_t priority;          // 1..5
  std::uint16_t filter;           // 0 = любой
};
struct JobBoard {                 // stateful: очередь и индексы за Impl
  struct Impl; Impl* impl = nullptr;
  JobBoard() noexcept = default;
  ~JobBoard();
  JobBoard(const JobBoard&) = delete;
  JobBoard& operator=(const JobBoard&) = delete;
  JobBoard(JobBoard&&) noexcept;
  JobBoard& operator=(JobBoard&&) noexcept;

  JobId create(JobKind, Vec3i);
  bool claim(JobId, EntityId);
  void complete(JobId);
  void release(JobId);            // снять исполнителя, вернуть работу в пул
  void cancel(JobId);
  const Job* get(JobId) const;
  // kind == JobKind::Count — любой вид; out очищается.
  void query(JobKind kind, std::uint16_t filter, JobRegion region,
             std::vector<JobId>& out) const;
};

// Контекст одного вызова системы. Все указатели borrowed и живы только на
// время вызова. dt — секунды с прошлого вызова ЭТОЙ системы (1/rate);
// speed — множитель скорости симуляции (1/2/4/8).
struct SystemContext {
  World* world;
  Registry* registry;             // неизменяемый реестр дефов
  EventBus* events;
  TaskPool* tasks;
  Rng* rng;                       // детерминированный RNG системы
  Clock clock;
  float dt;
  int speed;
};

using SystemFn = void (*)(SystemContext& ctx, void* user);

struct SystemDesc {
  const char* name;
  SystemRate rate;
  float budget_ms;                // wall-time на вызов
  float max_cpu_ms;               // суммарный CPU на тик
  AccessSet read, write;
  SystemFn fn;                    // получает SystemContext& и user
  void* user;                     // borrowed state системы, возвращается в fn
};
struct Scheduler {                // stateful: таблица систем и граф за Impl
  struct Impl; Impl* impl = nullptr;
  Scheduler() noexcept = default;
  ~Scheduler();
  Scheduler(const Scheduler&) = delete;
  Scheduler& operator=(const Scheduler&) = delete;
  Scheduler(Scheduler&&) noexcept;
  Scheduler& operator=(Scheduler&&) noexcept;

  void register_system(SystemDesc desc);
  void tick(SystemContext& ctx);
};
```

Система без `budget_ms`/`max_cpu_ms` не регистрируется (CI-проверка).
`SystemRate` покрывает 2 Гц (работа/переноска/стройка) и 0.1 Гц (растения и
животные), см. §2 и `docs/SPEC.md` §3.

---

## 6. entities.hpp (provisional)

```cpp
inline constexpr std::uint8_t kDefaultTissueLayerCount = 6;
inline constexpr std::size_t kMaxTissueLayers = 8;   // capacity, not a target
inline constexpr std::uint8_t kNoTissueLayer = 0xFF; // "not localised"
inline constexpr std::uint16_t kBodyTemperatureDk = 3101; // 36.95 °C, Health default

struct Position { Vec3i tile; Vec2f sub; };   // хранение: тайлы; sub в тайлах
struct Velocity { Vec3f v; };                 // физика: метры/с

struct TissueLayer { float thickness_m; float integrity; };  // integrity 0..1
struct BodyPart {
  BodyPartId id, parent;
  float size;
  std::array<TissueLayer, kMaxTissueLayers> tissues; // valid prefix [0, tissue_count)
  std::uint8_t tissue_count = kDefaultTissueLayerCount;
  std::uint32_t functions;
  bool vital;
  // category/type/side/position/relations живут в BodyPartDef (data v0.2),
  // а не в runtime-компоненте.
};
struct Body { BodyPlanId plan; std::vector<BodyPart> parts; };

struct Wound {
  WoundType type; BodyPartId part;
  float depth, size;            // метры
  float bleeding, pain, infection;  // 0..1
  std::uint32_t created_tick;

  // v0.2 (DF-parity), добавлено в конец:
  std::uint8_t tissue_layer = kNoTissueLayer; // индекс в BodyPart::tissues
  bool severed = false;         // часть отделена/разрушена
  bool arterial = false;        // вскрыта артерия
  float nerve_damage = 0.0f;    // 0..1
};
static_assert(sizeof(Wound) == 36); // save-format input

struct Condition { DefId id; float severity; std::uint32_t expires_tick; };
struct Health {
  float blood, pain, shock, consciousness;  // 0..1
  std::vector<Wound> wounds;
  std::vector<Condition> conditions;

  // v0.2, добавлено в конец:
  float oxygen = 1.0f;                               // 0..1
  std::uint16_t temperature_dk = kBodyTemperatureDk; // деци-Кельвин
  float dizziness = 0.0f;                            // 0..1
  float nausea = 0.0f;                               // 0..1
  float grime = 0.0f;                                // 0..1, поверхностная грязь
};

struct Item {                   // предмет-сущность; лента использует ItemStack
  DefId def, material;
  std::uint8_t quality;
  std::uint16_t durability, stack;
  std::uint16_t temperature_dk; // деци-Кельвин, как у Tile; kRoomTemperatureDk по умолчанию
  EntityId container;
};
struct Inventory  { std::vector<EntityId> items; };
struct Equipment  { EntityId weapon, armor, helmet, backpack; };
struct Relationship { EntityId other; std::int16_t opinion; std::uint8_t flags; };
```

Горячие контейнеры (`Wound`, `Condition`, `Thought`, `Inventory`) используют
SBO 8–16 элементов с overflow-ареной (docs/ARCHITECTURE.md §3). Раны и `Health`
остаются плоскими/trivially copyable: новые поля только дописаны в конец, а
`BodyPart` не аллоцирует в тике. Планы с числом тканей больше
`kMaxTissueLayers` загрузчик обязан отвергать, а не обрезать.

### 6.1. Заморозка M47-ARCH-01: Wound/close_wound, владение `temperature_dk`, синтетический id жертвы

Статус: **зафиксировано** (`M47-ARCH-01`, опора на `D-004`, `D-015`, `D-016`,
`D-017`, `D-022`; полный текст — `docs/adr/0017-m47-health-scars-justice-contract-freeze.md`).
Сигнатуры и `sizeof(Wound)` не меняются; `entities.hpp` остаётся provisional
без ABI-правок.

1. **`Wound` не меняется — 36 байт.** `static_assert(sizeof(Wound) == 36)` и
   `is_trivially_copyable_v<Wound>` остаются save-format входом. Поля
   origin/геометрии на момент ранения в `Wound` **не добавляются**: raw-чтение
   блока ранений v2–v13 остаётся байт-в-байт. Снимок геометрии на момент
   ранения (`body::WoundOrigin`), шрамы (`BodyState::scars`) и список снимков
   (`BodyState::wound_origins`) — **модульные типы зоны `entities/body`**
   (`src/entities/body/body_factory.hpp`, `src/entities/body/health_system.hpp`),
   а не часть `include/contracts/**`.
   - `body::close_wound(BodyState&, std::size_t wound_index)` — **модульный API
     body**, объявляется в `src/entities/body/health_system.hpp` в
     `namespace nd::body` (не в контракте). Семантика: закрывает ровно одну
     рану и возвращает `bool` (`true` — рана закрыта и, если она «созрела» как
     шрам, шрам создан/усилен; `false` — no-op без изменения состояния).
     Закрытие разрешено только при `wound_index < health.wounds.size()`,
     `!severed`, `bleeding <= min_bleeding`, `infection < heal_max_infection`
     (`0.5`) и `size <= medical::MedicalParams::closed_wound_size_m` (`1e-5` м);
     индекс вне `wounds` — `false`. Решение о шраме считается по снимку
     `WoundOrigin` (сопоставление по ключу раны, не по позиции); при
     отсутствии снимка (`captured == false`, старые сейвы/внешний push) — по
     текущей геометрии раны. `wound_origins` компактизируется: снимок
     закрытой раны удаляется, снимки остальных ран не сбрасываются; после
     внешней вставки (например, `medical::amputate`) недостающие снимки
     трактуются как `captured=false`, а не очищают чужие. `heal(BodyState&)`
     остаётся совместимой обёрткой для тестов.
2. **Владение `Health::temperature_dk`.** Поле принадлежит `Health`, но право
   записи разделено:
   - `medical` (`src/entities/medical/**`) меняет температуру **только** в
     лихорадочном диапазоне `[kBodyTemperatureDk = 3101, 3120]` dK
     (`3120` — дефолт `medical::MedicalParams::fever_target_dk`). Внутри
     диапазона температура растёт к `3120` при
     `infection > fever_infection_threshold` и возвращается к `3101` при спаде
     инфекции; шаг явный, `1 dK/тик` при 20 Гц (`fever_rise_per_s =
     fever_fall_per_s = 20` dK/с, `D-022`), без скрытого минимума шага и
     дробного накопителя (спад `3120 → 3101` — 19 тиков);
   - значения **выше `3120` dK** (внешний перегрев от огня/среды) и **ниже
     `3101` dK** (переохлаждение) medical читает, но не изменяет — это зона
     будущей термальной/средовой системы; при `temperature_dk = 3200` и
     инфекции `0.5` после тика остаётся `3200`.
3. **Синтетический id жертвы `kColonyStockVictimId = 0x62000000`.**
   Зарезервирован за витриной (`src/main.cpp`, `kColonyStockVictimId`) как
   `EntityId` жертвы-склада в `justice_.report_theft(thief, victim, ...)`.
   Диапазон `0x62000000` не пересекается с жителями (EnTT ids), волками
   `0x40000000 + i`, рейдерами `0x50000000 + i`, внешним обвиняемым
   `0x60000000 + case`, внешней жертвой `0x61000000 + case` и домашними
   зверями `0x70000000 + i`; не использовать его для других синтетических
   сущностей. После load sidecar жертва, которой нет среди жителей,
   отображается на существующий `0x61000000 + case_index` (индекс в файле
   `-1`) — это допустимо и на приговор не влияет. Константа объявляется в
   `src/main.cpp`, в `include/contracts/**` не добавляется.

Правило изменения: любое изменение этого раздела (включая добавление полей в
`Wound`, перенос `close_wound` в контракт, расширение диапазона владения
`temperature_dk` или переиспользование диапазона `0x62000000`) — отдельная
задача архитектора с ADR/записью `D-0NN` и перезапуском затронутых зон.

---

## 7. industry.hpp (provisional)

```cpp
struct PowerNode {
  PowerNodeKind kind; Vec3i pos;
  float capacity_j;       // батарея: ёмкость энергии (Дж)
  float max_charge_w;     // батарея: лимит входа
  float max_discharge_w;  // генератор/батарея/подстанция: лимит выхода
  float charge_j;         // батарея: текущий заряд (0..capacity_j)
  std::uint8_t priority;  // 1..5
};
class PowerGrid {                 // borrowed Impl: состояние у industry-модуля
 public:
  struct Impl;
  PowerGrid() noexcept = default;
  explicit PowerGrid(Impl* impl) noexcept;      // handle копируется
  void add_node(EntityId); void remove_node(EntityId);
  void rebuild_links(); void update(float dt);  // 4 Гц
  float available_at(Vec3i) const;
};

struct BeltSegment {
  static constexpr int MAX_LEN = 32;
  static constexpr int SLOTS_PER_TILE = 4;
  Vec3i start; std::uint8_t length, direction;
  std::array<ItemStack, MAX_LEN * 4> slots;         // 128 стеков
  void update(float dt);
};

struct Inserter {
  Vec3i pos; std::uint8_t direction;
  DefId filter_item; std::uint64_t tag_mask; float cooldown;
};

struct HaulRequest {            // industry -> sim, не наоборот
  DefId item; std::uint16_t count; EntityId machine; Vec3i target;
  std::uint8_t priority;        // 1..5
};

struct Machine {
  DefId def, recipe;
  float progress, power_draw_w, heat_w;
  std::uint8_t state;           // 0 idle, 1 working, 2 blocked, 3 broken
  std::vector<ItemStack> input, output;
  std::vector<HaulRequest> pending_inputs() const;
  bool consume(const ItemStack& stack);
};

class PipeNetwork {               // borrowed Impl: узлы/потоки у industry
 public:
  struct Impl;
  PipeNetwork() noexcept = default;
  explicit PipeNetwork(Impl* impl) noexcept;
  void add_pipe(Vec3i); void update(float dt);      // 10 Гц
};
class SignalNetwork {             // borrowed Impl: интерн/граф у industry
 public:
  struct Impl;
  SignalNetwork() noexcept = default;
  explicit SignalNetwork(Impl* impl) noexcept;
  SignalId intern(std::string_view name);       // только граница загрузки/UI
  void set_signal(SignalId, std::int32_t);
  std::int32_t get_signal(SignalId) const;
  void update(float dt);                        // 4 Гц
};
```

Лента: 4 слота на тайл, сдвиг без физики каждого предмета. Вставки берут и
кладут по одному предмету. `pending_inputs()` — гибридная логистика: industry
объявляет потребность, `sim` создаёт `Job`.

`PowerGrid`/`PipeNetwork`/`SignalNetwork` — borrowed-handle над состоянием,
которым владеет `industry` (или `SystemContext`): контракт не освобождает
`Impl`, владелец должен жить дольше handle. `PowerNode` разделяет энергию (`capacity_j`/`charge_j`) и мощности
(`max_charge_w`/`max_discharge_w`); старое поле мощности из v0 (в ваттах)
удалено как неоднозначное.

---

## 8. combat.hpp (provisional)

```cpp
struct Projectile {
  Vec3f pos, prev, vel;           // физика: метры и метры/с
  float mass, energy_j, penetration;
  EntityId shooter; DefId ammo;
};
// aim — тайл. weapon — ItemDef (0 = без оружия); natural_attack — индекс
// в CreatureDef::attacks (0 = нет). При natural_attack != 0 weapon должен
// быть 0; пара валидируется один раз при создании атаки.
struct Attack {
  EntityId attacker, target; DefId weapon; Vec3i aim; std::uint8_t mode;
  DefId natural_attack;
};
// tissue_layer — индекс в entities::BodyPart::tissues, который достиг урон;
// kNoTissueLayer = не локализован (например, тупая травма).
struct DamageEvent {
  EntityId target; BodyPartId part; WoundType type;
  float energy_j, penetration; Vec3i from;
  std::uint8_t tissue_layer = kNoTissueLayer;
};
enum class SquadOrder : std::uint8_t { Hold, Move, Guard, Attack, FocusFire, Retreat, Cover };
struct Squad { std::vector<EntityId> members; SquadOrder order; Vec3i order_pos; std::uint8_t formation; };
```

`mode`: 0 single, 1 burst, 2 melee, 3 throw. `Vec3f` в бою — всегда метры
(конвертация тайлов через `kTileSizeX/Y/Z`), не тайлы. По контракту data v0.2
`CreatureDef::attacks` существует, поэтому `natural_attack` — реальный индекс;
комментарий в `combat.hpp` про data v0.1 устарел (см. §17.4). Тип поля —
`DefId` (uint16) ради стабильного ABI.

---

## 9. economy.hpp (provisional)

```cpp
inline constexpr std::size_t kGoodCount = 64;   // слотов товарных категорий
struct Market {
  std::array<float, kGoodCount> price, supply, demand;
  void update_daily();
};
struct Caravan { FactionId faction; Vec3i world_pos; std::vector<ItemStack> cargo; std::uint32_t eta_tick; };
struct Contract { ContractKind kind; FactionId faction; ItemStack reward; std::uint32_t deadline, progress; };
```

---

## 10. render.hpp (provisional)

```cpp
struct GlyphInstance { std::uint16_t glyph; std::uint8_t fg, bg, flags; };
static_assert(sizeof(GlyphInstance) == 6);   // 5 payload + 1 tail padding
static_assert(alignof(GlyphInstance) == 2);
static_assert(offsetof(GlyphInstance, glyph) == 0 && offsetof(GlyphInstance, fg) == 2 &&
              offsetof(GlyphInstance, bg) == 3 && offsetof(GlyphInstance, flags) == 4);
static_assert(std::is_trivially_copyable_v<GlyphInstance>);
struct RenderSnapshot {
  Vec3i camera_tile; std::int16_t z;
  std::vector<GlyphInstance> glyphs;   // во владении снимка
  std::uint32_t version;
};
struct Camera { Vec2f center; std::int16_t z; float zoom; };
```

`GlyphInstance` — ABI-фиксированный 6-байтовый элемент (5 payload + padding,
offset'ы закреплены `static_assert`); менять порядок/размер полей нельзя без
новой версии контракта.

Рендер получает **копию** видимого среза. Он не читает и не мутирует `World`
(ADR-0004).

---

## 11. ui_bridge.hpp (provisional)

Контракт не зависит от godot-cpp, чтобы заголовок компилировался отдельно.
Godot-адаптер — `godot::Node` `SimServer` в `src/ui_bridge`, реализует `SimApi`
и переводит `Dictionary`/`Packed*Array` в `UiArgs`/`UiResult`.

```cpp
enum class CommandCode : std::int32_t { Ok = 0, Invalid = 1, Denied = 2, NotReady = 3 };
struct CommandResult { CommandCode code; std::string detail; };  // detail — ключ/диагностика
struct UiArgs   { std::vector<std::int32_t> i32; std::vector<float> f32; std::string text; };
struct UiResult { std::vector<std::int32_t> i32; std::vector<float> f32; std::string text; };
enum class UiSignal : std::uint8_t { TickDone, Event, Alert, SelectionChanged };

class UiSink {                   // реализует UI; указатель borrowed
 public:
  virtual ~UiSink() = default;
  virtual void on_ui_signal(UiSignal, const UiResult&) = 0;
};

class SimApi {                   // реализует ui_bridge
 public:
  virtual ~SimApi() = default;
  virtual void start_new_game(std::uint64_t seed, const UiArgs& params) = 0;
  virtual CommandResult load_game(std::string_view path) = 0;
  virtual CommandResult save_game(std::string_view path) = 0;
  virtual void set_speed(std::int32_t speed) = 0;   // 1/2/4/8
  virtual void pause(bool paused) = 0;
  virtual CommandResult issue_command(std::string_view command, const UiArgs& args) = 0;
  virtual UiResult query(std::string_view what, const UiArgs& args) = 0;
  virtual void set_sink(UiSink* sink) = 0;
};
```

Правила моста:

- Все методы и колбэки — в главном потоке Godot.
- Не более одного не-событийного вызова на экран за кадр; события могут
  приходить чаще.
- Команды ставятся в очередь и применяются в начале следующего тика.
- Ошибки — кодом `CommandCode`, без исключений.
- `UiSink*` живёт дольше `SimApi` (или снимается `set_sink(nullptr)`).
- `SimApi`/`UiSink` — чистые интерфейсы: реализация владеет всем изменяемым
  состоянием приватно (opaque `Impl` в `src/ui_bridge`); контракт состояния не
  несёт и остаётся godot-cpp-free.

---

## 12. ml.hpp (provisional)

```cpp
enum class MlTask : std::uint8_t {
  CombatForecast, ActionForecast, EventText, DialogueText, EconomyHint
};
inline constexpr std::size_t kMlTaskCount = 5;
std::size_t ml_task_index(MlTask);

struct MlConfig {
  bool enabled;
  std::string base_url, model, api_key;
  std::int32_t timeout_ms, max_tokens;
  float temperature;                        // 0..2
  std::array<bool, kMlTaskCount> tasks;     // индекс = ml_task_index()
  bool cache;                               // session TTL cache
  bool show_indicator;                      // UI-индикатор запроса
};

struct MlRequest { MlTask task; std::string payload_json; Tick created_tick; };
struct MlResult  { bool ok; std::string json; float confidence; std::string error; };

class MlClient {                            // реализует ml, IO-поток внутри
 public:
  virtual ~MlClient() = default;
  virtual void configure(const MlConfig&) = 0;
  virtual void enqueue(MlRequest req) = 0;
  virtual bool poll(MlResult& out) = 0;     // неблокирующий
  virtual void cancel_stale(Tick current_tick) = 0;
};
```

ML полностью выключен по умолчанию; на каждую задачу обязателен
детерминированный fallback (`docs/ML.md`). `cache` и `show_indicator` входят в
`MlConfig` и `data/schema/ml.schema.json`; ключ `api_key` не пишется в сейвы и
git.

---

## 13. modding.hpp / save.hpp (provisional)

```cpp
struct LuaValue {                            // std::monostate == nil
  using Scalar = std::variant<std::monostate, bool, std::int64_t, double, std::string>;
  Scalar value;
};
using LuaArgs = std::vector<LuaValue>;

class LuaHost {
 public:
  virtual ~LuaHost() = default;
  virtual bool load_mod(std::string_view path) = 0;
  virtual void call_hook(std::string_view name, const LuaArgs& args) = 0;
  virtual void set_instruction_budget(std::uint64_t budget) = 0;  // инструкций/тик
};

inline constexpr std::uint32_t kSaveFormatVersion = 1;
struct SaveHeader {
  std::uint32_t version; std::uint64_t seed;
  std::string game_version, defs_hash;
  std::vector<std::string> mods;
  Tick tick;
  std::string date;                          // игровая дата, только граница
  std::uint32_t population;
};

struct FrozenSnapshot { std::vector<std::byte> data; Tick tick; std::uint32_t generation; };

// Дескриптор модуля: имя, версия payload и borrowed payload для serialize().
struct ModuleSerializer {
  const char* name;                          // "world", "sim", ... — граница
  std::uint32_t version;                     // версия формата payload модуля
  void (*serialize)(Archive& archive, void* payload);
  void* payload;                             // borrowed, возвращается в serialize
};

enum class SaveStatus : std::uint8_t {
  Ok = 0, Busy = 1, InvalidArgument = 2, IoError = 3, NotReady = 4,
};

struct SaveWriter {                          // stateful: очередь/IO-поток за Impl
  struct Impl; Impl* impl = nullptr;
  SaveWriter() noexcept = default;
  ~SaveWriter();
  SaveWriter(const SaveWriter&) = delete;
  SaveWriter& operator=(const SaveWriter&) = delete;
  SaveWriter(SaveWriter&&) noexcept;
  SaveWriter& operator=(SaveWriter&&) noexcept;

  SaveStatus write(const SaveHeader& header, const FrozenSnapshot& snapshot);
  bool busy() const noexcept;                // true, пока прошлая запись в полёте
  void flush_async(std::filesystem::path path);
};
```

`Archive` (`core.hpp`) получил `ok()`/`bounds()` и `kArchiveEndianTag`:
испорченный или чужой по endian буфер reject'ится, а не читается вслепую.
`serialize(Archive&)` реализует каждый модуль в своей зоне. `save` не лезет в
приватные поля. Снимок собирается на барьере тика, IO-поток только сжимает и
пишет; файл заменяется атомарно. `write()` возвращает `SaveStatus`; второй
вызов во время записи даёт `Busy`, состояние опрашивается через `busy()`.

`LuaHost` — чистый интерфейс: реализация владеет VM, списком модов, таблицей
хуков и бюджетом инструкций приватно (opaque `Impl` в `src/modding`); контракт
не несёт состояния и не включает Lua-заголовки.

### 13.1. Политика sidecar (D-017, зафиксирована M47-ARCH-01)

Для демо-state sidecar (`src/main.cpp`) действует политика `D-017`
(`docs/adr/0017-m47-health-scars-justice-contract-freeze.md` §4):

- каждая интеграционная задача, меняющая формат sidecar, поднимает версию
  ровно на **+1** поверх фактической текущей на момент старта baseline
  (`kDemoStateVersion*`); номер не «бронируется» спекой заранее — на HEAD
  `src/main.cpp` актуальна `v13` (`kDemoStateVersionAnimalCare`), поэтому
  первая задача M47, меняющая sidecar, получает `v14`, следующая — `v15`;
- новые блоки дописываются **только в конец**, старые блоки (v1..v13) не
  меняются байт-в-байт; старые версии читаются с дефолтами отсутствующего
  блока;
- любой мусор в новом блоке (count > cap, NaN/out-of-range, битые индексы,
  дубликаты, несовпадение длин) отклоняет **весь** sidecar (`load` false,
  часы/seed откатываются), а не частично применяет данные;
- два последовательных save байт-идентичны;
- интегратор ведёт учёт занятых номеров версий и не допускает двух задач
  батча с одним номером; задача, только читающая sidecar, версию не поднимает.

---

## 14. JSON-схемы

Файлы: `data/schema/<type>.schema.json` — 19 схем: material, item, recipe,
machine, creature, faction, body, condition, thought, skill, fluid, gas, tool,
event, syndrome, interaction, plant, task, ml. Все — JSON Schema draft
2020-12.

Соглашения:

- `$id`: `https://neon-depths.local/schema/<type>.json`.
- Все корневые объекты имеют `schema_version` (целое, v0 = 1) и
  `additionalProperties: false`; вложенные объекты — тоже.
- `id` дефа: `namespace:name`, регулярное выражение по namespace.
- Единицы — в имени поля: `_kg`, `_l`, `_m`, `_s`, `_w`, `_j`, `_pa`, `_k`,
  `_dk`, `_per_s`, `_per_hour`, `_ms`, `_bq_kg`, `_kcal`, `_ml`.
- Цвета — `#RRGGBB`; тексты — только ключи локализации (`name_key`,
  `desc_key`); теги — массив строк `tag:...`.
- Неизвестные поля запрещены; расширение — новая версия схемы.

### 14.1. Материал

`data/schema/material.schema.json`; обязательны базовые физические поля
(`density_kg_m3`, `hardness`, yield'ы, `elastic_modulus_pa`, температуры,
проводимости, `specific_heat_j_kgk`, радиация, токсичность, `value`, `color`,
`tags`). v0.2 опционально: `phases` (`solid|liquid|gas|powder`, каждая —
`name_key`/`color`/`density_kg_m3`), полный набор `*_fracture_pa`/
`*_strain_at_yield` (+ `torsion`/`bending`/`impact`), `max_edge`, `absorption`,
`heat_damage_k`, `cold_damage_k`, `fixed_temp_k`, `reaction_classes`,
`reaction_products`, `rots`, `miasma`, `edible` (`raw|cooked|vermin`),
`phase_links` (`liquid`/`gas`). Пример — `data/materials/steel.json`.

### 14.2. Предмет

`data/schema/item.schema.json`. Обязательны `schema_version`, `id`,
`name_key`, `category`, `mass_kg`, `volume_l`, `stack_max`, `tags`.
Опциональны `desc_key`, `max_durability`, `color` и блоки `weapon`, `food`,
`tool`, `container`. Блок `tool` — per-item `ToolStats`
(`skill`, `efficiency`), а не registry-level `ToolDef`.

Оружие: `damage`, `penetration` (0..1), `accuracy` (0..1), `range_m`,
`fire_rate_per_s`, `magazine`, `ammo`. Для данных, записанных до T0.8,
принимается legacy-имя `fire_rate` (одно из двух обязательно, оба сразу —
ошибка).

### 14.3. Рецепт

`data/schema/recipe.schema.json`; `inputs` — `ReagentSelector`:
`kind: item|fluid|gas|material`, `def`, `material?`, `tag?`,
`reaction_class?`, `body_component?`, `contains?`, `empty`, `unrotten`,
`has_edge`, `preserve`, `count` (единицы). `outputs`/`byproducts` —
`ProductDef`: `probability_pct`, `count`, `kind`, `def`, `material?`,
`from_reagent` (1-based индекс входа; 0 = не из входа), `to_container`,
`units: count|milliliters|liters|grams`. Поля: `fuel`, `tools` (`tool:...`),
`heat_required_k`, `categories`, `work_seconds`, `power_w`, `heat_w`,
`skill`, `skill_level`, `machine_tags`.

### 14.4. Станок

`data/schema/machine.schema.json`; `size` — ровно три целых (тайлы),
`build_cost` — stack-строки `{kind, def, material?, count}`,
`build_labor`, `build_skill`, `work_location` (относительное смещение в
тайлах), `power_produce_w`, `power_demand_w`, `heat_w`, `operating_temp_dk`,
`fuel_slot` (-1 = нет), `tool_slots`, `ports[]`
(`dir`, `kind: item|fluid|gas`, `capacity`, `filter_tags`),
`allowed_skills`, `queue`, `recipe_tags`, `tags`.

### 14.5. Существо

`data/schema/creature.schema.json`; `body` — ссылка `body:...`, `size` —
относительный объём, `move_speed_m_s`, `diet`, `need_rates` с обязательными
`hunger_per_hour`, `thirst_per_hour`, `sleep_per_hour`. v0.2: `attacks[]`
(`verb`, `skill`, `selector` по part/category/type, `contact_pct`,
`penetration_pct`, `prepare_ticks`, `recover_ticks`, `priority`, `flags`,
`velocity_mod`, `inject`), `gaits[]` (`kind`, `speed_m_s` — 6 значений:
walk/run/sprint/crawl/climb/swim), `body_size_curve[]` (`year`, `day`,
`size`), `max_age`, `castes[]`, `homeotherm_dk` (0 = эктотерм),
`comfort_band_dk` (`min_dk`/`max_dk`), `vision` (`range_m`, `low_light_m`),
`breath` (`medium: air|water`, `capacity_l`), `abilities[]`, `traits`, `tags`.

### 14.6. Фракция

`data/schema/faction.schema.json`; `archetype`, `aggression` и `trade` (0..1),
`tech_level` (0..10), `tags`. v0.2: `ethics[]` (`ethic:...`), `values[]`
(`value:...`), `positions[]` (`number`, `succession`, `responsibilities`,
`appointed_by`, `squad`, `requirements`), `currencies[]` (`item:...`),
`permitted_jobs[]` (`job:...`), `equipment[]` — stack-строки, `sites[]`,
`biomes[]` (`biome:...`), `religions[]` (`religion:...`), `max_pop`.

### 14.7. Тело

`data/schema/body.schema.json`; `includes[]` — композиция планов, `parts[]` с
`id`, `parent` (0 = корень), `name_key`, `category`, `type`, `side`
(`none|left|right|center`), `position` (`above|below|front|back|embedded|
internal|socket|aperture|none`), `relations[]` (маска связей), `relative_size`
(легаси-алиас `size`), `tissues[]` (`template`, `material?`,
`thickness_relative`, `order`, `shape`, `flags`), `functions[]`, `vital`.
Для людей/животных сохранён legacy humanoid fast path из шести толщин
(маппится в `has_fast_tissues`), но канон — `tissues[]`.

### 14.8. Задача

`data/schema/task.schema.json` — JSON-зеркало `tasks/schema.yaml` (единый
`$id`). Канонический источник для M0 — `tasks/schema.yaml`; `schema_version`
в задачах необязателен, чтобы не ломать существующие YAML-файлы.

Необязательные поля закрытия и учёта (в корневой `required` не входят, поэтому
все задачи M0–M44 остаются валидными без них):

| Поле | Тип | Смысл |
|---|---|---|
| `state` | `draft\|ready\|in_progress\|review\|done\|blocked` | статус; отсутствие — статус с доски |
| `batch` | string, `minLength: 1` | id батча, например `m43-wave-1` |
| `evidence` | array of string, `minItems: 1` | логи в `tasks/evidence/`; наличие файлов проверяет `validate-tasks.sh --strict` |
| `caused_by` | array of string | id задач/батчей-причин; traceability, закрытие не блокирует |
| `critic` | object | мандат критика (см. ниже) |

`owner` включает `designer` — он запускается до кодеров для новых механик и
пишет `docs/design/**`, а не код.

Условное правило `allOf[1]` (зеркало второго `if/then` в `tasks/schema.yaml`):
при `state: done` обязательны `critic` и `evidence`, `critic.verdict` строго
`approve`. Условие не срабатывает, если `state` нет, поэтому старые задачи не
ломаются.

`critic` — необязательный объект мандата критика (`required: boolean`,
`verdict: approve|needs work|pending`, `report: string`,
`additionalProperties: false`). Отсутствие поля трактуется как
`{required: true}`; в корневой `required` не входит, потому что сотни
YAML-задач M0–M42 созданы до него. Поле ведёт `orchestrator`, не кодер;
источник истины по смыслу — `AGENTS.md` §4 и §6.

### 14.9. ML

`data/schema/ml.schema.json` — настройки `user://settings.json`. `tasks` —
объект из пяти независимых булевых переключателей, соответствующих
`MlTask`; `timeout_ms`, `max_tokens`, `temperature`, `cache`,
`show_indicator`. Ключ `api_key` никогда не попадает в git и сохранения.

### 14.10. Состояние

`data/schema/condition.schema.json`; `kind` (`ConditionKind`), `max_severity`
(> 0), `decay_per_hour` (>= 0), `lethal`, `tags`. Нормализует runtime
`entities::Condition::severity`.

### 14.11. Мысль

`data/schema/thought.schema.json`; `weight` (-100..100), `decay_per_day`
(>= 0), `duration_ticks` (0 = задаёт событие), `need` (`NeedKind` или
`none`), `tags`.

### 14.12. Навык

`data/schema/skill.schema.json`; `id` вида `skill:...`, `max_level`
(1..100), `tags`. `SkillDef` живёт в своём `DefId`-пространстве (`SkillId`).

### 14.13. Жидкость

`data/schema/fluid.schema.json`; `density_kg_m3`, `viscosity_mpa_s`,
`specific_heat_j_kgk`, `thermal_conductivity_w_mk`, `freezing_k`,
`boiling_k`, `toxicity` (0..1), `flammability` (0..1), `color`, `tags`.

### 14.14. Газ

`data/schema/gas.schema.json`; `molar_mass_g_mol`, `density_kg_m3`,
`ignition_k` (0 = не воспламеняется), `toxicity` (0..1), `asphyxiant`,
`color`, `tags`.

### 14.15. Инструмент

`data/schema/tool.schema.json`; registry-level `ToolDef`: `id` вида
`tool:...`, `skill` — ссылка `skill:...` (в C++ `SkillId 0` = общего
назначения), `efficiency` (> 0), `tags`. Не путать с per-item `ToolStats` в
`item.tool`.

### 14.16. Событие

`data/schema/event.schema.json`; `category` (`local|settlement|regional`),
`weight` (>= 0), `cooldown_days` (0 = без кулдауна), `tags`. Шаблон
летописи/истории, не runtime-событие `EventBus`.

### 14.17. Синдром

`data/schema/syndrome.schema.json`; `routes[]` (`injected|inhaled|ingested|
contact`), `immune_creatures[]`, `immune_classes[]`, `dose`, `effects[]`:
`condition`, `severity` (0..100), `probability_pct`, `start_ticks`,
`peak_ticks`, `end_ticks` (0 = никогда не кончается), `resistable`,
`size_dilutes`, `body_selector` (part/category/type), `tags`.

### 14.18. Взаимодействие

`data/schema/interaction.schema.json`; `source` (`creature_action`),
`targets[]` (`role`, `kind: creature|item|material|location`, `location`
(`context:...`), `manual_input`), `effect`
(`clean|contact|material_emission|hide`), `tags`.

### 14.19. Растение

`data/schema/plant.schema.json`; `growths[]` (`stage`, `grow_ticks`, `item?`,
`material?`), `seasons[]` (`spring|summer|autumn|winter`), `biomes[]`
(`biome:...`), `seeds[]` (`item`, `amount`, `skill?`), `byproducts[]` —
stack-строки `{kind, def, material?, count}`, `tags`.

---

## 15. Схема задачи

Каноническая схема — `tasks/schema.yaml`; JSON-зеркало —
`data/schema/task.schema.json`.

```yaml
id: M4-PATH-01
milestone: M4
title: "Иерархический A*: макро-граф и локальный поиск"
goal: "Путь до 512 тайлов за <= 2 мс в среднем"
zone: [src/world/path/**, tests/world/path/**]
contracts: [include/contracts/world.hpp]
depends_on: [M4-CHUNK-01]
parallel_safe: false
reason: "Нужен готовый ChunkGrid из M4-CHUNK-01"
checks:
  build: "cmake --build build --target world_path"
  test: "ctest --test-dir build -R path"
  bench: "./tools/bench --scene path_512 --budget-ms 2"
acceptance:
  - "Средняя цена пути 512 тайлов <= 2 мс"
report: "AGENTS.md §10"
```

---

## 16. Порядок изменения контракта

1. Кодер пишет `contract_request` в отчёте: что нужно, зачем, где используется.
2. Оркестратор создаёт задачу `CONTRACT-*`.
3. `architect` правит заголовок/схему и `docs/CONTRACTS.md`.
4. `integrator` мержит и обновляет заглушки.
5. Только после этого кодеры получают новую версию.
6. Все активные задачи, затронутые изменением, перезапускаются с новым
   baseline (для `frozen`; для `provisional` — пересборка зон).

---

## 17. Что создано в Этапе 0 и решения v0.2

Создано:

- 14 заголовков `include/contracts/*.hpp`: core, data, world, worldgen, sim,
  entities, industry, combat, economy, render, ui_bridge, ml, modding, save;
- 19 схем `data/schema/*.schema.json`: material, item, recipe, machine,
  creature, faction, body, condition, thought, skill, fluid, gas, tool, event,
  syndrome, interaction, plant, task, ml;
- каждый заголовок компилируется отдельно (`#pragma once`, `namespace nd`,
  C++20); layout-ассерты `Tile` (16), `ItemStack` (12), `GlyphInstance` (6),
  `Wound` (36) зафиксированы в заголовках.

### 17.1. Решения v0.1 (кратко, зона A)

- `EntityId` — безусловно `entt::entity`; `kNoEntity == entt::null`;
  условная ветка и `ND_CONTRACTS_*` удалены (ADR-0012).
- `core`/`data`/`world`/`sim` — `provisional` до M2-гейта.
- Stateful-подсистемы: owned `Impl` (`EventBus`, `TaskPool`, `World`,
  `SpatialIndex`, `PathSearch`, `JobBoard`, `Scheduler`, `SaveWriter`) и
  borrowed view (`Registry`, `PowerGrid`, `PipeNetwork`, `SignalNetwork`).
- `Archive` — `ok()`/`bounds()`/`kArchiveEndianTag`; `EventBus` — per-thread
  арены + `dispatch()`; `TaskPool` — stateful.
- `SystemRate` c `Hz2`/`HzTenth`; `SystemContext`/`SystemFn`/`SystemDesc.user`;
  `Scheduler::tick(SystemContext&)`.
- `JobBoard::query/release`; resumable `PathSearch`; `SaveStatus` +
  `ModuleSerializer {name, version, serialize, payload}`.
- Температура/геометрия: `kInvalidTemperatureDk`/`kMaxTemperatureDk`/
  `kRoomTemperatureDk`, `kTileSizeX/Y/Z`; хранение в тайлах, физика в метрах.

### 17.2. Решения v0.2 (зона B: data)

- `DefKind` расширен: `Syndrome`, `Interaction`, `Plant` (append-only);
  `Registry` получил `syndrome()`, `interaction()`, `plant()`; `DefRef` — 17
  альтернатив.
- **Body plans**: `BodyPlanDef::includes[]` (композиция),
  `BodyPartDef` — `category`/`type`/`side`/`position`/`relations`/
  `relative_size` и упорядоченный `tissues[]` (`TissueTemplateRef`:
  template/material/thickness_relative/order/shape/flags); humanoid fast path
  сохранён через `has_fast_tissues`.
- **CreatureDef**: `attacks[]`, `gaits[]`, `body_size_curve[]`, `max_age`,
  `castes[]`, `homeotherm_dk`, `comfort_band_dk`, `vision`, `breath`,
  `abilities[]`, `tags`.
- **MaterialDef**: `phases[4]`, полный stress-набор (fracture/strain +
  torsion/bending/impact), `max_edge`, `absorption`, heat/cold damage,
  `fixed_temp_k`, `reaction_classes`/`reaction_products`, `rots`/`miasma`/
  `edible`, `phase_links` (fluid/gas).
- **RecipeDef**: `ReagentSelector` inputs и `ProductDef` outputs/byproducts
  (вероятность, единицы, `from_reagent`, `to_container`), `fuel`, `tools`,
  `heat_required_k`, `categories`.
- **MachineDef**: `build_cost`/`build_labor`/`build_skill`, `work_location`,
  `power_produce_w`/`power_demand_w`, `operating_temp_dk`, `fuel_slot`,
  `tool_slots`, `ports[]`, `allowed_skills`, `queue`.
- **FactionDef**: `ethics`, `values`, `positions[]`, `currencies`,
  `permitted_jobs`, `equipment`, `sites`, `biomes`, `religions`, `max_pop`.
- **SyndromeDef** (routes, dose, immune lists, timed effects),
  **InteractionDef** (source/targets/effect), **PlantDef** (growths, seasons,
  biomes, seeds, byproducts).
- Схемы: добавлены `syndrome`, `interaction`, `plant`; обновлены
  `material`, `body`, `creature`, `recipe`, `machine`, `faction`. Простые
  stack-строки `{kind,def,material,count}` используются для build cost,
  faction equipment и plant byproducts, но **не** для рецептов.

### 17.3. Решения v0.2 (зона A: entities/combat)

- `BodyPart`: `std::array<TissueLayer, kMaxTissueLayers>` +
  `tissue_count`; `kDefaultTissueLayerCount=6`, `kMaxTissueLayers=8`,
  `kNoTissueLayer=0xFF`; категория/тип/сторона остаются def-side.
- `Wound` (v0.2, дописано в конец): `tissue_layer`, `severed`, `arterial`,
  `nerve_damage`; `sizeof(Wound) == 36` как save-format input.
- `Health` (v0.2, дописано в конец): `oxygen`, `temperature_dk`
  (`kBodyTemperatureDk=3101`), `dizziness`, `nausea`, `grime`.
- `DamageEvent`: `tissue_layer` (индекс слоя, `kNoTissueLayer` = не
  локализован). `Attack`: `natural_attack` (индекс в `CreatureDef::attacks`,
  0 = нет; при нём `weapon == 0`).
- data v0.2 уже отдаёт `CreatureDef::attacks`, поэтому `natural_attack` — не
  заглушка; тип поля оставлен `DefId` (uint16) ради ABI.

### 17.4. Что осталось и риски

- **`Attack.natural_attack` типизирован как `DefId`, а не отдельным
  `AttackId`**: это индекс в массиве, но выглядит как стабильный id. Риск
  путаницы; при стабилизации данных — отдельный `AttackId`/`DefKind::Attack`.
- **Комментарий в `combat.hpp`** всё ещё говорит «data v0.1 не отдаёт
  attacks»; это устаревший текст, правится отдельной задачей (заголовок вне
  зоны документации).
- **Ёмкость тканей = 8**: планы с большим числом слоёв загрузчик обязан
  отвергать, а не обрезать; иначе молчаливая потеря ткани.
- **Save version bump**: `Wound` (36 байт) и дописанные поля `Health`/
  `BodyPart` меняют layout — нужен новый `kSaveFormatVersion`/миграция v0.1→v0.2
  до включения сохранений в M2/M5.
- **StackState (температура/порча предметов)** пока не в `ItemStack`:
  side-table для температуры/порчи не определён, это отдельное решение.
- Простые stack-строки `{kind,def,material,count}` остаются только для build
  cost/equipment/byproducts/economy; рецепты используют
  `ReagentSelector`/`ProductDef`.
- `data` v0.2 по-прежнему **provisional** до M2; после гейта — заморозка.
- Детали v0.1 — `docs/adr/0012-contract-v0.1-state-units.md`; v0.2 —
  `docs/adr/0013-contract-v0.2-data-df.md`.
