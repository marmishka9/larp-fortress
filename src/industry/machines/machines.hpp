#pragma once

// ---------------------------------------------------------------------------
// src/industry/machines/machines.hpp — станки и рецепты (задачи M6-MACHINES-01/02).
//
// Зона: src/industry/machines/** (AGENTS.md §2). Контракт не меняется:
//   * `nd::Machine`, `nd::HaulRequest`, `nd::ItemStack` — из
//     include/contracts/industry.hpp и include/contracts/data.hpp;
//   * `Machine` живёт компонентом в entt::registry (так его уже читает
//     PowerSystem: power/power_system.cpp), поэтому MachineSystem работает
//     поверх того же registry и не держит второй копии состояния.
//
// Модель (docs/SPEC.md §10.2):
//   * тик 20 Гц (kTickSeconds). На каждый станок — один шаг: разгрузить
//     готовую продукцию, выбрать заказ, проверить питание и входы, сдвинуть
//     прогресс, при `progress >= 1` выдать продукты и учесть заказ;
//   * рецепт выбирается из очереди заказов по тегам: `MachineDef::recipe_tags`
//     должно пересекаться с `RecipeDef::machine_tags` (пустой список с любой
//     стороны = «любой»). Несовместимые заказы пропускаются, но не удаляются;
//   * входы — `RecipeDef::inputs` (`ReagentSelector`) по содержимому
//     `Machine::input`; выходы и побочные продукты — `ProductDef` в
//     `Machine::output`. Входы снимаются одной транзакцией: либо все, либо
//     ничего (нет ветки, где предмет списан без запуска партии);
//   * `RecipeDef::work_seconds` — время партии; `progress` — доля 0..1 из
//     контракта. `RecipeDef::power_w` — потребление во время работы,
//     `RecipeDef::heat_w` + `MachineDef::heat_w` — тепло. Нехватка мощности
//     (brownout) переводит станок в blocked и замораживает прогресс;
//   * качество 0..4 считается на старте партии из навыка работника, требования
//     рецепта и бонуса станка/инструментов; все предметные продукты партии
//     получают одно качество;
//   * заказы: Once (одна партия), Repeat (бесконечно), Until (повторять, пока
//     на выходе не станет >= count единиц основного продукта);
//   * приоритет заказа 1..5 (1 — самый высокий) выбирает, какую партию машина
//     запустит следующей; при равном приоритете сохраняется порядок постановки.
//     Приоритет также уходит в `HaulRequest::priority` при заявке на входы;
//   * износ (`Runtime::wear`, 0..1) растёт только во время работы
//     (`wear_per_second`, по умолчанию ~30 минут непрерывной работы на полный
//     износ). При wear >= 1 станок ломается (`Machine::state == broken`),
//     партия замораживается, входы не возвращаются; ремонт обнуляет износ;
//   * обслуживание (`maintain`, M43-MACHINES-02) — плановое снижение износа и
//     временный бонус к качеству на 1..3 следующие партии (окно зависит от
//     навыка: `1 + skill01 * 2`). Оно не трогает прогресс, очередь и заказы:
//     станок продолжает ту же партию, следующая начнётся с бонусом. Сломанный
//     станок обслуживать нельзя — сначала `set_broken(entity, false)` (ремонт);
//     бонус не складывается: повторное обслуживание лишь продлевает окно и не
//     съедает заряд идущей бонусной партии;
//   * гибридная логистика: станок только объявляет потребность
//     (`pending_inputs`/`collect_demands`), Job создаёт sim. Доставка — запись
//     в `Machine::input` (так делает sim/work); изъятие входов при старте
//     партии — `consume_inputs` (та же семантика, что у контрактного
//     `Machine::consume`).
//
// Потери предметов исключены: продукция, которой не хватило места в
// `Machine::output` (лимит стеков), остаётся в staging станка и раскладывается
// на следующих тиках; `remove_machine` не удаляет станок с неразгруженным
// staging. Поломка (`set_broken`) замораживает партию вместе с уже списанными
// входами: после ремонта работа продолжается, входы не пропадают.
//
// Владение: `MachineDefs` хранит заимствованные указатели на дефы (ими владеет
// data/Registry и они живут до перезагрузки набора дефов); MachineSystem не
// освобождает их и не копирует. Порядок обхода станков = порядок add_machine,
// поэтому прогон детерминирован.
//
// Ограничения v1 (сознательно, не заглушки):
//   * реагенты-жидкости/газы (`DefKind::Fluid/Gas`) не моделируются — это
//     зона industry/fluids; такие входы/продукты пропускаются;
//   * флаги `ReagentSelector::contains/unrotten/has_edge/preserve` и
//     `ProductDef::to_container` не влияют на сопоставление: у `ItemStack`
//     в контракте нет содержимого/свежести. Селекторы по `tag` работают через
//     `TagQuery::has_tag` (без него тег-селектор не совпадает ни с чем);
//   * остаток прогресса после завершения партии не переносится на следующую.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "contracts/industry.hpp"

