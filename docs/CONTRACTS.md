# CONTRACTS — модули, зоны, интерфейсы

Документ описывает **замороженные** границы между модулями. Кодеры работают
против этих интерфейсов и не меняют их. Изменения — только через `architect`
и отдельную задачу (см. `AGENTS.md` §3).

Статус: v0 (проект). В Этапе 0 контракты превращаются в реальные заголовки и
JSON-схемы, после чего замораживаются.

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
- `sim` не лезет во внутренности `industry`, только через контракт.

### 1.1. Уровни стабильности

| Уровень | Контракты | Правило изменения |
|---|---|---|
| `frozen` | `core`, `data`, `world`, `sim` | Только задача архитектора + перезапуск затронутых задач с новым baseline |
| `provisional` | остальные | Можно менять без перезапуска, если сигнатуры не ломаются; пересборка зон обязательна |

Это компромисс: горячие контракты (тик, мир, работы, данные) действительно
морозятся, остальные остаются версионируемыми, чтобы не сжигать батчи на
каждой правке.

---

## 2. core.hpp

```cpp
namespace nd {

using EntityId = entt::entity;
using DefId = uint16_t;          // стабильный id из реестра
using Tick = uint64_t;
using JobId = uint32_t;
using TagId = uint16_t;
using BodyPlanId = uint16_t;
using BodyPartId = uint16_t;
using FactionId = uint16_t;
using SkillId = uint16_t;
using SignalId = uint16_t;

struct Vec3i { int16_t x, y, z; };
struct Vec2f { float x, y; };
struct Vec3f { float x, y, z; };

// Единый архив для сохранений и снимков. Каждый модуль сериализует себя сам.
struct Archive {
  bool writing;
  void bytes(void* data, size_t size);
  template <class T> void field(T& value) { bytes(&value, sizeof(T)); }
  void string(std::string& value);
};

struct Rng {
  uint64_t state;
  uint32_t next_u32();
  float next_float();            // [0,1)
  int range(int lo, int hi);     // включительно
};

struct EventBus {
  // payload живёт в арене тика; lifetime = до барьера
  void publish(EventId id, const void* payload, size_t size);
  template <class T> void subscribe(EventId id, T* owner, void (*fn)(T*, const T&));
};

struct TaskPool {
  void submit(Task fn, TaskPriority prio = TaskPriority::Normal);
  void wait_all();
};

struct Clock {
  Tick tick;
  uint32_t tick_in_day;          // 0..1199
  uint32_t day;                  // 1..28
  uint32_t month;                // 1..12
  uint32_t year;
};

} // namespace nd
```

Правила:

- `EntityId` никогда не хранится дольше, чем живёт сущность; для ссылок —
  `entt::entity` + версия (EnTT делает это сам).
- `DefId` стабилен только в пределах набора дефов; в сохранении пишется строка
  `namespace:name` и хеш набора.
- `Rng` — не потокобезопасен; у каждой системы свой экземпляр с сидом.
- `Archive` — единственный способ сериализации; модуль пишет и читает свои
  поля симметрично, версия формата — в `SaveHeader`.
- События аллоцируются в per-thread арене и мержатся на барьере; указатели
  на payload валидны только до конца тика.

Вспомогательные типы (`EventId`, `TaskPriority`, `TaskFn`, `SystemRate`,
`AccessSet`, `WoundType`, `ItemCategory`, `Diet`, `TraitId`, `ContractKind`,
`PowerNodeKind`) объявляются в `core.hpp`/`data.hpp` при реализации контрактов
v0; в примерах они опущены для краткости.

---

## 3. data.hpp

