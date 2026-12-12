# ADR-0012: Контракты v0.1 — состояние, единицы и provisional-статус

- **Статус:** accepted (действует до M2-гейта, затем контракты `core`,
  `data`, `world`, `sim` замораживаются)
- **Дата:** 2026-12-12
- **Контекст:** контракты v0 (T0.8) признаны критиком нереализуемыми:
  у stateful-подсистем нет состояния, `EntityId` зависит от `__has_include`,
  `SystemRate` не покрывает 2 Гц и 0.1 Гц, модель `EventBus` противоречит
  per-thread аренам, `JobBoard` не умеет `query`/`release`, `PathSearch` не
  продолжается между тиками, единицы температуры/скоростей расходятся между
  заголовками.
- **Решение:** выпустить v0.1 (заголовки + документация) и оставить горячие
  контракты `provisional` до M2-гейта.

## 1. Решения

### 1.1. `EntityId` = `entt::entity` безусловно

`core.hpp` включает `<entt/entt.hpp>` и объявляет
`using EntityId = entt::entity;`. Fallback `uint32_t`, `__has_include`-ветка,
`ND_CONTRACTS_HAVE_ENTT` и `ND_CONTRACTS_STRICT` удалены; `kNoEntity` —
`entt::null`.

Причина: два варианта одного типа в разных TU — это ODR/ABI-ловушка
(разный layout/перегрузки, несовместимые `std::vector<EntityId>` на границе).
EnTT уже приходит через FetchContent и `neon_deps`, поэтому fallback больше не
нужен. Все модули обязаны пересобраться против одной версии EnTT.

### 1.2. Владение состоянием: owned pimpl vs borrowed view

- **Владеющие** подсистемы (`EventBus`, `TaskPool`, `World`, `SpatialIndex`,
  `JobBoard`, `Scheduler`, `SaveWriter`, `PathSearch`) держат
  `struct Impl; Impl* impl = nullptr;`, запрещают копирование и разрешают
  перемещение. `Impl` создаёт и освобождает модуль-владелец.
- **Borrowed view** (`data::Registry`, `industry::PowerGrid`,
  `industry::PipeNetwork`, `industry::SignalNetwork`) — это handle над
  состоянием, которым владеет модуль: приватный `Impl*`/`const Impl*`,
  копируется, но контракт `Impl` не освобождает.
- `Impl` объявлен, но не определён в контракте; реализация живёт в
  `src/<module>`. Заголовки остаются компилируемыми отдельно.

### 1.3. Тик, частоты, системы

- `SystemRate`: `Hz20`, `Hz10`, `Hz4`, `Hz1`, `HzHalf`, **`Hz2`** (10 тиков) и
  **`HzTenth`** (200 тиков) — покрывает `docs/SPEC.md` §3.
- `SystemContext { World*, Registry*, EventBus*, TaskPool*, Rng*, Clock, dt,
  speed }`; `SystemFn = void(*)(SystemContext&, void* user)`; `SystemDesc.user`;
  `Scheduler::tick(SystemContext&)`. `TaskFn` остаётся только у `TaskPool`.

### 1.4. `EventBus`: per-thread арены + барьерный dispatch

`publish()` копирует payload в арену **потока-публикатора**; `dispatch()`
вызывается на барьере тика, мержит арены в порядке тика и вызывает хендлеры
на потоке-диспетчере. Payload живёт до конца `dispatch()`. Это убирает
противоречие «handlers on publisher thread» и соответствует
`docs/ARCHITECTURE.md` §2.

### 1.5. Работы и пути

- `JobBoard::query(kind, filter, region, out)` возвращает открытые работы;
  `release(id)` снимает исполнителя и возвращает работу в пул без завершения.
  Lifecycle: `create -> claim -> complete | release | cancel`.
- `PathSearch` — resumable-объект: `search_id`, `done`,
  `PathResult step(budget_nodes)`. `PathRequest`/`PathResult` несут
  `search_id`; partial-поиск продолжается на следующем тике, а не теряется.

### 1.6. Данные и реестры (зона B)

- `DefKind` (Material…Event) и generic `Registry::def(DefKind, DefId)`.
- Новые реестры: `ConditionDef`, `ThoughtDef`, `SkillDef`, `FluidDef`,
  `GasDef`, `ToolDef`, `EventDef`.
- `ToolStats` — per-item блок в `ItemDef::tool`; `ToolDef` — registry-level
  вид инструмента.
- `RecipeStack { kind, def, material, count }` вместо `ItemStack` в рецептах.
- `ItemRecord` — явная side-table за `ItemStack::record`.
- `Registry::find(ключ)` и `Registry::find(DefKind, name)`.

### 1.7. Энергия (зона B)

`PowerNode` разделяет энергию и мощность: `capacity_j`/`charge_j` против
`max_charge_w`/`max_discharge_w`. `capacity_w` удалён (для батарей он
неоднозначен). `PowerGrid`/`PipeNetwork`/`SignalNetwork` — borrowed `Impl`.

### 1.8. Единицы

- Температура: единый источник в `core.hpp` —
  `kInvalidTemperatureDk=0xFFFF`, `kMaxTemperatureDk=0xFFFE`,
  `kRoomTemperatureDk=2932` (20.0 °C), `dk_to_kelvin`/`kelvin_to_dk`.
  `Tile` по умолчанию комнатной температуры, `Item::temperature_dk` —
  `uint16_t`.