namespace nd {
namespace machines {

// --- Константы модели ------------------------------------------------------

inline constexpr float kTickSeconds = 1.0f / 20.0f; // 20 Гц — базовая частота
inline constexpr std::uint8_t kMaxQuality = 4;      // ItemStack::quality 0..4
inline constexpr std::uint8_t kMaxStackCount = 255; // верхняя граница ItemStack::count

// 0 стеков лимита = без лимита (Machine::output — обычный вектор).
inline constexpr std::uint32_t kUnlimitedStacks = 0;
// «Сеть не ограничивает»: станок без энергоучёта работает как лента.
inline constexpr float kUnlimitedPowerW = 1.0e30f;
// Допуск сравнения мощностей: ватты приходят как float из 4 Гц-шага энергии.
inline constexpr float kPowerEpsilonW = 1.0e-3f;
// Допуск завершения партии: progress копится сложением dt/work_seconds.
inline constexpr float kProgressEpsilon = 1.0e-4f;

// Значения Machine::state из контракта (industry.hpp).
inline constexpr std::uint8_t kStateIdle = 0;
inline constexpr std::uint8_t kStateWorking = 1;
inline constexpr std::uint8_t kStateBlocked = 2;
inline constexpr std::uint8_t kStateBroken = 3;

inline constexpr std::uint8_t kDefaultHaulPriority = 3; // HaulRequest::priority 1..5
inline constexpr std::uint8_t kMinOrderPriority = 1;    // 1 — самый высокий
inline constexpr std::uint8_t kMaxOrderPriority = 5;    // 5 — самый низкий
inline constexpr std::uint8_t kDefaultOrderPriority = kDefaultHaulPriority;
inline constexpr std::size_t kNoOrder = static_cast<std::size_t>(-1);

// Износ станка: 0 = новый, kMaxWear = ресурс исчерпан и станок ломается.
inline constexpr float kMaxWear = 1.0f;
// ~30 минут непрерывной работы до полного износа. Низкий темп специально:
// станок не должен разваливаться за несколько партий, а ремонт — быть рутиной.
inline constexpr float kDefaultWearPerSecond = 1.0f / 1800.0f;

// --- Обслуживание (M43-MACHINES-02) ---------------------------------------
// `maintain(entity, skill01)` снимает `skill01 * kMaintenanceWearReduction`
// износа: при полном навыке — половину ресурса, износ не уходит ниже нуля.
inline constexpr float kMaintenanceWearReduction = 0.5f;
// Бонус к качеству на время после обслуживания: +1 к бонусу станка на
// `maintenance_bonus_crafts(skill01)` следующих (ещё не начатых) партий; при
// полном навыке это kMaintenanceBonusCrafts (3), при почти нулевом — 1.
// Не складывается: повторное обслуживание продлевает окно (берётся максимум
// будущих зарядов), а не повышает бонус.
inline constexpr std::uint8_t kMaintenanceQualityBonus = 1;
inline constexpr std::uint32_t kMaintenanceBonusCrafts = 3; // при skill01 == 1
// Порог «пора на обслуживание» для UI и `maintenance_due`: половина ресурса.
inline constexpr float kMaintenanceDueWear = 0.5f;

// --- Дефы ------------------------------------------------------------------

// Предикат «у предмета есть тег». Регистр тегов живёт в data, поэтому machines
// не знает про Registry: система получает функцию и контекст (как belts).
struct TagQuery {
  void* context = nullptr;
  bool (*has_tag)(void* context, DefId item, TagId tag) = nullptr;