```cpp
struct MaterialDef {
  DefId id;
  std::string key;               // "material:steel"
  std::string name_key;
  float density_kg_m3;
  float hardness;
  float tensile_yield_pa;
  float compressive_yield_pa;
  float shear_yield_pa;
  float elastic_modulus_pa;
  float melting_k;
  float boiling_k;
  float ignition_k;
  float conductivity_w_mk;
  float electrical_conductivity;
  float specific_heat_j_kgk;
  float radioactivity_bq_kg;
  float toxicity;
  float value;
  uint32_t color;
  std::vector<TagId> tags;
};

struct ItemStack {
  DefId def = 0;
  DefId material = 0;
  uint8_t quality = 0;           // 0..4
  uint8_t count = 0;
  uint16_t durability = 0;
  uint32_t record = 0;           // 0 = нет истории, иначе индекс ItemRecord
};
static_assert(sizeof(ItemStack) == 12);

struct ItemDef {
  DefId id;
  std::string key;               // "item:rifle_ak"
  std::string name_key;
  ItemCategory category;
  float mass_kg;
  float volume_l;
  uint16_t stack_max;
  uint16_t max_durability;
  std::vector<TagId> tags;
  // оружие, еда, инструмент, контейнер — через optional-блоки
};

struct CreatureDef {
  DefId id;
  BodyPlanId body;
  float size;
  std::vector<NeedRate> need_rates;
  std::vector<TraitId> traits;
  Diet diet;
  float move_speed;
};

struct RecipeDef {
  DefId id;
  std::vector<ItemStack> inputs;
  std::vector<ItemStack> outputs;
  float work_seconds;
  float power_w;
  float heat_w;
  SkillId skill;
  uint8_t skill_level;
  std::vector<TagId> machine_tags;
};

struct MachineDef {
  DefId id;
  std::string name_key;
  Vec3i size;
  float power_demand_w;
  float heat_w;
  std::vector<TagId> recipe_tags;
  std::vector<TagId> tags;
};

struct FactionDef {
  DefId id;
  std::string name_key;
  std::string archetype;
  float aggression;
  float trade;
  uint8_t tech_level;
  std::vector<TagId> tags;
};

struct Registry {
  const MaterialDef* material(DefId) const;
  const ItemDef* item(DefId) const;
  const CreatureDef* creature(DefId) const;
  const RecipeDef* recipe(DefId) const;
  const MachineDef* machine(DefId) const;
  const FactionDef* faction(DefId) const;
  DefId find(std::string_view key) const;
};
```

---

## 4. world.hpp

```cpp
struct Tile {
  uint8_t type;
  uint8_t liquid;               // FluidId, 0 = нет
  uint8_t liquid_level;         // 0..7
  uint8_t gas;                  // GasId, 0 = нет
  uint8_t gas_conc;             // 0..255, концентрация
  uint8_t light;                // 0..255
  uint16_t flags;
  uint16_t material;            // MaterialId, до 65535
  uint16_t temperature_dk;      // деци-Кельвин, 0..6553.5 K
  uint32_t reserved;
};
static_assert(sizeof(Tile) == 16);

// Температура внутри — деци-Кельвин (temperature_dk), одна единица на весь
// движок. JSON и UI используют K/°C и конвертируют на границе. Диффузия
// считает float-аккумулятор на активный чанк, иначе приращения меньше
// 1 деци-градуса «застревают» и тепло не доходит до соседа.

struct ChunkPos { int16_t x, y, z; };

struct Chunk {
  static constexpr int SIZE = 16;
  std::array<Tile, SIZE * SIZE * SIZE> tiles;
  std::vector<uint16_t> fluid_active;   // локальные индексы
  std::vector<uint16_t> temp_active;
  std::vector<uint16_t> gas_active;
  uint32_t version;
  uint16_t flags;                        // dirty, sleeping, has_entities
};

struct World {
  Vec3i size;
  Tile& at(Vec3i p);
  const Tile& at(Vec3i p) const;
  Chunk* chunk(ChunkPos p);
  bool in_bounds(Vec3i p) const;
  void mark_dirty(Vec3i p);
};

struct PathRequest {
  Vec3i from, to;
  uint32_t agent;
  uint16_t max_cost;
  uint8_t traffic_class;
  uint8_t priority;              // 0 = высокий
  uint32_t deadline_tick;        // после — отмена
  uint32_t budget_nodes;         // квота на этот тик
};

struct PathResult {
  std::vector<Vec3i> points;
  uint32_t cost;
  bool found;
  bool partial;                  // time-sliced: продолжить на следующем тике
};

struct SpatialIndex {
  void insert(EntityId e, Vec3i p);
  void update(EntityId e, Vec3i p);
  void remove(EntityId e);
  void query_radius(Vec3i c, float r, std::vector<EntityId>& out) const;
};
```

