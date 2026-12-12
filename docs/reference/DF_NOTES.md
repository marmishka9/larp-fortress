# DF 53.17 raws → наши контракты

Источник: `.reference/df/data/vanilla/` (DF Classic 53.17). Это рабочие заметки
для M2/M5; не спека. Ссылки на файлы/токены — в отчёте explorer.

## 1. Body plan

DF разделяет три слоя:

1. `body_default.txt` — модули частей (`[BP:...]`, `[CON:...]`,
   `[CONTYPE:...]`, `[CATEGORY:...]`, `[RIGHT]/[LEFT]`, флаги `GRASP`,
   `STANCE`, `THOUGHT`, `FLIER`).
2. `tissue_template_default.txt` — ~40 шаблонов тканей: материал, толщина,
   `VASCULAR`, `PAIN_RECEPTORS`, `INSULATION`, `STRUCTURAL`, `FUNCTIONAL`,
   `CONNECTS`, `SETTABLE`, `SPLINTABLE`, `TISSUE_SHAPE`.
3. `b_detail_plan_default.txt` — декларативные планы: `BP_LAYERS` с порядком
   снаружи внутрь и относительными процентами, `BP_POSITION`,
   `BP_RELATION`, `BP_RELSIZE`, `TL_MAJOR_ARTERIES`, `TENDONS`, `LIGAMENTS`,
   `HAS_NERVES`, `BLOOD`, `PUS`.

Вывод: тело — композиция модулей + план слоёв, а не плоский список частей.
Наши `BodyPartDef`/`BodyPlanDef` должны получить `includes[]`, категории,
стороны, позиции/отношения, произвольные ткани с порядком и флагами; быстрый
путь «6 стандартных слоёв» оставить для людей/животных.

## 2. Материалы

DF хранит материал как вещество с фазами:

- `STATE_NAME/ADJ/COLOR` для SOLID/LIQUID/GAS/POWDER;
- `SOLID_DENSITY`, `LIQUID_DENSITY`, `MOLAR_MASS`;
- 6 типов нагрузки × `YIELD/FRACTURE/STRAIN_AT_YIELD`;
- `MAX_EDGE`, `ABSORPTION`, `HEATDAM_POINT`, `COLDDAM_POINT`,
  `MAT_FIXED_TEMP`;
- `ITEMS_*`, `REACTION_CLASS`, `MATERIAL_REACTION_PRODUCT`;
- `ROTS`, `GENERATES_MIASMA`, `MEAT`, `EDIBLE_*`;
- `ENTERS_BLOOD` + `SYNDROME` + `CE_*`.

Вывод: `MaterialDef` + `FluidDef` + `GasDef` должны быть связаны фазовыми
ссылками; иначе вода/пар/лёд, кровь/лужа, нефть/испарение будут дублироваться.
Для боя нужны `MAX_EDGE` и fracture/strain, а не только yield.

## 3. Существа

`CreatureDef` в DF содержит:

- `ATTACK:*` с селектором части (`BY_TYPE`, `BY_CATEGORY`), скиллом,
  `CONTACT_PERC`, `PENETRATION_PERC`, `PREPARE_AND_RECOVER`, приоритетом,
  флагами (`WITH`, `EDGE`, `CANLATCH`, `BAD_MULTIATTACK`), инъекциями;
- `GAIT:*` (WALK/CLIMB/SWIM/CRAWL/FLY) с разгоном, поворотом, энергией;
- `BODY_SIZE`, `MAXAGE`, `BABY/CHILD`, касты;
- `HOMEOTHERM`, `NOBREATHE`, `EXTRAVISION`, `LOW_LIGHT_VISION`,
  `VISION_ARC`, `SMELL_TRIGGER`;
- `PHYS_ATT_RANGE`, `MENT_ATT_RANGE`, `PERSONALITY`;
- `POPULATION_NUMBER`, `BIOME`, `PETVALUE`, `LARGE_ROAMING`;
- `SECRETION`, `CAN_DO_INTERACTION`.

Вывод: без `attacks[]`, `gaits[]`, физиологии и экологии M5 захардкодит
животных. `move_speed_m_s` недостаточно.

## 4. Реакции и мастерские

`REACTION` — это селекторы, а не пары item/material:

- `REAGENT:A:150:BAR:NO_SUBTYPE:METAL:ZINC`, `REACTION_CLASS:FLUX`,
  `HAS_MATERIAL_REACTION_PRODUCT`, `USE_BODY_COMPONENT`, `CONTAINS`,
  `EMPTY`, `UNROTTEN`, `HAS_EDGE`;
- `PRODUCT:100:9:BAR:...` + `PRODUCT_DIMENSION` (единицы),
  `PRODUCT_TO_CONTAINER`, `GET_MATERIAL_FROM_REAGENT`;
- `FUEL`, `SKILL`, несколько `BUILDING`.

Вывод: `RecipeStack` должен стать `ReagentSelector`/`ProductDef` с
вероятностью, единицами, материалом из реагента и контейнером. Иначе «любая
кожа», «пустая бочка», «флюс» невыразимы.

`MachineDef` в DF: `DIM`, `WORK_LOCATION`, `BUILD_LABOR`, `BUILD_ITEM`,
`BUILD_KEY`, `TILE/COLOR`. У нас нет стоимости постройки, портов
item/fluid/gas, топливного слота, генерации энергии.

## 5. Синдромы, взаимодействия, растения

- `SYNDROME` + `CE_*`: маршруты CONTACT/INHALED/INJECTED/INGESTED, доза,
  вероятность, начало/пик/конец, `RESISTABLE`, `SIZE_DILUTES`, лечение.
- `INTERACTION`: source/target/effect (CONTACT, MATERIAL_EMISSION,
  ADD_SYNDROME, ANIMATE, HIDE, CLEAN).
- `PLANT`: `GROWTH`, `GROWTH_TIMING`, `GROWTH_HOST_TILE`, `SEED`, `DRINK`,
  `MILL`, `THREAD`, яды на материале.

Вывод: нужны `DefKind::Syndrome/Interaction/Plant` и минимальные дефы до M2,
иначе яды/болезни/растения уйдут в хардкод.

## 6. Фракции

`entity_default.txt`: 22 этики, 30 ценностей, посты с `NUMBER/SUCCESSION/
RESPONSIBILITY/SQUAD/APPOINTED_BY/REQUIRED_OFFICE`, валюты, разрешённые
работы, снаряжение, сайты/биомы, религии, `MAX_START_POP`.

Вывод: `FactionDef` из 5 полей слишком беден для M8; добавить политику,
экономику, посты, снаряжение, сайты.

## 7. Что делать (приоритет)

1. `CreatureDef.attacks/gaits/body_size/physiology` — M5.
2. `BodyPlanDef` композиция/категории/ткани — M5.
3. `MaterialDef` фазы + fracture/edge + reaction classes — M2/M5.
4. `RecipeDef` reagent selectors/products — M2.
5. `MachineDef` build/ports/fuel/tools — M6.
6. `Syndrome/Interaction/Plant` + расширенный `ConditionKind` — M2/M5.
7. `Wound.tissue_layer/severed/arterial` + `Health.oxygen/temperature` — M7.
8. `FactionDef` этика/ценности/посты — M8.
9. `ItemStack` side-table для температуры/порчи — M2/M5.
10. `PlantDef` и `DefKind::Plant` — M2.
