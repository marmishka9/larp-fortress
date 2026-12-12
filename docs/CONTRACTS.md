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
| `provisional` (M2-гейт) | `core`, `data`, `world`, `sim` | Остаются provisional до гейта M2. До гейта допустимы ломающие правки отдельной задачей архитектора + пересборка зон. После M2 гейта замораживаются: только задача архитектора + перезапуск затронутых задач с новым baseline |
| `provisional` | остальные | Можно менять без перезапуска, если сигнатуры не ломаются; пересборка зон обязательна |

Уровень указан в шапке каждого заголовка. Это компромисс: горячие контракты
(тик, мир, работы, данные) станут frozen на гейте M2, остальные остаются
версионируемыми, чтобы не сжигать батчи на каждой правке. До M2 ни один
контракт не считается frozen: заглушки T0.9 ещё не покрывают поведение, а
`data`/`industry` получают `Impl` отдельными задачами (зона B).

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
- Stateful-подсистемы (`EventBus`, `TaskPool`, `World`, `SpatialIndex`,
  `JobBoard`, `Scheduler`, `SaveWriter`, а в зоне B — `Registry`, `PowerGrid`,
  `PipeNetwork`, `SignalNetwork`) держат состояние за `struct Impl` и владеют
  им; копирование запрещено, перемещение разрешено. `Impl` объявлен, но не
  определён в контракте — реализация живёт в `src/<module>`.

---

## 3. data.hpp (provisional до M2; заголовок правит зона B)

Дефы и реестр. Все записи неизменяемы после загрузки; `key` — строка только на
границе, в горячем коде — `DefId`.

### 3.1. Вспомогательные перечисления

```cpp
using TraitId = std::uint16_t;

enum class ItemCategory : std::uint8_t {
  Misc, Weapon, Ammo, Tool, Food, Drink, Medicine, Material, Component,
  Container, Clothing, Armor, Fuel, Electronics, Blueprint, Count
};
enum class WoundType : std::uint8_t {
  Blunt, Cut, Stab, Gunshot, Burn, Frostbite, Crush, Explosive, Bite, Acid, Count
};
enum class NeedKind : std::uint8_t {
  Hunger, Thirst, Sleep, Comfort, Hygiene, Social, Fun, Safety, Count
};  // порядок ОБЯЗАН совпадать с полями sim::Needs
enum class Diet : std::uint8_t { Herbivore, Carnivore, Omnivore };
enum class BodyFunction : std::uint32_t {
  Sight = 1u << 0, Hearing = 1u << 1, Breathing = 1u << 2,
  Circulation = 1u << 3, Digestion = 1u << 4, Movement = 1u << 5,
  Grip = 1u << 6, Standing = 1u << 7, Speech = 1u << 8
};
enum class ContractKind : std::uint8_t { Delivery, Escort, Purchase, Hunt, Recon, Count };
enum class PowerNodeKind : std::uint8_t { Generator, Battery, Substation };

struct NeedRate { NeedKind need; float per_game_hour; };  // пункты/игровой час
```

Значения перечислений входят в формат дефов: добавлять перед `Count`, не
перенумеровывать.

### 3.2. Записи