- Геометрия: `kTileSizeX/Y/Z = 2.0/2.0/2.5 м`. Хранение — тайлы
  (`Vec3i`, `Vec2f`), физика — метры (`Vec3f`). `Velocity` и `Projectile` —
  метры/с; конвертация на границе системы.

### 1.9. Save и render ABI

- `SaveStatus` (`Ok/Busy/InvalidArgument/IoError/NotReady`),
  `SaveWriter::write(...) -> SaveStatus`, `busy()`.
- `ModuleSerializer { name, version, serialize, payload }`.
- `Archive`: `failed`/`ok()`/`bounds()`, `kArchiveEndianTag`.
- `GlyphInstance`: 6 байт (5 payload + padding), offsets закреплены
  `static_assert`.

### 1.10. UI/ML/моддинг (зона B)

`MlConfig` получил `cache`/`show_indicator`; `ui_bridge`/`modding` остаются
чистыми интерфейсами, реализация владеет состоянием приватно.

## 2. Статус стабильности

`core`, `data`, `world`, `sim` — **provisional до M2-гейта**. До гейта
ломающие правки допустимы отдельной задачей архитектора с пересборкой
затронутых зон; перезапуск задач с новым baseline не требуется, если правка
не меняет frozen-контракт (frozen-контрактов сейчас нет). На M2-гейте
`core`/`data`/`world`/`sim` замораживаются: дальше — только задача архитектора
и перезапуск затронутых задач. Остальные контракты остаются provisional.

## 3. Влияние на этапы M1–M8

- **M1 (ядро):** EnTT обязателен; `EventBus`/`TaskPool` получают owned `Impl`;
  `Archive::ok/bounds`; `SystemRate` с `Hz2`/`HzTenth`.
- **M2 (данные/реестры):** `DefKind`, новые таблицы, `Registry` как borrowed
  view, `RecipeStack`/`ItemRecord`, 7 новых схем. Это гейт: после него
  `core`/`data`/`world`/`sim` замораживаются.
- **M3 (мир/рендер):** `Tile` с комнатной температурой по умолчанию,
  `kTileSizeX/Y/Z`, `World`/`SpatialIndex` с owned `Impl`, ABI
  `GlyphInstance`.
- **M4 (пути/работы):** resumable `PathSearch`, `JobBoard::query/release`,
  `Scheduler::tick(SystemContext&)`.
- **M5 (жители):** `Velocity` в `Vec3f` (м/с), `Item::temperature_dk` —
  `uint16_t`; `Needs`/`Mood` не менялись.
- **M6 (промышленность):** `PowerNode` с `capacity_j`/`charge_j`,
  borrowed `PowerGrid`/`PipeNetwork`/`SignalNetwork`, `ItemStack` на лентах.
- **M7 (бой):** `Projectile` в метрах/м·с⁻¹, `DamageEvent` в тайлах.
- **M8 (экономика/мир):** `RecipeStack`, `ItemRecord`, `Registry::def/find`;
  `SaveStatus`/`ModuleSerializer` используются при сохранении мира/экономики.

## 4. Риски

- **ODR/ABI:** смешение старого `uint32_t`-fallback и `entt::entity` (или
  разных версий EnTT) в одном бинарнике ломает layout и перегрузки. Митигация:
  без fallback, один `neon_deps`, полная пересборка после смены контракта.
- **Владение:** borrowed `Impl`/`Registry` не продлевает жизнь владельцу;
  висячий handle — UB. Митигация: правило «владелец живёт дольше handle»,
  `SystemContext`-указатели только на время вызова, owned-типы non-copyable.
- **Неполный `Impl`:** объявленные деструкторы/перемещения не определены до
  обновления заглушек T0.9 — до этого возможны link-ошибки; это ожидаемо.
- **EventBus:** порядок — мерж per-thread арен, а не глобальный total order;
  хендлеры не должны рассчитывать на поток-публикатор или хранение payload.
- **Пути:** `PathSearch` нельзя копировать/терять; иначе прогресс теряется.
- **Единицы:** тайлы и метры — оба `float`; ошибка конвертации не ловится
  компилятором. Митигация: имена полей/комментарии, конвертация на границе,
  code review.
- **Температура:** `0xFFFF` — sentinel, не «очень горячо»; `0xFFFE` — максимум.
- **Save:** `SaveStatus`/версия payload требуют версионирования модулей;
  сейвы v0 несовместимы с v0.1 без миграции.
- **Provisional-окно:** до M2 возможны правки; задачи, начатые до гейта, могут
  потребовать пересборки зон.

## 5. Рассмотренные альтернативы

- Оставить `uint32_t`-fallback: отвергнуто из-за ODR/ABI и разных `EntityId` в
  TU.
- Обеспечить владение везде (owning pimpl): отвергнуто для `Registry` и
  сеток — они являются видами на состояние модуля, копирование handle удобно.
- Синхронный `EventBus` без арен: отвергнуто — противоречит параллельному
  тику и per-thread аренам.
- `PathSearch` как one-shot `PathResult`: отвергнуто — не покрывает
  `partial`/бюджет узлов.