---

## 4a. worldgen.hpp

```cpp
struct SiteParams {
  Vec3i size;                    // 256×256×192 по умолчанию
  uint64_t seed;
  int16_t surface_z;             // 160
  uint32_t region_cell;          // клетка глобальной карты
};

struct WorldCell {
  uint8_t biome;
  uint16_t elevation_m;
  uint16_t moisture;
  uint16_t temperature_dk;
  uint16_t faction;
  uint32_t site_flags;
};

struct WorldMap {
  int width, height;             // 1024×1024 по умолчанию
  std::vector<WorldCell> cells;
};

struct HistoryEvent {
  uint32_t year;
  uint16_t kind;
  FactionId a, b;
  uint32_t site;
  uint32_t payload;
};
```

`worldgen` генерирует глобальную карту, историю-lite и локальный участок.
Он не зависит от `sim` и `combat`; только от `core`, `data`, `world`.

---

## 5. sim.hpp

```cpp
struct Needs {
  uint8_t hunger, thirst, sleep, comfort, hygiene, social, fun, safety;
};

struct Mood {
  int16_t stress;                // 0..100
  int16_t mood;                  // -100..100
};

struct Personality {
  std::array<uint8_t, 50> facets;
  std::array<uint8_t, 12> values;
};

struct Thought {
  DefId id;
  int16_t weight;
  Tick expires_tick;
  EntityId about;
};

struct Job {
  JobId id;
  JobKind kind;
  EntityId assignee;
  Vec3i target;
  uint32_t work_total;
  uint32_t work_done;
  uint8_t priority;              // 1..5
  uint16_t filter;
};

struct JobBoard {
  JobId create(JobKind kind, Vec3i target);
  bool claim(JobId id, EntityId who);
  void complete(JobId id);
  void cancel(JobId id);
  const Job* get(JobId id) const;
};

struct SystemDesc {
  const char* name;
  SystemRate rate;               // 20/10/4/1/0.5 Гц
  float budget_ms;               // wall-time на тик
  float max_cpu_ms;              // суммарное CPU-время
  AccessSet read, write;         // для проверки гонок и планирования
  TaskFn fn;
};

struct Scheduler {
  void register_system(SystemDesc desc);
  void tick(World& world, const Clock& clock);
};
```

---

## 6. entities.hpp

```cpp
struct Position { Vec3i tile; Vec2f sub; };
struct Velocity { Vec2f v; };

struct BodyPart {
  BodyPartId id;
  BodyPartId parent;
  float size;
  std::array<TissueLayer, 6> tissues; // кожа, жир, мышца, фасция, хрящ, кость
  uint32_t functions;            // битовая маска
  bool vital;
};

struct Body {
  BodyPlanId plan;
  std::vector<BodyPart> parts;
};

struct Wound {
  WoundType type;
  BodyPartId part;
  float depth;
  float size;
  float bleeding;
  float pain;
  float infection;
  uint32_t created_tick;
};

struct Condition {
  DefId id;
  float severity;
  uint32_t expires_tick;
};

struct Health {
  float blood;                   // 0..1
  float pain;                    // 0..1
  float shock;                   // 0..1
  float consciousness;           // 0..1
  std::vector<Wound> wounds;
  std::vector<Condition> conditions;
};

struct Item {
  DefId def;
  DefId material;
  uint8_t quality;               // 0..4
  uint16_t durability;
  uint16_t stack;
  float temperature_dc;
  EntityId container;
};

struct Inventory { std::vector<EntityId> items; };
struct Equipment { EntityId weapon, armor, helmet, backpack; };
struct Relationship { EntityId other; int16_t opinion; uint8_t flags; };
```