  [[nodiscard]] bool matches(DefId item, TagId tag) const noexcept {
    return has_tag != nullptr && has_tag(context, item, tag);
  }
};

// Доступ к дефам рецептов/станков. Указатели заимствованные: владелец —
// регистр дефов, время жизни — до перезагрузки набора.
struct MachineDefs {
  void* context = nullptr;
  const RecipeDef* (*recipe)(void* context, DefId id) = nullptr;
  const MachineDef* (*machine)(void* context, DefId id) = nullptr;
  TagQuery tags{};

  [[nodiscard]] const RecipeDef* find_recipe(DefId id) const noexcept {
    return id != kInvalidDef && recipe != nullptr ? recipe(context, id) : nullptr;
  }

  [[nodiscard]] const MachineDef* find_machine(DefId id) const noexcept {
    return id != kInvalidDef && machine != nullptr ? machine(context, id) : nullptr;
  }
};

// --- Заказы ----------------------------------------------------------------

// Once   — одна партия, затем заказ снимается (count не используется);
// Repeat — заказ не снимается: партия за партией, пока его не отменят;
// Until  — повторять, пока на выходе (включая staging) не станет >= count
//          единиц основного продукта рецепта, затем заказ снимается.
enum class OrderMode : std::uint8_t {
  Once = 0,
  Repeat = 1,
  Until = 2,
};

struct MachineOrder {
  DefId recipe = kInvalidDef;
  OrderMode mode = OrderMode::Once;
  std::uint32_t count = 1;                       // Until: целевое количество продукта
  std::uint8_t priority = kDefaultOrderPriority; // 1 (высокий) .. 5 (низкий)
};

// Одно списание из Machine::input внутри транзакции (для отката).
struct InputTake {
  std::uint32_t index = 0;
  std::uint8_t count = 0;
};

// --- Чистые функции модели -------------------------------------------------

// Селектор совпадает со стеком: kind == Item, def/material (0 = любой) и тег
// (через TagQuery; без него тег-селектор не совпадает).
bool selector_matches(const ReagentSelector& selector, const ItemStack& stack,
                      const TagQuery& tags) noexcept;

// Совместимость станка и рецепта по тегам. Пустой `recipe_tags` у станка или
// пустой `machine_tags` у рецепта = «любой», иначе нужно общее значение.
bool recipe_allowed(const MachineDef& machine, const RecipeDef& recipe) noexcept;

// Проверка входов без изменения буфера. Возвращает true, если всех входов
// достаточно. `scratch` — переиспользуемый буфер (переразмечается под размер
// входа). Если `missing != nullptr`, он очищается и заполняется заявками на
// нехватку (по одной на селектор, `HaulRequest::item` = 0 для тег-селектора).
// Job не создаётся: это делает sim.
bool inspect_inputs(const std::vector<ItemStack>& input, const RecipeDef& recipe,
                    const TagQuery& tags, std::vector<std::uint16_t>& scratch, EntityId machine,
                    Vec3i target, std::uint8_t priority,
                    std::vector<HaulRequest>* missing = nullptr) noexcept;

// Снять входы рецепта из `input` одной транзакцией: при нехватке всё
// возвращается как было и функция возвращает false. `log` — переиспользуемый
// журнал списаний для отката. `reagent_materials` (необязательно) получает
// материал каждого входа — для `ProductDef::from_reagent`. Пустые/битые стеки
// вычищаются из `input` при успешном списании.
bool consume_inputs(std::vector<ItemStack>& input, const RecipeDef& recipe, const TagQuery& tags,
                    std::vector<InputTake>& log,
                    std::vector<DefId>* reagent_materials = nullptr) noexcept;

// Контрактная потребность в доставке для рецепта (аллоцирует вектор; для тика
// используйте MachineSystem::collect_demands). Не создаёт Job.
std::vector<HaulRequest> pending_inputs(const Machine& machine, const RecipeDef& recipe,
                                        EntityId entity, Vec3i target,
                                        std::uint8_t priority = kDefaultHaulPriority,
                                        const TagQuery& tags = {});

// Длина окна бонуса качества после обслуживания: `1 + skill01 * 2` партий,
// skill01 клампится в 0..1 (1 партия при почти нулевом навыке, 3 при полном).
// skill01 <= 0 или NaN -> 0 (обслуживание не выполняется).
std::uint32_t maintenance_bonus_crafts(float skill01) noexcept;

// Качество партии 0..4: 0 как база, +1 за каждые 5 уровней навыка выше
// требуемого `RecipeDef::skill_level`, + `machine_bonus` (0..2 от станка и
// инструментов), с насыщением на kMaxQuality.
std::uint8_t craft_quality(std::uint16_t worker_skill_level, const RecipeDef& recipe,
                           std::uint8_t machine_bonus) noexcept;

// Совпадение стеков по «ключу слияния» (def/material/quality/durability/record).
bool same_stack(const ItemStack& a, const ItemStack& b) noexcept;

// Положить до `units` единиц `stack` в `dst`: сначала вливание в существующие
// стеки того же вида, затем новые стеки, пока их число меньше `limit`
// (kUnlimitedStacks = без лимита). Возвращает, сколько единиц размещено.
std::uint32_t place_units(std::vector<ItemStack>& dst, std::uint32_t limit, const ItemStack& stack,
                          std::uint32_t units) noexcept;

// Суммарное количество единиц предмета `item` во всех стеках (kInvalidDef = 0).
std::uint32_t count_units(const std::vector<ItemStack>& stacks, DefId item) noexcept;

// Основной продукт рецепта (первый вход outputs/byproducts с kind == Item и
// ненулевым def) — цель заказа Until. kInvalidDef, если продуктов нет.
DefId primary_product(const RecipeDef& recipe) noexcept;

// --- Система станков -------------------------------------------------------

// Тик 20 Гц по всем зарегистрированным станкам. `Machine` остаётся в
// entt::registry: систему можно подключить к уже существующим сущностям и не
// дублировать состояние, которое читает PowerSystem.
class MachineSystem {
public:
  struct Stats {
    // На последнем тике.
    std::uint32_t machines = 0;
    std::uint32_t idle = 0;
    std::uint32_t working = 0;
    std::uint32_t blocked = 0;
    std::uint32_t broken = 0;
    std::uint32_t missing_components = 0; // сущность потеряла Machine
    std::uint32_t demand_requests = 0;    // заявок в последнем collect_demands
    // Накопительно.
    std::uint64_t crafts = 0;
    std::uint64_t produced_units = 0;
    std::uint64_t byproduct_units = 0;
    std::uint64_t wear_failures = 0; // станков сломано исчерпанием износа
    std::uint64_t maintenances = 0;  // успешных обслуживаний (maintain)
    std::uint64_t ticks = 0;
  };