```cpp
struct MaterialDef {
  DefId id; std::string key, name_key;
  float density_kg_m3, hardness;
  float tensile_yield_pa, compressive_yield_pa, shear_yield_pa;
  float elastic_modulus_pa;
  float melting_k, boiling_k, ignition_k;   // 0 = не воспламеняется
  float conductivity_w_mk, electrical_conductivity, specific_heat_j_kgk;
  float radioactivity_bq_kg, toxicity, value;
  std::uint32_t color;                      // 0xRRGGBB
  std::vector<TagId> tags;
};

struct ItemStack {                          // 12 байт, static_assert
  DefId def, material;
  std::uint8_t quality;       // 0..4
  std::uint8_t count;         // 1..255
  std::uint16_t durability;   // 0 = без износа
  std::uint32_t record;       // 0 = без истории, иначе индекс ItemRecord
};

struct WeaponDef {            // std::optional<WeaponDef> в ItemDef
  float damage, penetration, accuracy, range_m;
  float fire_rate_per_s;      // выстрелов/с
  std::uint16_t magazine;     // патронов
  std::string ammo;           // ключ дефа, только граница
};
struct FoodDef   { float calories_kcal, water_ml, spoilage_s; };
struct ToolDef   { SkillId skill; float efficiency; };
struct ContainerDef { float capacity_l; std::uint16_t slots; };

struct ItemDef {
  DefId id; std::string key, name_key;
  ItemCategory category;
  float mass_kg, volume_l;
  std::uint16_t stack_max, max_durability;
  std::vector<TagId> tags;
  std::optional<WeaponDef> weapon;
  std::optional<FoodDef> food;
  std::optional<ToolDef> tool;
  std::optional<ContainerDef> container;
};

struct CreatureDef {
  DefId id; std::string key, name_key;
  BodyPlanId body;
  float size;                       // относительный объём
  std::vector<NeedRate> need_rates;
  std::vector<TraitId> traits;
  Diet diet;
  float move_speed_m_s;
};

struct RecipeDef {
  DefId id; std::string key, name_key;
  std::vector<ItemStack> inputs, outputs;
  float work_seconds, power_w, heat_w;
  SkillId skill; std::uint8_t skill_level;
  std::vector<TagId> machine_tags;
};

struct MachineDef {
  DefId id; std::string key, name_key;
  Vec3i size;                       // тайлы, каждая ось >= 1
  float power_demand_w, heat_w;
  std::vector<TagId> recipe_tags, tags;
};

struct FactionDef {
  DefId id; std::string key, name_key;
  std::string archetype;
  float aggression, trade;          // 0..1
  std::uint8_t tech_level;
  std::vector<TagId> tags;
};

struct BodyPartDef {
  BodyPartId id, parent;            // parent 0 = корень
  std::string name_key;
  float size;
  std::array<float, 6> tissue_thickness_m;  // кожа, жир, мышца, фасция, хрящ, кость
  std::uint32_t functions;          // маска BodyFunction
  bool vital;
};
struct BodyPlanDef {
  BodyPlanId id; std::string key, name_key;
  std::vector<BodyPartDef> parts;
};

struct Registry {                   // неизменяем, выдаёт borrowed const*; state за Impl
  struct Impl; Impl* impl = nullptr;
  Registry() noexcept = default;
  ~Registry();
  Registry(const Registry&) = delete;
  Registry& operator=(const Registry&) = delete;
  Registry(Registry&&) noexcept;
  Registry& operator=(Registry&&) noexcept;

  const MaterialDef* material(DefId) const;
  const ItemDef*     item(DefId) const;
  const CreatureDef* creature(DefId) const;
  const RecipeDef*   recipe(DefId) const;
  const MachineDef*  machine(DefId) const;
  const FactionDef*  faction(DefId) const;
  const BodyPlanDef* body_plan(BodyPlanId) const;
  const TagId*       tag(std::string_view key) const;
  DefId find(std::string_view key) const;   // "material:steel" -> id
};
```

`ItemStack`: `def/material` — 16-битные id, `quality` 0..4, `count` 1..255,
`durability` 0 — без износа, `record` — индекс истории. `sizeof` и
`alignof` зафиксированы `static_assert` (12/4).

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
struct Position { Vec3i tile; Vec2f sub; };   // хранение: тайлы; sub в тайлах
struct Velocity { Vec3f v; };                 // физика: метры/с

struct TissueLayer { float thickness_m; float integrity; };  // integrity 0..1
struct BodyPart {
  BodyPartId id, parent;
  float size;
  std::array<TissueLayer, 6> tissues;   // кожа, жир, мышца, фасция, хрящ, кость
  std::uint32_t functions;
  bool vital;
};
struct Body { BodyPlanId plan; std::vector<BodyPart> parts; };