---

## 7. industry.hpp

```cpp
struct PowerNode {
  PowerNodeKind kind;            // generator, battery, substation
  Vec3i pos;
  float capacity_w;
  float charge_j;
  uint8_t priority;
};

struct PowerGrid {
  void add_node(EntityId e);
  void remove_node(EntityId e);
  void rebuild_links();
  void update(float dt);         // 4 Гц
  float available_at(Vec3i pos) const;
};

struct BeltSegment {
  static constexpr int MAX_LEN = 32;
  Vec3i start;
  uint8_t length;
  uint8_t direction;
  // 4 слота на тайл; ItemStack несёт качество, износ и record истории.
  std::array<ItemStack, MAX_LEN * 4> slots;
  void update(float dt);
};

struct Inserter {
  Vec3i pos;
  uint8_t direction;
  DefId filter_item;
  uint64_t tag_mask;             // фильтр по тегам
  float cooldown;
};

struct HaulRequest {
  DefId item;
  uint16_t count;
  EntityId machine;
  Vec3i target;
  uint8_t priority;
};

struct Machine {
  DefId def;
  DefId recipe;
  float progress;
  float power_draw_w;
  float heat_w;
  uint8_t state;                 // idle, working, blocked, broken
  std::vector<ItemStack> input;
  std::vector<ItemStack> output;

  // Гибридная логистика: industry сообщает потребность, sim создаёт Job.
  std::vector<HaulRequest> pending_inputs() const;
  bool consume(const ItemStack& stack);
};

struct PipeNetwork {
  void add_pipe(Vec3i p);
  void update(float dt);         // 10 Гц, давление и поток
};

struct SignalNetwork {
  SignalId intern(std::string_view name); // только на границе загрузки/UI
  void set_signal(SignalId id, int32_t value);
  int32_t get_signal(SignalId id) const;
  void update(float dt);         // 4 Гц
};
```

---

## 8. combat.hpp

```cpp
struct Projectile {
  Vec3f pos;
  Vec3f prev;
  Vec3f vel;
  float mass;
  float energy_j;
  float penetration;
  EntityId shooter;
  DefId ammo;
};

struct Attack {
  EntityId attacker;
  EntityId target;
  DefId weapon;
  Vec3i aim;
  uint8_t mode;                  // single, burst, melee, throw
};

struct DamageEvent {
  EntityId target;
  BodyPartId part;
  WoundType type;
  float energy_j;
  float penetration;
  Vec3i from;
};

struct Squad {
  std::vector<EntityId> members;
  SquadOrder order;
  Vec3i order_pos;
  uint8_t formation;
};
```

---

## 9. economy.hpp

```cpp
struct Market {
  float price[GOOD_COUNT];
  float supply[GOOD_COUNT];
  float demand[GOOD_COUNT];
  void update_daily();
};

struct Caravan {
  FactionId faction;
  Vec3i world_pos;
  std::vector<ItemStack> cargo;
  uint32_t eta_tick;
};

struct Contract {
  ContractKind kind;
  FactionId faction;
  ItemStack reward;
  uint32_t deadline;
  uint32_t progress;
};
```

---

## 10. render.hpp

```cpp
struct GlyphInstance {
  uint16_t glyph;
  uint8_t fg;
  uint8_t bg;
  uint8_t flags;
};

struct RenderSnapshot {
  Vec3i camera_tile;
  int16_t z;
  std::vector<GlyphInstance> glyphs;
  uint32_t version;
};

struct Camera {
  Vec2f center;
  int16_t z;
  float zoom;
};
```

Рендер получает **копию** видимого среза. Он не читает `World` напрямую.

---

## 11. ui_bridge.hpp

```cpp
class SimServer : public godot::Node {
  void start_new_game(uint64_t seed, godot::Dictionary params);
  void load_game(godot::String path);
  void save_game(godot::String path);
  void set_speed(int speed);
  void pause(bool paused);
  void issue_command(godot::Dictionary cmd);
  godot::Dictionary query(godot::String what, godot::Dictionary args);
  // сигналы: tick_done, event, alert, selection_changed
};
```