  explicit MachineSystem(entt::registry& registry, MachineDefs defs = {});

  // Заменить источник дефов (например, после перезагрузки набора).
  void set_defs(MachineDefs defs) noexcept {
    defs_ = defs;
  }
  const MachineDefs& defs() const noexcept {
    return defs_;
  }

  // Регистрирует станок по уже созданной сущности с компонентом Machine.
  // false — нет сущности, нет компонента или станок уже зарегистрирован.
  bool add_machine(EntityId entity, Vec3i pos = {});
  // Снимает станок с учёта. false — станка нет или staging не разгружается в
  // output (так предметы не теряются: сначала освободите output).
  bool remove_machine(EntityId entity);

  bool has_machine(EntityId entity) const noexcept;
  std::size_t machine_count() const noexcept {
    return runtimes_.size();
  }
  EntityId entity_at(std::size_t index) const noexcept;

  Machine* machine(EntityId entity) noexcept;
  const Machine* machine(EntityId entity) const noexcept;

  // --- настройки рантайма ------------------------------------------------
  // Навык работника 0..20 (влияет на качество со следующей партии).
  bool set_worker_skill(EntityId entity, std::uint16_t level);
  // Бонус станка/инструментов 0..2 к качеству.
  bool set_quality_bonus(EntityId entity, std::uint8_t bonus);
  // Сколько ватт даёт энергосеть этому станку (4 Гц-шаг зоны power).
  // Меньше RecipeDef::power_w = brownout.
  bool set_power_available(EntityId entity, float watts);
  // Лимит стеков в Machine::output (0 = без лимита). Лишнее ждёт в staging.
  bool set_output_limit(EntityId entity, std::uint32_t stacks);
  // Поломка/ремонт: broken станок не работает и не потребляет мощность.
  // Ремонт (`false`) обнуляет износ — иначе станок с wear >= 1 сломался бы
  // снова на следующем тике.
  bool set_broken(EntityId entity, bool broken);
  // Скорость износа, единиц ресурса в секунду работы (>= 0).
  bool set_wear_per_second(EntityId entity, float wear_per_second);
  // Текущий износ 0..kMaxWear; для незарегистрированного станка — 0.
  float wear(EntityId entity) const noexcept;
  // Прямая установка износа (save/load, тесты, диагностика): клампится в
  // 0..kMaxWear. Значение kMaxWear не ломает станок само по себе — это
  // произойдёт на ближайшем рабочем тике.
  bool set_wear(EntityId entity, float wear);