struct Wound {
  WoundType type; BodyPartId part;
  float depth, size;            // метры
  float bleeding, pain, infection;  // 0..1
  std::uint32_t created_tick;
};
struct Condition { DefId id; float severity; std::uint32_t expires_tick; };
struct Health {
  float blood, pain, shock, consciousness;  // 0..1
  std::vector<Wound> wounds;
  std::vector<Condition> conditions;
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
SBO 8–16 элементов с overflow-ареной (docs/ARCHITECTURE.md §3).

---

## 7. industry.hpp (provisional)

```cpp
struct PowerNode { PowerNodeKind kind; Vec3i pos; float capacity_w, charge_j; std::uint8_t priority; };
struct PowerGrid {                // stateful: граф/union-find за Impl (зона B)
  struct Impl; Impl* impl = nullptr;
  PowerGrid() noexcept = default; ~PowerGrid(); PowerGrid(const PowerGrid&) = delete;
  PowerGrid& operator=(const PowerGrid&) = delete;
  PowerGrid(PowerGrid&&) noexcept; PowerGrid& operator=(PowerGrid&&) noexcept;
  void add_node(EntityId); void remove_node(EntityId);
  void rebuild_links(); void update(float dt);      // 4 Гц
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

struct PipeNetwork {              // stateful: узлы/потоки за Impl (зона B)
  struct Impl; Impl* impl = nullptr;
  PipeNetwork() noexcept = default; ~PipeNetwork(); PipeNetwork(const PipeNetwork&) = delete;
  PipeNetwork& operator=(const PipeNetwork&) = delete;
  PipeNetwork(PipeNetwork&&) noexcept; PipeNetwork& operator=(PipeNetwork&&) noexcept;
  void add_pipe(Vec3i); void update(float dt);      // 10 Гц
};
struct SignalNetwork {            // stateful: интерн/граф за Impl (зона B)
  struct Impl; Impl* impl = nullptr;
  SignalNetwork() noexcept = default; ~SignalNetwork(); SignalNetwork(const SignalNetwork&) = delete;
  SignalNetwork& operator=(const SignalNetwork&) = delete;
  SignalNetwork(SignalNetwork&&) noexcept; SignalNetwork& operator=(SignalNetwork&&) noexcept;
  SignalId intern(std::string_view name);       // только граница загрузки/UI
  void set_signal(SignalId, std::int32_t);
  std::int32_t get_signal(SignalId) const;
  void update(float dt);                        // 4 Гц
};
```

Лента: 4 слота на тайл, сдвиг без физики каждого предмета. Вставки берут и
кладут по одному предмету. `pending_inputs()` — гибридная логистика: industry
объявляет потребность, `sim` создаёт `Job`.

---

## 8. combat.hpp (provisional)

```cpp
struct Projectile {
  Vec3f pos, prev, vel;           // физика: метры и метры/с
  float mass, energy_j, penetration;
  EntityId shooter; DefId ammo;
};
struct Attack { EntityId attacker, target; DefId weapon; Vec3i aim; std::uint8_t mode; }; // aim — тайл
struct DamageEvent { EntityId target; BodyPartId part; WoundType type; float energy_j, penetration; Vec3i from; };
enum class SquadOrder : std::uint8_t { Hold, Move, Guard, Attack, FocusFire, Retreat, Cover };
struct Squad { std::vector<EntityId> members; SquadOrder order; Vec3i order_pos; std::uint8_t formation; };
```

`mode`: 0 single, 1 burst, 2 melee, 3 throw. `Vec3f` в бою — всегда метры
(конвертация тайлов через `kTileSizeX/Y/Z`), не тайлы.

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
детерминированный fallback (`docs/ML.md`).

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

---

## 14. JSON-схемы

Файлы: `data/schema/<type>.schema.json` (material, item, recipe, machine,
creature, faction, body, task, ml). Все — JSON Schema draft 2020-12.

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

`data/schema/material.schema.json`; обязательны все физические поля. Пример —
`data/materials/steel.json`.

### 14.2. Предмет

`data/schema/item.schema.json`. Обязательны `schema_version`, `id`,
`name_key`, `category`, `mass_kg`, `volume_l`, `stack_max`, `tags`.
Опциональны блоки `weapon`, `food`, `tool`, `container`.

Оружие: `damage`, `penetration` (0..1), `accuracy` (0..1), `range_m`,
`fire_rate_per_s`, `magazine`, `ammo`. Для данных, записанных до T0.8,
принимается legacy-имя `fire_rate` (одно из двух обязательно, оба сразу —
ошибка).

### 14.3. Рецепт

`data/schema/recipe.schema.json`; `inputs`/`outputs` — массивы
`{item, count}`, `work_seconds`, `power_w`, `heat_w` (отрицательный — холод),
`skill`, `skill_level`, `machine_tags`.

### 14.4. Станок

`data/schema/machine.schema.json`; `size` — ровно три целых (тайлы),
`power_demand_w`, `heat_w`, `recipe_tags`, `tags`.

### 14.5. Существо

`data/schema/creature.schema.json`; `body` — ссылка `body:...`, `size` —
относительный объём, `move_speed_m_s`, `diet`, `need_rates` с обязательными
`hunger_per_hour`, `thirst_per_hour`, `sleep_per_hour`.

### 14.6. Фракция

`data/schema/faction.schema.json`; `archetype`, `aggression` и `trade` (0..1),
`tech_level` (0..10), `tags`.

### 14.7. Тело

`data/schema/body.schema.json`; `parts[]` с `id`, `parent` (0 = корень),
`name_key`, `size`, `tissue_thickness_m` (ровно 6 значений в фиксированном
порядке), `functions[]`, `vital`.

### 14.8. Задача

`data/schema/task.schema.json` — JSON-зеркало `tasks/schema.yaml` (единый
`$id`). Канонический источник для M0 — `tasks/schema.yaml`; `schema_version`
в задачах необязателен, чтобы не ломать существующие YAML-файлы.

### 14.9. ML

`data/schema/ml.schema.json` — настройки `user://settings.json`. `tasks` —
объект из пяти независимых булевых переключателей, соответствующих
`MlTask`; `timeout_ms`, `max_tokens`, `temperature`. Ключ `api_key` никогда не
попадает в git и сохранения.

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

## 17. Что создано в Этапе 0 (T0.8) и решения заморозки

Создано:

- 14 заголовков `include/contracts/*.hpp`: core, data, world, worldgen, sim,
  entities, industry, combat, economy, render, ui_bridge, ml, modding, save;
- 9 схем `data/schema/*.schema.json`: material, item, recipe, machine,
  creature, faction, body, task, ml;
- каждый заголовок компилируется отдельно (`#pragma once`, `namespace nd`,
  C++20); `static_assert(sizeof(Tile) == 16)` и
  `static_assert(sizeof(ItemStack) == 12)` проходят.

Решения и уточнения v0 (влияние — на все зоны, использующие контракт):

- `EntityId`: пока EnTT не вендорен (T0.6), заголовок использует
  `uint32_t`-fallback; при появлении `<entt/entt.hpp>` тип автоматически
  становится `entt::entity`. Все TU обязаны использовать один вариант.
- `Archive` получил явное владение (`storage`, `position`).
- `EventBus` использует type-erased `Handler` и `unsubscribe()`; шаблонный
  `publish<T>` — удобство. Это заменяет набросок `subscribe<T>` из v0-проекта,
  который не компилировался для пары «владелец ≠ payload».
- `TaskPool::submit` имеет перегрузку с `void* context`; `TaskFn` —
  `void(*)(void*)`.
- Вспомогательные типы объявлены: `EventId`, `TaskPriority`, `TaskFn`,
  `SystemRate`, `AccessSet` (core); `TraitId`, `ItemCategory`, `WoundType`,
  `NeedKind`, `NeedRate`, `Diet`, `BodyFunction`, `ContractKind`,
  `PowerNodeKind` (data).
- В `data.hpp` добавлены `key` всем дефам, опциональные блоки предмета и
  `BodyPlanDef`/`BodyPartDef` (нужны схемам body/item).
- `Item::temperature_dc` из v0-проекта заменён на `temperature_dk`: движок
  использует одну единицу температуры — деци-Кельвин. JSON/UI конвертируют.
- `BeltSegment::SLOTS_PER_TILE = 4`, `slots` — `std::array<ItemStack, MAX_LEN*4>`
  (128 стеков, 1536 байт).
- `Market` использует `kGoodCount = 64` вместо неопределённого `GOOD_COUNT`.
- `ui_bridge` не включает godot-cpp: контракт — `SimApi`/`UiSink`/`UiArgs`,
  Godot-адаптер `SimServer` реализует его в `src/ui_bridge`.
- `MlClient` и `LuaHost` — интерфейсы (чистые виртуальные методы) для
  тестовых моков; `MlConfig::tasks` — `std::array<bool, 5>`.
- `save` добавлен `ModuleSerializer` для регистрации `serialize(Archive&)`
  без доступа к приватным полям модулей.
- JSON: канонический `fire_rate_per_s` (+ legacy `fire_rate` в v1-данных),
  `move_speed_m_s`, `need_rates.*_per_hour`; схемы лежат в
  `data/schema/<type>.schema.json`.

Открытые вопросы:

- `data/items/rifle_ak.json` пока использует legacy `fire_rate`: файл вне
  прав записи архитектора в этой сессии. После переименования контент-задачей
  legacy-алиас удаляется новой версией схемы.
- `tasks/schema.yaml` и `data/schema/task.schema.json` дублируют друг друга;
  интегратор может свести их к одному источнику.
- `ops/`-настройки ML (`cache`, `show_indicator` из `docs/ML.md`) не входят в
  `MlConfig`; при необходимости — отдельная схема UI-настроек.