Правила моста:

- Не более одного вызова на экран за кадр, кроме событий.
- Данные — `PackedInt32Array`, `PackedFloat32Array`, `Dictionary`, не объекты
  на каждый тайл.
- Ошибки команд возвращаются кодом, а не исключением.

---

## 12. ml.hpp

```cpp
enum class MlTask { CombatForecast, ActionForecast, EventText, DialogueText, EconomyHint };

struct MlConfig {
  bool enabled = false;
  std::string base_url;
  std::string model;
  std::string api_key;
  int timeout_ms = 4000;
  int max_tokens = 300;
  float temperature = 0.7f;
  bool tasks[5] = {false, false, false, false, false};
};

struct MlRequest {
  MlTask task;
  std::string payload_json;      // вход по схеме
  uint64_t created_tick;
};

struct MlResult {
  bool ok;
  std::string json;              // выход по схеме
  float confidence;
  std::string error;
};

class MlClient {
  void configure(const MlConfig& cfg); // url, model, key, enabled tasks
  void enqueue(MlRequest req);
  bool poll(MlResult& out);            // неблокирующий
  void cancel_stale(uint64_t tick);
};
```

---

## 13. modding.hpp / save.hpp (кратко)

```cpp
struct LuaValue;                       // variant: nil, bool, int, float, string
using LuaArgs = std::vector<LuaValue>;

struct LuaHost {
  bool load_mod(std::string_view path);
  void call_hook(std::string_view name, const LuaArgs& args);
  void set_instruction_budget(uint64_t budget);
};

struct SaveHeader {
  uint32_t version;
  uint64_t seed;
  std::string game_version;
  std::string defs_hash;
  std::vector<std::string> mods;
  uint64_t tick;
  std::string date;              // игровая дата
  uint32_t population;
};

// Снимок собирается на барьере тика (инкрементально по чанкам/сущностям),
// затем IO-поток только сжимает и пишет. Живой World из чужого потока не
// читается.
struct FrozenSnapshot {
  std::vector<std::byte> data;
  uint64_t tick;
  uint32_t generation;
};

struct SaveWriter {
  void write(const SaveHeader& header, const FrozenSnapshot& snapshot);
  void flush_async(std::filesystem::path path);
};
```

`serialize(Archive&)` реализует каждый модуль в своей зоне: `World`,
`Sim`, `Industry`, `Combat`, `Economy`, `Modding`. `save` не лезет в их
приватные поля, а вызывает их сериализацию.

---

## 14. JSON-схемы

Соглашения:

- `$id`: `https://neon-depths.local/schema/<type>.json`.
- Все дефы имеют `schema_version` (целое) и `id` вида `namespace:name`.
- Единицы — в имени поля: `_kg`, `_m`, `_s`, `_w`, `_j`, `_pa`, `_k`, `_c`.
- Цвета — `#RRGGBB`.
- Тексты — только ключи локализации (`name_key`, `desc_key`).
- Теги — массив строк `tag:...`.
- Неизвестные поля запрещены (`additionalProperties: false`) в v0, чтобы
  ловить опечатки; расширение — через новую версию схемы.

### 14.1. Материал

```json
{
  "schema_version": 1,
  "id": "material:steel",
  "name_key": "material.steel",
  "density_kg_m3": 7850,
  "hardness": 150,
  "tensile_yield_pa": 250000000,
  "compressive_yield_pa": 250000000,
  "shear_yield_pa": 150000000,
  "elastic_modulus_pa": 200000000000,
  "melting_k": 1811,
  "boiling_k": 3134,
  "ignition_k": 0,
  "conductivity_w_mk": 50,
  "electrical_conductivity": 6000000,
  "specific_heat_j_kgk": 490,
  "radioactivity_bq_kg": 0,
  "toxicity": 0,
  "value": 12,
  "color": "#9aa4ad",
  "tags": ["tag:metal", "tag:conductive"]
}
```

