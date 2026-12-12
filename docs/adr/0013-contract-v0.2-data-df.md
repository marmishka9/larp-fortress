# ADR-0013: Контракты v0.2 — DF-grounded данные и тканевая локализация

- **Статус:** accepted (v0.2, `data` по-прежнему provisional до M2-гейта)
- **Дата:** 2026-12-12
- **Контекст:** после v0.1 `docs/reference/DF_NOTES.md` показал, что для
  M2/M5/M6/M7/M8 не хватает DF-гранулярности: тело — композиция модулей и
  ткани, а не плоский список; существам нужны атаки/походки/физиология;
  материалам — фазы, fracture/edge и reaction classes; рецептам — селекторы
  реагентов и вероятностные продукты; станкам — стоимость постройки, порты,
  топливо/инструменты; фракциям — политика/экономика/посты; ядам/болезням/
  растениям — собственные реестры. Раны должны указывать слой ткани, а
  `Health` — системные витальные показатели.
- **Решение:** выпустить контракты v0.2 (data + entities + combat + схемы +
  документация). `data` остаётся provisional до M2, затем замораживается
  вместе с `core`/`world`/`sim` (ADR-0012).

## 1. Решения

### 1.1. Реестры `Syndrome` / `Interaction` / `Plant`

`DefKind` расширен append-only: `Syndrome=14`, `Interaction=15`, `Plant=16`,
`Count=17`. `Registry` получил `syndrome()`, `interaction()`, `plant()`;
`DefRef` — 17 альтернатив. Это убирает яды/болезни/растения из хардкода
(M2/M5).

### 1.2. Тело: композиция и ткани

- `BodyPlanDef::includes[]` — планы включают другие планы (загружаются
  раньше).
- `BodyPartDef`: `category`, `type`, `side`, `position`, `relations`,
  `relative_size`, упорядоченный `tissues[]` (`TissueTemplateRef`:
  template/material/thickness_relative/order/shape/flags).
- Для людей/животных сохранён fast path `has_fast_tissues` (шесть толщин),
  чтобы горячий код не обходил `tissues[]`; канон — композиция.

### 1.3. Существа

`CreatureDef` получил `attacks[]` (`CreatureAttack`: verb, skill,
body-selector, contact/penetration, prepare/recover, priority, flags,
velocity_mod, inject), `gaits[]` (6 скоростей), `body_size_curve[]`,
`max_age`, `castes[]`, `homeotherm_dk`, `comfort_band_dk`, `vision`, `breath`,
`abilities[]`.

### 1.4. Материалы

`MaterialDef` получил фазы (`solid/liquid/gas/powder`), полный stress-набор
(yield/fracture/strain + torsion/bending/impact), `max_edge`, `absorption`,
heat/cold damage, `fixed_temp_k`, `reaction_classes`/`reaction_products`,
`rots`/`miasma`/`edible`, `phase_links` к fluid/gas. Это связывает
материал↔жидкость↔газ без дублирования.

### 1.5. Рецепты и станки

- `RecipeDef`: `inputs` — `ReagentSelector` (kind/def/material/tag/
  reaction_class/body_component/contains/empty/unrotten/has_edge/preserve/
  count); `outputs`/`byproducts` — `ProductDef` (probability, count, kind,
  def, material, from_reagent, to_container, units); `fuel`, `tools`,
  `heat_required_k`, `categories`.
- `MachineDef`: `build_cost`/`build_labor`/`build_skill`, `work_location`,
  `power_produce_w`/`power_demand_w`, `operating_temp_dk`, `fuel_slot`,
  `tool_slots`, `ports[]`, `allowed_skills`, `queue`.
- Простые stack-строки `{kind,def,material,count}` остаются для build
  cost/equipment/byproducts/economy, но не для рецептов.

### 1.6. Фракции

`FactionDef`: `ethics`, `values`, `positions[]` (number/succession/
responsibilities/appointed_by/squad/requirements), `currencies`,
`permitted_jobs`, `equipment`, `sites`, `biomes`, `religions`, `max_pop`.

### 1.7. Тканевая локализация (entities/combat)

- `BodyPart`: `std::array<TissueLayer, kMaxTissueLayers>` (8) +
  `tissue_count`; `kDefaultTissueLayerCount=6`, `kNoTissueLayer=0xFF`;
  категория/тип/сторона остаются def-side.
- `Wound` (дописано в конец): `tissue_layer`, `severed`, `arterial`,
  `nerve_damage`; `sizeof(Wound) == 36`.
- `Health` (дописано в конец): `oxygen`, `temperature_dk`
  (`kBodyTemperatureDk=3101`), `dizziness`, `nausea`, `grime`.
- `DamageEvent::tissue_layer`; `Attack::natural_attack` — индекс в
  `CreatureDef::attacks` (0 = нет; при нём `weapon == 0`).

### 1.8. Схемы

19 схем: к 16 из v0.1 добавлены `syndrome`, `interaction`, `plant`;
обновлены `material`, `body`, `creature`, `recipe`, `machine`, `faction`.

## 2. Влияние на этапы

- **M2 (данные):** `DefKind`/реестры/схемы, material phases/reactions,
  recipe selectors, syndrome/interaction/plant. Гейт: `core/data/world/sim`
  замораживаются.
- **M5 (жители):** body composition, creature attacks/gaits/castes,
  wound tissue layer, Health oxygen/temperature.
- **M6 (промышленность):** machine build/ports/fuel/tools, recipe
  reagent/product.
- **M7 (бой):** `DamageEvent.tissue_layer`, `Attack.natural_attack`.
- **M8 (экономика/мир):** faction politics/economy, plant byproducts,
  syndrome effects в историях/болезнях.

## 3. Риски и что осталось

- **`Attack.natural_attack` типизирован как `DefId`**, хотя это индекс:
  риск путаницы с настоящим def-id. При стабилизации — `AttackId` или
  `DefKind::Attack`.
- **Комментарий `combat.hpp`** всё ещё говорит «data v0.1 не отдаёт attacks»;
  это устаревший текст, правится отдельной задачей (заголовок вне зоны docs).
- **Ёмкость тканей 8:** планы с большим числом слоёв загрузчик обязан
  отвергать, не обрезать.
- **Save version bump:** `Wound` (36 байт) и дописанные поля `Health`/
  `BodyPart` меняют layout; нужен `kSaveFormatVersion`/миграция до включения
  сохранений в M2/M5.
- **StackState (температура/порча предметов)** пока не определён: side-table
  для `ItemStack` — отдельное решение.
- **Не все DF-поля покрыты:** interaction `ADD_SYNDROME`/`ANIMATE`, plant
  `DRINK`/`MILL`/`THREAD`, `VISION_ARC`/`SMELL_TRIGGER` — следующие
  расширения; сейчас минимальный набор для M2/M5.
- **Loader-валидация:** селекторы реагентов, `from_reagent`, `fuel_slot`,
  `ports`, `tissue_count` — обязательные проверки, иначе ошибки уйдут в
  runtime.
- `data` v0.2 остаётся provisional до M2; после гейта — заморозка.