  // --- обслуживание (M43-MACHINES-02) ------------------------------------
  // Плановое обслуживание: снимает `skill01 * kMaintenanceWearReduction` износа
  // (skill01 клампится в 0..1) и продлевает временный бонус к качеству до
  // `maintenance_bonus_crafts(skill01)` ещё не начатых партий (1..3). Прогресс,
  // очередь заказов и идущая партия не меняются: бонус получают только партии,
  // начатые после вызова (как и навык работника). Если в середине уже идёт
  // бонусная партия, её заряд сохраняется: окно даёт skill-зарядов будущих
  // партий плюс текущую идущую. Повторное обслуживание окно не сокращает.
  // false — станка нет, `skill01 <= 0`/NaN, или станок сломан: broken требует
  // ремонта (`set_broken(entity, false)`), обслуживанием он не оживает.
  // Станок с wear == kMaxWear, но ещё не broken, обслужить можно (он не успел
  // сломаться) — износ снизится, как у любого не сломанного.
  bool maintain(EntityId entity, float skill01);
  // Сколько зарядов бонуса качества осталось, включая идущую партию, если она
  // была начата с бонусом (заряд списывается на её завершении); 0 — бонуса
  // нет.
  std::uint32_t maintenance_crafts_left(EntityId entity) const noexcept;
  // Пора ли станку на обслуживание: wear >= kMaintenanceDueWear и он не сломан
  // (сломанному нужен ремонт, а не обслуживание).
  bool maintenance_due(EntityId entity) const noexcept;

  // --- очередь заказов ---------------------------------------------------
  // false — станка/рецепта нет, рецепт несовместим с тегами станка или
  // очередь заполнена (`MachineDef::queue`).
  bool enqueue(EntityId entity, MachineOrder order);
  std::size_t order_count(EntityId entity) const noexcept;
  const MachineOrder* order_at(EntityId entity, std::size_t index) const noexcept;
  // Снять заказ. false — индекса нет или это уже начатая партия (её входы
  // списаны; отмена потеряла бы предметы).
  bool cancel_order(EntityId entity, std::size_t index);