### 14.2. Предмет

```json
{
  "schema_version": 1,
  "id": "item:rifle_ak",
  "name_key": "item.rifle_ak",
  "category": "weapon",
  "mass_kg": 3.8,
  "volume_l": 6.0,
  "stack_max": 1,
  "max_durability": 1200,
  "tags": ["tag:firearm", "tag:rifle"],
  "weapon": {
    "damage": 34,
    "penetration": 0.62,
    "accuracy": 0.78,
    "range_m": 350,
    "fire_rate": 10,
    "magazine": 30,
    "ammo": "ammo:762x39"
  }
}
```

### 14.3. Рецепт

```json
{
  "schema_version": 1,
  "id": "recipe:smelt_steel",
  "name_key": "recipe.smelt_steel",
  "inputs": [
    { "item": "item:iron_ore", "count": 2 },
    { "item": "item:coal", "count": 1 }
  ],
  "outputs": [
    { "item": "item:steel_bar", "count": 1 }
  ],
  "work_seconds": 8,
  "power_w": 4000,
  "heat_w": 1200,
  "skill": "skill:metallurgy",
  "skill_level": 0,
  "machine_tags": ["tag:smelter"]
}
```

### 14.4. Станок

```json
{
  "schema_version": 1,
  "id": "machine:smelter",
  "name_key": "machine.smelter",
  "size": [2, 2, 1],
  "power_demand_w": 4000,
  "heat_w": 1200,
  "recipe_tags": ["tag:smelting"],
  "tags": ["tag:industry", "tag:hot"]
}
```

### 14.5. Существо

```json
{
  "schema_version": 1,
  "id": "creature:human",
  "name_key": "creature.human",
  "body": "body:humanoid",
  "size": 1.0,
  "move_speed": 1.4,
  "diet": "omnivore",
  "need_rates": {
    "hunger_per_hour": 4,
    "thirst_per_hour": 8,
    "sleep_per_hour": 3
  },
  "tags": ["tag:humanoid", "tag:sapient"]
}
```

### 14.6. Фракция

```json
{
  "schema_version": 1,
  "id": "faction:raiders",
  "name_key": "faction.raiders",
  "archetype": "raider_gang",
  "aggression": 0.8,
  "trade": 0.1,
  "tech_level": 3,
  "tags": ["tag:hostile", "tag:human"]
}
```

---

## 15. Схема задачи

```yaml
id: M4-PATH-01
milestone: M4
title: "Иерархический A*: макро-граф и локальный поиск"
goal: "Путь до 512 тайлов за <= 2 мс в среднем"
zone:
  - src/world/path/**
  - tests/world/path/**
contracts:
  - include/contracts/world.hpp
depends_on:
  - M4-CHUNK-01
parallel_safe: false
reason: "Нужен готовый ChunkGrid из M4-CHUNK-01"
checks:
  build: "cmake --build build --target world_path"
  test: "ctest --test-dir build -R path"
  bench: "./tools/bench --scene path_512 --budget-ms 2"
acceptance:
  - "Средняя цена пути 512 тайлов <= 2 мс"
  - "Нет утечек под ASan"
  - "Отмена устаревших запросов работает"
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
   baseline.

---

## 17. Что должно быть создано в Этапе 0

- `include/contracts/core.hpp`, `data.hpp`, `world.hpp`, `worldgen.hpp`,
  `sim.hpp`, `entities.hpp`, `industry.hpp`, `combat.hpp`, `economy.hpp`,
  `render.hpp`, `ui_bridge.hpp`, `ml.hpp`, `modding.hpp`, `save.hpp`.
- `data/schema/*.schema.json` для material, item, recipe, machine, creature,
  faction, body, task, ml.
- Заглушки реализаций, чтобы каждая зона собиралась отдельно.
- Тесты-заглушки, которые компилируются и падают с `TODO`.
- `docs/CONTRACTS.md` версии v0 с датой заморозки.