  // Продукция, ждущая места в Machine::output (UI, тесты и проверка «ничего не
  // потеряно»). Для незарегистрированного станка — пустой вектор.
  const std::vector<ItemStack>& staging(EntityId entity) const noexcept;

  // --- доставка (гибридная логистика) ------------------------------------
  // Заявки на входы для всех станков, у которых выбран заказ и не хватает
  // реагентов. Список переиспользуется; Job создаёт sim.
  void collect_demands(std::vector<HaulRequest>& out);

  // --- тик ---------------------------------------------------------------
  // `dt_seconds == 0` допустим: пересчёт состояний/выбор рецепта без прогресса.
  void tick(float dt_seconds = kTickSeconds);

  const Stats& stats() const noexcept {
    return stats_;
  }

private:
  struct Runtime {
    EntityId entity = kNoEntity;
    Vec3i pos{};
    const MachineDef* def = nullptr;   // заимствованный деф станка
    const RecipeDef* recipe = nullptr; // выбранный рецепт текущей/следующей партии
    std::size_t active_order = kNoOrder;
    std::uint16_t worker_skill = 0;
    std::uint8_t quality_bonus = 0;
    std::uint8_t craft_quality = 0;
    float power_available_w = kUnlimitedPowerW;
    std::uint32_t output_limit = kUnlimitedStacks;
    float wear = 0.0f;                             // 0..kMaxWear
    float wear_per_second = kDefaultWearPerSecond; // темп износа
    bool broken = false;
    // Остаток партий с бонусом качества после обслуживания и признак того, что
    // текущая партия начата уже с этим бонусом (тогда он списывается на её
    // завершении).
    std::uint32_t maintenance_crafts = 0;
    bool craft_maintenance = false;
    bool crafting = false; // входы списаны, партия идёт
    std::uint32_t crafts = 0;
    std::vector<MachineOrder> orders;
    std::vector<ItemStack> staging;       // продукты, ждущие места в output
    std::vector<DefId> reagent_materials; // материалы входов текущей партии
  };

  Runtime* find(EntityId entity) noexcept;
  const Runtime* find(EntityId entity) const noexcept;
  std::vector<Runtime>::iterator find_it(EntityId entity) noexcept;

  const RecipeDef* select_recipe(Runtime& rt) noexcept;
  // Рецепт ближайшего подходящего заказа без изменения состояния партии.
  const RecipeDef* order_recipe(Runtime& rt, std::size_t& index) noexcept;
  void step_machine(Runtime& rt, Machine& machine, float dt_seconds);
  void complete_craft(Runtime& rt, Machine& machine, const RecipeDef& recipe);
  // Возвращает, сколько единиц продукта реально выпало (0 — вероятность не
  // сработала или продукт не предметный).
  std::uint32_t produce(Runtime& rt, Machine& machine, const ProductDef& product);
  bool flush_staging(Runtime& rt, Machine& machine) noexcept;
  void advance_order(Runtime& rt, const Machine& machine, const RecipeDef& recipe);
  std::uint32_t next_percent() noexcept;

  entt::registry* registry_ = nullptr;
  MachineDefs defs_{};
  std::vector<Runtime> runtimes_;
  // Индекс entity -> позиция в runtimes_ (O(1) для UI-запросов maintain/
  // maintenance_due/wear по всем станкам, без линейного find на каждый).
  std::unordered_map<std::uint32_t, std::size_t> index_;
  // Буферы, переиспользуемые между тиками (без аллокаций в горячем пути).
  std::vector<std::uint16_t> inspect_scratch_;
  std::vector<InputTake> take_log_;
  std::vector<HaulRequest> demand_scratch_;
  Stats stats_{};
  std::uint64_t rng_state_ = 0x9E3779B97F4A7C15ull;
};

} // namespace machines
} // namespace nd
