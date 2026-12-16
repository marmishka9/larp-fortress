// tests/industry/machines/test_machines.cpp — тесты задач M6-MACHINES-01/02.
//
// Зона: tests/industry/machines/** (AGENTS.md §2).
//
// Покрытие (docs/SPEC.md §10.2):
//   * рецепт steel: входы списываются на старте партии, прогресс идёт по
//     work_seconds, на выходе ровно один продукт, без входа — blocked;
//   * power_draw_w/heat_w во время работы, brownout (мощности меньше
//     RecipeDef::power_w) переводит станок в blocked и замораживает прогресс,
//     после восстановления питания работа продолжается;
//   * очередь: Once/Repeat/Until, приоритеты, лимит очереди из
//     MachineDef::queue, отмена;
//   * побочные продукты (byproducts) и вероятностный продукт (probability_pct);
//   * качество: 0..4 из навыка, требования рецепта и бонуса станка;
//   * выбор рецепта по тегам recipe_tags/machine_tags;
//   * лимит Machine::output: продукция ждёт в staging, ничего не теряется;
//   * поломка и износ: wear растёт на рабочих тиках, ломает станок и
//     замораживает партию; ремонт обнуляет износ;
//   * обслуживание (M43-MACHINES-02): maintain снимает износ по навыку (с
//     клампом), не чинит сломанный станок, даёт временный бонус качества на
//     следующие партии и не трогает прогресс/очередь; 1000 вызовов < 5 мс;
//   * 1000 станков × 100 тиков: p95 тика < 2 мс Debug (M6-MACHINES-02);
//   * 500 партий с непрерывной доставкой и вывозом: ни потерь, ни дублей.
//
// Бюджеты — docs/PERFORMANCE.md §2 (предметы, ленты, станки: 5 мс).

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

#include "machines.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace machines = nd::machines;

namespace {

// --- Идентификаторы тестовых дефов ----------------------------------------
// У рецептов и станков разные пространства DefId, поэтому нумерация своя.

constexpr nd::DefId kRecipeSteel = 1;           // 2 железо -> 1 сталь, 2 с
constexpr nd::DefId kRecipeAlloy = 2;           // 1 железо -> 1 сталь + 1 шлак, 1 с
constexpr nd::DefId kRecipeBread = 3;           // 1 зерно -> 1 хлеб, для другой машины
constexpr nd::DefId kRecipeNoByproduct = 4;     // шлак с вероятностью 0 %
constexpr nd::DefId kRecipeAlwaysByproduct = 5; // шлак с вероятностью 100 %
constexpr nd::DefId kMachineSmelter = 1;
constexpr nd::DefId kMachineOven = 2;

constexpr nd::DefId kIron = 10;
constexpr nd::DefId kSteel = 11;
constexpr nd::DefId kSlag = 12;
constexpr nd::DefId kGrain = 13;
constexpr nd::DefId kBread = 14;

constexpr nd::TagId kTagSmelter = 7;
constexpr nd::TagId kTagOven = 9;

nd::Vec3i tile(int x, int y, int z = 0) {
  return nd::Vec3i{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                   static_cast<std::int16_t>(z)};
}

nd::ItemStack stack(nd::DefId def, std::uint8_t count = 1, nd::DefId material = 1) {
  nd::ItemStack result;
  result.def = def;
  result.material = material;
  result.count = count;
  return result;
}

nd::ReagentSelector reagent(nd::DefId def, std::uint16_t count) {
  nd::ReagentSelector selector;
  selector.kind = nd::DefKind::Item;
  selector.def = def;
  selector.count = count;
  return selector;
}

nd::ProductDef product(nd::DefId def, std::uint16_t count = 1, std::uint8_t probability_pct = 100) {
  nd::ProductDef result;
  result.kind = nd::DefKind::Item;
  result.def = def;
  result.count = count;
  result.probability_pct = probability_pct;
  return result;
}

// Заказ станка. Отдельная функция — чтобы не писать список инициализации с
// запятыми внутри макросов REQUIRE (mini-раннер их не переживает).
machines::MachineOrder order(nd::DefId recipe, machines::OrderMode mode = machines::OrderMode::Once,
                             std::uint32_t count = 1,
                             std::uint8_t priority = machines::kDefaultOrderPriority) {
  machines::MachineOrder result;
  result.recipe = recipe;
  result.mode = mode;
  result.count = count;
  result.priority = priority;
  return result;
}

nd::RecipeDef steel_recipe() {
  nd::RecipeDef recipe;
  recipe.id = kRecipeSteel;
  recipe.key = "recipe:smelt_steel";
  recipe.inputs.push_back(reagent(kIron, 2));
  recipe.outputs.push_back(product(kSteel, 1));
  recipe.work_seconds = 2.0f;
  recipe.power_w = 120.0f;
  recipe.heat_w = 400.0f;
  recipe.skill_level = 0;
  recipe.machine_tags = {kTagSmelter};
  return recipe;
}

nd::RecipeDef alloy_recipe() {
  nd::RecipeDef recipe;
  recipe.id = kRecipeAlloy;
  recipe.key = "recipe:smelt_alloy";
  recipe.inputs.push_back(reagent(kIron, 1));
  recipe.outputs.push_back(product(kSteel, 1));
  recipe.byproducts.push_back(product(kSlag, 1));
  recipe.work_seconds = 1.0f;
  recipe.power_w = 0.0f;
  recipe.heat_w = 25.0f;
  recipe.machine_tags = {kTagSmelter};
  return recipe;
}

nd::RecipeDef bread_recipe() {
  nd::RecipeDef recipe;
  recipe.id = kRecipeBread;
  recipe.key = "recipe:bake_bread";
  recipe.inputs.push_back(reagent(kGrain, 1));
  recipe.outputs.push_back(product(kBread, 1));
  recipe.work_seconds = 1.0f;
  recipe.machine_tags = {kTagOven};
  return recipe;
}

nd::MachineDef smelter_def() {
  nd::MachineDef machine;
  machine.id = kMachineSmelter;
  machine.key = "machine:smelter";
  machine.power_demand_w = 120.0f;
  machine.heat_w = 50.0f;
  machine.queue = 2;
  machine.recipe_tags = {kTagSmelter};
  return machine;
}

nd::MachineDef oven_def() {
  nd::MachineDef machine;
  machine.id = kMachineOven;
  machine.key = "machine:oven";
  machine.power_demand_w = 0.0f;
  machine.heat_w = 0.0f;
  machine.queue = 0; // без лимита
  machine.recipe_tags = {kTagOven};
  return machine;
}

// Таблица дефов для теста: машины и рецепты по DefId.
struct DefTable {
  std::vector<nd::RecipeDef> recipes;
  std::vector<nd::MachineDef> machines;

  const nd::RecipeDef* recipe(nd::DefId id) const {
    for (const nd::RecipeDef& def : recipes) {
      if (def.id == id) {
        return &def;
      }
    }
    return nullptr;
  }

  const nd::MachineDef* machine(nd::DefId id) const {
    for (const nd::MachineDef& def : machines) {
      if (def.id == id) {
        return &def;
      }
    }
    return nullptr;
  }
};

const nd::RecipeDef* lookup_recipe(void* context, nd::DefId id) {
  return static_cast<const DefTable*>(context)->recipe(id);
}

const nd::MachineDef* lookup_machine(void* context, nd::DefId id) {
  return static_cast<const DefTable*>(context)->machine(id);
}

// Таблица тегов для TagQuery: пары (item, tag).
struct TagTable {
  std::vector<std::pair<nd::DefId, nd::TagId>> pairs;
};

bool lookup_tag(void* context, nd::DefId item, nd::TagId tag) {
  const TagTable& table = *static_cast<const TagTable*>(context);
  for (const auto& pair : table.pairs) {
    if (pair.first == item && pair.second == tag) {
      return true;
    }
  }
  return false;
}

class Fixture {
public:
  Fixture() {
    defs.recipes.push_back(steel_recipe());
    defs.recipes.push_back(alloy_recipe());
    defs.recipes.push_back(bread_recipe());
    nd::RecipeDef no_byproduct = alloy_recipe();
    no_byproduct.id = kRecipeNoByproduct;
    no_byproduct.byproducts[0].probability_pct = 0;
    defs.recipes.push_back(no_byproduct);
    nd::RecipeDef always_byproduct = alloy_recipe();
    always_byproduct.id = kRecipeAlwaysByproduct;
    always_byproduct.byproducts[0].probability_pct = 100;
    defs.recipes.push_back(always_byproduct);
    defs.machines.push_back(smelter_def());
    defs.machines.push_back(oven_def());

    machines::MachineDefs provider;
    provider.context = &defs;
    provider.recipe = &lookup_recipe;
    provider.machine = &lookup_machine;
    system = std::make_unique<machines::MachineSystem>(registry, provider);
  }

  // Создаёт сущность с компонентом Machine и регистрирует её в системе.
  nd::EntityId make_machine(nd::DefId def, nd::Vec3i pos = {}) {
    const nd::EntityId entity = registry.create();
    nd::Machine machine;
    machine.def = def;
    registry.emplace<nd::Machine>(entity, machine);
    const bool added = system->add_machine(entity, pos);
    REQUIRE(added);
    return entity;
  }

  nd::Machine& component(nd::EntityId entity) {
    return registry.get<nd::Machine>(entity);
  }

  void run(int ticks) {
    for (int i = 0; i < ticks; ++i) {
      system->tick();
    }
  }

  DefTable defs;
  entt::registry registry;
  std::unique_ptr<machines::MachineSystem> system;
};

using Clock = std::chrono::steady_clock;

double millis(Clock::duration duration) {
  return std::chrono::duration<double, std::milli>(duration).count();
}

} // namespace

// --- Рецепт: входы, прогресс, выход ---------------------------------------

TEST_CASE("industry_machines: steel recipe consumes inputs and produces output",
          "[industry_machines]") {
  Fixture f;
  const nd::EntityId entity = f.make_machine(kMachineSmelter, tile(3, 4));
  REQUIRE(f.system->enqueue(entity, order(kRecipeSteel)));
  nd::Machine& machine = f.component(entity);
  REQUIRE(machine.input.empty());

  // Нет входа — станок blocked и ничего не потребляет.
  f.system->tick();
  REQUIRE(machine.state == machines::kStateBlocked);
  REQUIRE(machine.progress == 0.0f);
  REQUIRE(machine.power_draw_w == 0.0f);
  REQUIRE(machine.heat_w == 0.0f);

  // Доставка (как sim/work): предметы попадают в Machine::input.
  machine.input.push_back(stack(kIron, 2));

  f.run(20); // 1 с из 2 с
  REQUIRE(machine.state == machines::kStateWorking);
  REQUIRE(machine.recipe == kRecipeSteel);
  REQUIRE(machine.progress > 0.4f);
  REQUIRE(machine.progress < 0.6f);
  REQUIRE(machine.power_draw_w == 120.0f);
  REQUIRE(machine.heat_w == 450.0f); // MachineDef::heat_w + RecipeDef::heat_w
  REQUIRE(machine.input.empty());    // входы списаны на старте партии
  REQUIRE(machine.output.empty());   // продукта ещё нет
  REQUIRE(f.system->stats().crafts == 0u);

  f.run(20); // партия завершена
  REQUIRE(f.system->stats().crafts == 1u);
  REQUIRE(machine.output.size() == 1u);
  REQUIRE(machine.output[0].def == kSteel);
  REQUIRE(machine.output[0].count == 1u);
  REQUIRE(machine.output[0].quality == 0u);
  REQUIRE(machine.progress == 0.0f);

  // Заказ Once снят: следующий тик — idle, рецепт сброшен.
  f.system->tick();
  REQUIRE(machine.state == machines::kStateIdle);
  REQUIRE(machine.recipe == 0u);
  REQUIRE(f.system->order_count(entity) == 0u);
  REQUIRE(machine.power_draw_w == 0.0f);
  REQUIRE(machine.heat_w == 0.0f);
}

TEST_CASE("industry_machines: missing input blocks the machine and raises a haul request",
          "[industry_machines]") {
  Fixture f;
  const nd::EntityId entity = f.make_machine(kMachineSmelter, tile(1, 2));
  REQUIRE(f.system->enqueue(entity, order(kRecipeSteel)));
  nd::Machine& machine = f.component(entity);

  f.system->tick();
  REQUIRE(machine.state == machines::kStateBlocked);

  std::vector<nd::HaulRequest> demands;
  f.system->collect_demands(demands);
  REQUIRE(demands.size() == 1u);
  REQUIRE(demands[0].item == kIron);
  REQUIRE(demands[0].count == 2u);
  REQUIRE(demands[0].machine == entity);
  REQUIRE(demands[0].target.x == 1);
  REQUIRE(demands[0].target.y == 2);
  REQUIRE(demands[0].priority == 3u);
  REQUIRE(f.system->stats().demand_requests == 1u);

  // Свободная функция (контрактная семантика Machine::pending_inputs) даёт то
  // же самое и не создаёт Job.
  const std::vector<nd::HaulRequest> via_free =
      machines::pending_inputs(machine, *f.defs.recipe(kRecipeSteel), entity, tile(1, 2));
  REQUIRE(via_free.size() == 1u);
  REQUIRE(via_free[0].item == kIron);
  REQUIRE(via_free[0].count == 2u);
  REQUIRE(via_free[0].machine == entity);

  // Одной единицы мало, двух — достаточно.
  machine.input.push_back(stack(kIron, 1));
  f.system->tick();
  REQUIRE(machine.state == machines::kStateBlocked);
  REQUIRE(machine.input.size() == 1u);

  machine.input.push_back(stack(kIron, 1));
  f.system->tick();
  REQUIRE(machine.state == machines::kStateWorking);
  f.system->collect_demands(demands);
  REQUIRE(demands.empty());
}

// --- Энергия, тепло, brownout ---------------------------------------------

TEST_CASE("industry_machines: brownout blocks and freezes progress", "[industry_machines]") {
  Fixture f;
  const nd::EntityId entity = f.make_machine(kMachineSmelter);
  REQUIRE(f.system->enqueue(entity, order(kRecipeSteel)));
  nd::Machine& machine = f.component(entity);
  machine.input.push_back(stack(kIron, 2));

  f.run(10); // 0.25 партии
  REQUIRE(machine.state == machines::kStateWorking);
  REQUIRE(machine.power_draw_w == 120.0f);
  REQUIRE(machine.heat_w == 450.0f);
  const float frozen = machine.progress;
  REQUIRE(frozen > 0.2f);
  REQUIRE(frozen < 0.3f);

  // 100 Вт < 120 Вт: brownout, партия замирает.
  REQUIRE(f.system->set_power_available(entity, 100.0f));
  f.system->tick();
  REQUIRE(machine.state == machines::kStateBlocked);
  REQUIRE(machine.power_draw_w == 0.0f);
  REQUIRE(machine.heat_w == 0.0f);
  REQUIRE(machine.progress == frozen);

  f.run(20);
  REQUIRE(machine.progress == frozen);
  REQUIRE(f.system->stats().crafts == 0u);

  // Ровно требуемая мощность — brownout не наступает.
  REQUIRE(f.system->set_power_available(entity, 120.0f));
  f.system->tick();
  REQUIRE(machine.state == machines::kStateWorking);
  REQUIRE(machine.power_draw_w == 120.0f);
  REQUIRE(machine.progress > frozen);

  // Питание вернулось — партия доходит до конца.
  f.run(40);
  REQUIRE(f.system->stats().crafts == 1u);
  REQUIRE(machine.output.size() == 1u);
}

// --- Очередь, повтор, побочные продукты -----------------------------------

TEST_CASE("industry_machines: queue with repeat orders and byproducts", "[industry_machines]") {
  Fixture f;
  const nd::EntityId entity = f.make_machine(kMachineSmelter);
  REQUIRE(f.system->enqueue(entity, order(kRecipeAlloy, machines::OrderMode::Repeat, 0)));
  nd::Machine& machine = f.component(entity);
  machine.input.push_back(stack(kIron, 10));

  f.run(20); // 1 с = одна партия
  REQUIRE(f.system->stats().crafts == 1u);
  REQUIRE(machines::count_units(machine.output, kSteel) == 1u);
  REQUIRE(machines::count_units(machine.output, kSlag) == 1u);
  REQUIRE(f.system->stats().produced_units == 1u);  // выходы рецепта
  REQUIRE(f.system->stats().byproduct_units == 1u); // побочные продукты

  f.run(20); // вторая партия: Repeat не снимается
  REQUIRE(f.system->stats().crafts == 2u);
  REQUIRE(machines::count_units(machine.output, kSteel) == 2u);
  REQUIRE(machines::count_units(machine.output, kSlag) == 2u);
  REQUIRE(f.system->order_count(entity) == 1u);
  REQUIRE(machine.input.size() == 1u); // осталось 8 железа, пустые стеки вычищены
  REQUIRE(machine.input[0].count == 8u);

  // Лимит очереди из MachineDef::queue == 2.
  REQUIRE(f.system->enqueue(entity, order(kRecipeAlloy)));
  REQUIRE(f.system->order_count(entity) == 2u);
  REQUIRE_FALSE(f.system->enqueue(entity, order(kRecipeAlloy)));

  // Активный заказ идущей партии отменить нельзя, второй — можно.
  f.system->tick();
  REQUIRE_FALSE(f.system->cancel_order(entity, 0));
  REQUIRE(f.system->cancel_order(entity, 1));
  REQUIRE(f.system->order_count(entity) == 1u);
  REQUIRE(f.system->order_at(entity, 1) == nullptr);

  // Партия доходит до конца — после неё Repeat-заказ тоже отменяется.
  f.run(19);
  REQUIRE(f.system->stats().crafts == 3u);
  REQUIRE(f.system->cancel_order(entity, 0));
  REQUIRE(f.system->order_count(entity) == 0u);
  f.system->tick();
  REQUIRE(machine.state == machines::kStateIdle);
}

TEST_CASE("industry_machines: until order repeats up to the requested amount",
          "[industry_machines]") {
  Fixture f;
  const nd::EntityId entity = f.make_machine(kMachineSmelter);
  REQUIRE(f.system->enqueue(entity, order(kRecipeAlloy, machines::OrderMode::Until, 3)));
  nd::Machine& machine = f.component(entity);
  machine.input.push_back(stack(kIron, 10));

  f.run(20);
  REQUIRE(f.system->stats().crafts == 1u);
  REQUIRE(f.system->order_count(entity) == 1u);

  f.run(40); // ещё две партии: 3 стали = цель заказа
  REQUIRE(f.system->stats().crafts == 3u);
  REQUIRE(machines::count_units(machine.output, kSteel) == 3u);
  REQUIRE(f.system->order_count(entity) == 0u);

  f.run(20); // заказа нет — новых партий нет
  REQUIRE(f.system->stats().crafts == 3u);
}

TEST_CASE("industry_machines: order priority selects the next batch", "[industry_machines]") {
  Fixture f;
  const nd::EntityId entity = f.make_machine(kMachineSmelter);
  // Низкий приоритет поставлен первым, высокий — вторым: первой должна пойти
  // сталь (priority 1), затем сплав (priority 5).
  REQUIRE(f.system->enqueue(entity, order(kRecipeAlloy, machines::OrderMode::Repeat, 0, 5)));
  REQUIRE(f.system->enqueue(entity, order(kRecipeSteel, machines::OrderMode::Once, 1, 1)));
  nd::Machine& machine = f.component(entity);
  machine.input.push_back(stack(kIron, 8));

  f.system->tick();
  REQUIRE(machine.state == machines::kStateWorking);
  REQUIRE(machine.recipe == kRecipeSteel); // сталь выбрана раньше сплава

  f.run(40); // 2 с — сталь завершена, Once-заказ снят
  REQUIRE(f.system->stats().crafts == 1u);
  REQUIRE(machines::count_units(machine.output, kSteel) == 1u);
  REQUIRE(f.system->order_count(entity) == 1u);

  f.system->tick();
  REQUIRE(machine.recipe == kRecipeAlloy); // следующий по очереди — низкий приоритет

  // Приоритет заказа уходит в заявку на доставку входа.
  Fixture g;
  const nd::EntityId hungry = g.make_machine(kMachineSmelter);
  REQUIRE(g.system->enqueue(hungry, order(kRecipeSteel, machines::OrderMode::Once, 1, 1)));
  g.system->tick();
  std::vector<nd::HaulRequest> demands;
  g.system->collect_demands(demands);
  REQUIRE(demands.size() == 1u);
  REQUIRE(demands[0].item == kIron);
  REQUIRE(demands[0].priority == 1u);
}

TEST_CASE("industry_machines: wear freezes the batch, breaks the machine and repairs",
          "[industry_machines]") {
  Fixture f;
  const nd::EntityId entity = f.make_machine(kMachineSmelter);
  REQUIRE(f.system->enqueue(entity, order(kRecipeSteel)));
  nd::Machine& machine = f.component(entity);
  machine.input.push_back(stack(kIron, 2));
  REQUIRE(f.system->set_wear_per_second(entity, 0.6f)); // ~1.67 с работы = полный износ
  REQUIRE(f.system->wear(entity) == 0.0f);

  f.run(20); // 1 с работы: половина партии и 0.6 ресурса
  REQUIRE(machine.state == machines::kStateWorking);
  REQUIRE(machine.progress > 0.49f);
  REQUIRE(machine.progress < 0.51f);
  REQUIRE(f.system->wear(entity) > 0.59f);
  REQUIRE(f.system->wear(entity) < 0.61f);
  REQUIRE(f.system->stats().crafts == 0u);

  f.run(20); // износ исчерпан: станок ломается до выдачи продукта
  REQUIRE(machine.state == machines::kStateBroken);
  REQUIRE(f.system->wear(entity) == machines::kMaxWear);
  REQUIRE(f.system->stats().wear_failures == 1u);
  REQUIRE(f.system->stats().crafts == 0u);
  REQUIRE(machine.input.empty()); // входы уже списаны в партию, но не потеряны
  const float frozen = machine.progress;
  REQUIRE(frozen > 0.8f);
  REQUIRE(frozen < 1.0f);

  f.run(20); // broken не работает и не изнашивается дальше
  REQUIRE(machine.progress == frozen);
  REQUIRE(f.system->stats().crafts == 0u);
  REQUIRE(f.system->wear(entity) == machines::kMaxWear);

  REQUIRE(f.system->set_broken(entity, false)); // ремонт обнуляет износ
  REQUIRE(f.system->wear(entity) == 0.0f);
  f.run(10); // партия продолжается с того же прогресса
  REQUIRE(f.system->stats().crafts == 1u);
  REQUIRE(machines::count_units(machine.output, kSteel) == 1u);
  REQUIRE(machine.state != machines::kStateBroken);
}

// --- Обслуживание (M43-MACHINES-02) ---------------------------------------

TEST_CASE("industry_machines: maintenance lowers wear by skill and never below zero",
          "[industry_machines]") {
  Fixture f;
  const nd::EntityId entity = f.make_machine(kMachineSmelter);
  REQUIRE(f.system->set_wear(entity, 0.6f));

  // Половина навыка — половина от kMaintenanceWearReduction и окно 1 + 0.5*2 = 2.
  REQUIRE(f.system->maintain(entity, 0.5f));
  REQUIRE(f.system->wear(entity) > 0.34f);
  REQUIRE(f.system->wear(entity) < 0.36f);
  REQUIRE(f.system->maintenance_crafts_left(entity) == 2u);
  REQUIRE(f.system->maintenance_crafts_left(entity) == machines::maintenance_bonus_crafts(0.5f));

  // Износ не уходит ниже нуля даже при полном навыке и малом износе.
  REQUIRE(f.system->maintain(entity, 1.0f));
  REQUIRE(f.system->wear(entity) == 0.0f);

  // Навык клампится в 1: 2.0 даёт то же, что 1.0 (0.5 износа с 1.0).
  REQUIRE(f.system->set_wear(entity, 1.0f));
  REQUIRE(f.system->maintain(entity, 2.0f));
  REQUIRE(f.system->wear(entity) == machines::kMaintenanceWearReduction);

  // Нулевой/отрицательный/NaN навык — обслуживание не выполняется.
  const float nan = std::numeric_limits<float>::quiet_NaN();
  REQUIRE_FALSE(f.system->maintain(entity, 0.0f));
  REQUIRE_FALSE(f.system->maintain(entity, -0.25f));
  REQUIRE_FALSE(f.system->maintain(entity, nan));
  REQUIRE(f.system->wear(entity) == machines::kMaintenanceWearReduction); // не изменилось
  // 0.75 навыка: снимается 0.375, остаётся 0.125.
  REQUIRE(f.system->maintain(entity, 0.75f));
  REQUIRE(f.system->wear(entity) > 0.12f);
  REQUIRE(f.system->wear(entity) < 0.13f);

  // Незарегистрированный станок и отсутствующий EntityId.
  REQUIRE_FALSE(f.system->maintain(nd::kNoEntity, 1.0f));
  REQUIRE(f.system->maintenance_crafts_left(nd::kNoEntity) == 0u);
  REQUIRE(f.system->stats().maintenances == 4u);
}

TEST_CASE("industry_machines: maintenance due tracks the wear threshold", "[industry_machines]") {
  Fixture f;
  const nd::EntityId entity = f.make_machine(kMachineSmelter);
  REQUIRE_FALSE(f.system->maintenance_due(entity)); // новый станок

  REQUIRE(f.system->set_wear(entity, machines::kMaintenanceDueWear - 0.01f));
  REQUIRE_FALSE(f.system->maintenance_due(entity));

  REQUIRE(f.system->set_wear(entity, machines::kMaintenanceDueWear));
  REQUIRE(f.system->maintenance_due(entity));

  // Обслуживание возвращает износ под порог.
  REQUIRE(f.system->maintain(entity, 1.0f));
  REQUIRE_FALSE(f.system->maintenance_due(entity));
}

TEST_CASE("industry_machines: maintenance gives a temporary quality bonus without touching orders",
          "[industry_machines]") {
  Fixture f;
  const nd::EntityId entity = f.make_machine(kMachineSmelter);
  REQUIRE(f.system->enqueue(entity, order(kRecipeAlloy, machines::OrderMode::Repeat, 0)));
  nd::Machine& machine = f.component(entity);
  machine.input.push_back(stack(kIron, 10));
  REQUIRE(f.system->set_wear(entity, 0.8f));

  f.run(10); // первая партия уже идёт: 0.5 прогресса
  REQUIRE(machine.state == machines::kStateWorking);
  const float progress_before = machine.progress;
  REQUIRE(progress_before > 0.49f);
  REQUIRE(progress_before < 0.51f);

  // Обслуживание в середине партии: прогресс и очередь не меняются, партия не
  // сбрасывается.
  REQUIRE(f.system->maintain(entity, 1.0f));
  REQUIRE(machine.progress == progress_before);
  REQUIRE(machine.state == machines::kStateWorking);
  REQUIRE(f.system->order_count(entity) == 1u);
  REQUIRE(machine.recipe == kRecipeAlloy);
  REQUIRE(f.system->maintenance_crafts_left(entity) == machines::kMaintenanceBonusCrafts);

  // Партия, начатая до обслуживания, доходит без бонуса (качество 0) и не
  // тратит окно.
  f.run(10);
  REQUIRE(f.system->stats().crafts == 1u);
  REQUIRE(machine.output.size() == 2u); // сталь + шлак
  for (const nd::ItemStack& out : machine.output) {
    REQUIRE(out.quality == 0u);
  }
  REQUIRE(f.system->maintenance_crafts_left(entity) == machines::kMaintenanceBonusCrafts);
  machine.output.clear();

  // Следующие kMaintenanceBonusCrafts партий получают +1 к качеству.
  for (std::uint32_t craft = 0; craft < machines::kMaintenanceBonusCrafts; ++craft) {
    f.run(20);
    REQUIRE(f.system->stats().crafts == 2u + craft);
    REQUIRE(machine.output.size() == 2u);
    for (const nd::ItemStack& out : machine.output) {
      REQUIRE(out.quality == 1u);
    }
    REQUIRE(f.system->maintenance_crafts_left(entity) ==
            machines::kMaintenanceBonusCrafts - 1u - craft);
    machine.output.clear();
  }

  // Окно кончилось — качество снова базовое, Repeat-заказ на месте.
  f.run(20);
  REQUIRE(f.system->stats().crafts == 2u + machines::kMaintenanceBonusCrafts);
  for (const nd::ItemStack& out : machine.output) {
    REQUIRE(out.quality == 0u);
  }
  REQUIRE(f.system->maintenance_crafts_left(entity) == 0u);
  REQUIRE(f.system->order_count(entity) == 1u);

  // Повторное обслуживание не складывается, а продлевает окно.
  REQUIRE(f.system->maintain(entity, 1.0f));
  REQUIRE(f.system->maintenance_crafts_left(entity) == machines::kMaintenanceBonusCrafts);
}

TEST_CASE("industry_machines: maintain_mid_bonus_craft_keeps_three_future", "[industry_machines]") {
  Fixture f;
  const nd::EntityId entity = f.make_machine(kMachineSmelter);
  REQUIRE(f.system->enqueue(entity, order(kRecipeAlloy, machines::OrderMode::Repeat, 0)));
  nd::Machine& machine = f.component(entity);
  machine.input.push_back(stack(kIron, 10));

  // Окно полного навыка — 3 партии.
  REQUIRE(f.system->maintain(entity, 1.0f));
  REQUIRE(f.system->maintenance_crafts_left(entity) == machines::kMaintenanceBonusCrafts);

  // Партия A стартует с бонусом (её заряд спишется только на завершении).
  f.system->tick();
  REQUIRE(machine.state == machines::kStateWorking);
  REQUIRE(f.system->stats().crafts == 0u);
  const float progress_before = machine.progress;
  REQUIRE(progress_before > 0.04f);
  REQUIRE(progress_before < 0.06f);

  // Повторный maintain в середине бонусной партии A: прогресс/очередь не
  // трогаются, окно даёт 3 будущие партии сверх идущей A (всего 4 заряда).
  REQUIRE(f.system->maintain(entity, 1.0f));
  REQUIRE(machine.progress == progress_before);
  REQUIRE(machine.state == machines::kStateWorking);
  REQUIRE(f.system->order_count(entity) == 1u);
  REQUIRE(f.system->maintenance_crafts_left(entity) == machines::kMaintenanceBonusCrafts + 1u);

  // Партия A завершается с бонусом и списывает только свой заряд: остаётся 3
  // будущие бонусные партии, а не 2.
  f.run(19);
  REQUIRE(f.system->stats().crafts == 1u);
  for (const nd::ItemStack& out : machine.output) {
    REQUIRE(out.quality == 1u);
  }
  REQUIRE(f.system->maintenance_crafts_left(entity) == machines::kMaintenanceBonusCrafts);
  machine.output.clear();

  // Три следующие партии получают +1 качества, окно уходит в 0.
  for (std::uint32_t craft = 0; craft < machines::kMaintenanceBonusCrafts; ++craft) {
    f.run(20);
    REQUIRE(f.system->stats().crafts == 2u + craft);
    REQUIRE(machine.output.size() == 2u);
    for (const nd::ItemStack& out : machine.output) {
      REQUIRE(out.quality == 1u);
    }
    REQUIRE(f.system->maintenance_crafts_left(entity) ==
            machines::kMaintenanceBonusCrafts - 1u - craft);
    machine.output.clear();
  }

  // Четвёртая после окна — снова базовая.
  f.run(20);
  REQUIRE(f.system->stats().crafts == 2u + machines::kMaintenanceBonusCrafts);
  for (const nd::ItemStack& out : machine.output) {
    REQUIRE(out.quality == 0u);
  }
  REQUIRE(f.system->maintenance_crafts_left(entity) == 0u);
}

TEST_CASE("industry_machines: maintain_tiny_skill_no_full_bonus", "[industry_machines]") {
  // Окно качества зависит от навыка: 1 + skill01 * 2 партии.
  REQUIRE(machines::maintenance_bonus_crafts(0.0f) == 0u);
  REQUIRE(machines::maintenance_bonus_crafts(-1.0f) == 0u);
  REQUIRE(machines::maintenance_bonus_crafts(std::numeric_limits<float>::quiet_NaN()) == 0u);
  REQUIRE(machines::maintenance_bonus_crafts(1.0e-4f) == 1u);
  REQUIRE(machines::maintenance_bonus_crafts(0.5f) == 2u);
  REQUIRE(machines::maintenance_bonus_crafts(0.75f) == 2u);
  REQUIRE(machines::maintenance_bonus_crafts(1.0f) == machines::kMaintenanceBonusCrafts);
  REQUIRE(machines::maintenance_bonus_crafts(2.0f) == machines::kMaintenanceBonusCrafts);

  Fixture f;
  const nd::EntityId entity = f.make_machine(kMachineSmelter);
  REQUIRE(f.system->enqueue(entity, order(kRecipeAlloy, machines::OrderMode::Repeat, 0)));
  nd::Machine& machine = f.component(entity);
  machine.input.push_back(stack(kIron, 10));
  REQUIRE(f.system->set_wear(entity, 0.8f));

  // Почти нулевой навык: износ почти не снят, окно — 1 партия, а не 3.
  REQUIRE(f.system->maintain(entity, 1.0e-4f));
  REQUIRE(f.system->wear(entity) > 0.79f);
  REQUIRE(f.system->wear(entity) < 0.8f);
  REQUIRE(f.system->maintenance_crafts_left(entity) == 1u);
  REQUIRE(f.system->maintenance_crafts_left(entity) < machines::kMaintenanceBonusCrafts);

  f.run(20);
  REQUIRE(f.system->stats().crafts == 1u);
  for (const nd::ItemStack& out : machine.output) {
    REQUIRE(out.quality == 1u);
  }
  REQUIRE(f.system->maintenance_crafts_left(entity) == 0u);
  machine.output.clear();

  f.run(20);
  REQUIRE(f.system->stats().crafts == 2u);
  for (const nd::ItemStack& out : machine.output) {
    REQUIRE(out.quality == 0u);
  }
  REQUIRE(f.system->maintenance_crafts_left(entity) == 0u);
  machine.output.clear();

  // Повторное обслуживание с меньшим навыком не сокращает уже выданное окно.
  REQUIRE(f.system->maintain(entity, 1.0f));
  REQUIRE(f.system->maintenance_crafts_left(entity) == machines::kMaintenanceBonusCrafts);
  REQUIRE(f.system->maintain(entity, 1.0e-4f));
  REQUIRE(f.system->maintenance_crafts_left(entity) == machines::kMaintenanceBonusCrafts);
}

TEST_CASE("industry_machines: maintenance edge cases at zero and max wear", "[industry_machines]") {
  Fixture f;
  const nd::EntityId fresh = f.make_machine(kMachineOven);
  REQUIRE(f.system->wear(fresh) == 0.0f);
  // wear == 0: обслуживание допустимо, износ остаётся 0, бонус выдаётся.
  REQUIRE(f.system->maintain(fresh, 1.0f));
  REQUIRE(f.system->wear(fresh) == 0.0f);
  REQUIRE(f.system->maintenance_crafts_left(fresh) == machines::kMaintenanceBonusCrafts);

  // wear == kMaxWear, но станок ещё не broken (не было рабочего тика):
  // обслуживание допустимо и снимает износ, как у любого не сломанного.
  const nd::EntityId worn = f.make_machine(kMachineOven);
  REQUIRE(f.system->set_wear(worn, machines::kMaxWear));
  REQUIRE(f.system->maintenance_due(worn)); // wear >= порога, станок не broken
  REQUIRE(f.system->maintain(worn, 1.0f));
  REQUIRE(f.system->wear(worn) == machines::kMaintenanceWearReduction);
  REQUIRE(f.system->maintain(worn, 0.5f));
  REQUIRE(f.system->wear(worn) > 0.24f);
  REQUIRE(f.system->wear(worn) < 0.26f);
}

TEST_CASE("industry_machines: broken machine must be repaired, not maintained",
          "[industry_machines]") {
  Fixture f;
  const nd::EntityId entity = f.make_machine(kMachineSmelter);
  REQUIRE(f.system->enqueue(entity, order(kRecipeAlloy, machines::OrderMode::Repeat, 0)));
  nd::Machine& machine = f.component(entity);
  machine.input.push_back(stack(kIron, 5));
  REQUIRE(f.system->set_wear(entity, machines::kMaxWear));
  f.system->tick();
  REQUIRE(machine.state == machines::kStateBroken);

  // Обслуживание сломанный станок не оживляет: нужен ремонт.
  REQUIRE_FALSE(f.system->maintain(entity, 1.0f));
  REQUIRE(f.system->wear(entity) == machines::kMaxWear);
  REQUIRE(f.system->maintenance_crafts_left(entity) == 0u);
  REQUIRE_FALSE(f.system->maintenance_due(entity));

  // Ремонт обнуляет износ; после него обслуживание снова доступно.
  REQUIRE(f.system->set_broken(entity, false));
  REQUIRE(f.system->wear(entity) == 0.0f);
  REQUIRE(f.system->maintain(entity, 1.0f));
  REQUIRE(f.system->maintenance_crafts_left(entity) == machines::kMaintenanceBonusCrafts);

  // Партия, начатая до поломки, доходит без бонуса (качество уже посчитано).
  f.run(20);
  REQUIRE(f.system->stats().crafts == 1u);
  REQUIRE(machine.output.size() == 2u);
  for (const nd::ItemStack& out : machine.output) {
    REQUIRE(out.quality == 0u);
  }
  machine.output.clear();

  // Следующая партия начинается уже с бонусом обслуживания.
  f.run(20);
  REQUIRE(f.system->stats().crafts == 2u);
  REQUIRE(machine.output.size() == 2u);
  for (const nd::ItemStack& out : machine.output) {
    REQUIRE(out.quality == 1u);
  }
}

TEST_CASE("industry_machines: 1000 machines are maintained inside the budget",
          "[industry_machines]") {
  constexpr int kMachines = 1000;
  constexpr int kPasses = 5;

  Fixture f;
  std::vector<nd::EntityId> entities;
  entities.reserve(kMachines);
  for (int i = 0; i < kMachines; ++i) {
    const nd::EntityId entity = f.make_machine(kMachineSmelter, tile(i % 40, i / 40));
    REQUIRE(f.system->set_wear(entity, 0.9f));
    entities.push_back(entity);
  }

  std::vector<double> passes;
  passes.reserve(kPasses);
  for (int pass = 0; pass < kPasses; ++pass) {
    bool all_maintained = true;
    const Clock::time_point start = Clock::now();
    for (const nd::EntityId entity : entities) {
      all_maintained = f.system->maintain(entity, 1.0f) && all_maintained;
    }
    passes.push_back(millis(Clock::now() - start));
    REQUIRE(all_maintained);
  }

  std::sort(passes.begin(), passes.end());
  // Медиана, а не «лучший из проходов»: устойчивее к шуму загруженного CI.
  const double median_ms = passes[passes.size() / 2];
  std::printf("industry_machines: %d maintenance calls, median = %.3f ms\n", kMachines, median_ms);

  // M43-MACHINES-02: обслуживание 1000 станков укладывается в 5 мс Release
  // (в Debug запас 10 мс, под санитайзерами — 50 мс).
#if defined(ASAN_ENABLED) || defined(UBSAN_ENABLED) || defined(TSAN_ENABLED)
  constexpr double kBudgetMs = 50.0;
#elif defined(NDEBUG)
  constexpr double kBudgetMs = 5.0;
#else
  constexpr double kBudgetMs = 10.0;
#endif
  REQUIRE(median_ms < kBudgetMs);
  REQUIRE(f.system->stats().maintenances ==
          static_cast<std::uint64_t>(kMachines) * static_cast<std::uint64_t>(kPasses));
  for (const nd::EntityId entity : entities) {
    REQUIRE(f.system->wear(entity) == 0.0f); // каждый проход снимает по 0.5
    REQUIRE(f.system->maintenance_crafts_left(entity) == machines::kMaintenanceBonusCrafts);
  }
}

TEST_CASE("industry_machines: product probability is respected", "[industry_machines]") {
  Fixture f;

  const nd::EntityId never = f.make_machine(kMachineSmelter);
  REQUIRE(f.system->enqueue(never, order(kRecipeNoByproduct, machines::OrderMode::Repeat, 0)));
  f.component(never).input.push_back(stack(kIron, 4));
  f.run(20);
  REQUIRE(machines::count_units(f.component(never).output, kSteel) == 1u);
  REQUIRE(machines::count_units(f.component(never).output, kSlag) == 0u);

  const nd::EntityId always = f.make_machine(kMachineSmelter);
  REQUIRE(f.system->enqueue(always, order(kRecipeAlwaysByproduct)));
  f.component(always).input.push_back(stack(kIron, 4));
  f.run(20);
  REQUIRE(machines::count_units(f.component(always).output, kSlag) == 1u);
}

// --- Качество --------------------------------------------------------------

TEST_CASE("industry_machines: quality comes from skill, recipe requirement and machine bonus",
          "[industry_machines]") {
  nd::RecipeDef recipe = alloy_recipe();
  recipe.skill_level = 10;

  // База 0; +1 за каждые 5 уровней выше требуемого; без требования — сразу.
  REQUIRE(machines::craft_quality(0, recipe, 0) == 0u);
  REQUIRE(machines::craft_quality(9, recipe, 0) == 0u);
  REQUIRE(machines::craft_quality(14, recipe, 0) == 0u);
  REQUIRE(machines::craft_quality(15, recipe, 0) == 1u);
  REQUIRE(machines::craft_quality(20, recipe, 0) == 2u);
  REQUIRE(machines::craft_quality(20, recipe, 2) == 4u);
  REQUIRE(machines::craft_quality(20, alloy_recipe(), 0) == 4u); // требование 0
  REQUIRE(machines::craft_quality(0, recipe, 2) == 2u);          // только бонус станка

  // Качество применяется к предметным продуктам партии.
  Fixture f;
  const nd::EntityId skilled = f.make_machine(kMachineSmelter);
  REQUIRE(f.system->set_worker_skill(skilled, 20));
  REQUIRE(f.system->enqueue(skilled, order(kRecipeSteel)));
  f.component(skilled).input.push_back(stack(kIron, 2));
  f.run(40);
  REQUIRE(f.component(skilled).output.size() == 1u);
  REQUIRE(f.component(skilled).output[0].quality == 4u);

  // Бонус станка/инструментов поднимает качество без навыка.
  const nd::EntityId tooled = f.make_machine(kMachineSmelter);
  REQUIRE(f.system->set_quality_bonus(tooled, 2));
  REQUIRE(f.system->enqueue(tooled, order(kRecipeSteel)));
  f.component(tooled).input.push_back(stack(kIron, 2));
  f.run(40);
  REQUIRE(f.component(tooled).output.size() == 1u);
  REQUIRE(f.component(tooled).output[0].quality == 2u);
}

// --- Теги: выбор рецепта ---------------------------------------------------

TEST_CASE("industry_machines: recipe selection respects recipe_tags and machine_tags",
          "[industry_machines]") {
  Fixture f;
  const nd::MachineDef& smelter = f.defs.machines[0];
  const nd::RecipeDef& steel = f.defs.recipes[0];
  const nd::RecipeDef& bread = f.defs.recipes[2];

  REQUIRE(machines::recipe_allowed(smelter, steel));
  REQUIRE_FALSE(machines::recipe_allowed(smelter, bread));

  nd::MachineDef all_purpose; // пустые recipe_tags = «любой»
  REQUIRE(machines::recipe_allowed(all_purpose, bread));
  nd::RecipeDef untagged; // пустые machine_tags = «в любом станке»
  REQUIRE(machines::recipe_allowed(smelter, untagged));

  const nd::EntityId smelter_entity = f.make_machine(kMachineSmelter);
  REQUIRE_FALSE(f.system->enqueue(smelter_entity, order(kRecipeBread)));
  REQUIRE_FALSE(f.system->enqueue(smelter_entity, order(999)));
  REQUIRE(f.system->order_count(smelter_entity) == 0u);

  const nd::EntityId oven_entity = f.make_machine(kMachineOven);
  REQUIRE(f.system->enqueue(oven_entity, order(kRecipeBread)));
  f.component(oven_entity).input.push_back(stack(kGrain, 1));
  f.run(20);
  REQUIRE(machines::count_units(f.component(oven_entity).output, kBread) == 1u);

  // Селектор по тегу: без TagQuery не совпадает ни с чем, с ним — работает.
  nd::ReagentSelector by_tag;
  by_tag.kind = nd::DefKind::Item;
  by_tag.tag = 5;
  by_tag.count = 1;
  TagTable tags;
  tags.pairs.emplace_back(kIron, 5);
  machines::TagQuery query;
  query.context = &tags;
  query.has_tag = &lookup_tag;

  const nd::ItemStack iron = stack(kIron, 1);
  REQUIRE_FALSE(machines::selector_matches(by_tag, iron, machines::TagQuery{}));
  REQUIRE(machines::selector_matches(by_tag, iron, query));
}

// --- Лимит выхода и отсутствие потерь -------------------------------------

TEST_CASE("industry_machines: output limit parks products in staging without loss",
          "[industry_machines]") {
  Fixture f;
  const nd::EntityId entity = f.make_machine(kMachineSmelter);
  REQUIRE(f.system->set_output_limit(entity, 1));
  REQUIRE(f.system->enqueue(entity, order(kRecipeAlloy, machines::OrderMode::Repeat, 0)));
  nd::Machine& machine = f.component(entity);
  machine.input.push_back(stack(kIron, 40));

  f.run(25);
  REQUIRE(f.system->stats().crafts == 1u);
  REQUIRE(machine.output.size() == 1u);
  REQUIRE(machine.output[0].def == kSteel);
  REQUIRE(machines::count_units(machine.output, kSteel) == 1u);
  // Побочный продукт не влез в лимит: он в staging и станок ждёт разгрузки.
  REQUIRE(machines::count_units(f.system->staging(entity), kSlag) == 1u);
  REQUIRE(machine.state == machines::kStateBlocked);
  REQUIRE(machine.input.size() == 1u);
  REQUIRE(machine.input[0].count == 39u); // входы следующей партии не тронуты

  // Место появилось — staging разгружается, работа продолжается.
  REQUIRE(f.system->set_output_limit(entity, 4));
  f.system->tick();
  REQUIRE(f.system->staging(entity).empty());
  REQUIRE(machine.output.size() == 2u);
  REQUIRE(machines::count_units(machine.output, kSlag) == 1u);
  REQUIRE(machine.state == machines::kStateWorking);

  // remove_machine: после разгрузки staging станок удаляется.
  REQUIRE(f.system->set_output_limit(entity, 0));
  f.system->tick();
  REQUIRE(f.system->staging(entity).empty());
  REQUIRE(f.system->remove_machine(entity));
  REQUIRE_FALSE(f.system->has_machine(entity));
}

TEST_CASE("industry_machines: 500 crafts keep the item ledger exact", "[industry_machines]") {
  constexpr std::uint32_t kCrafts = 500;
  Fixture f;
  const nd::EntityId entity = f.make_machine(kMachineSmelter);
  REQUIRE(f.system->enqueue(entity, order(kRecipeAlloy, machines::OrderMode::Repeat, 0)));
  nd::Machine& machine = f.component(entity);

  std::uint32_t delivered = 0;
  std::uint64_t steel = 0;
  std::uint64_t slag = 0;

  for (std::uint32_t cycle = 0; cycle < kCrafts; ++cycle) {
    // Доставка одного железа (как sim/work) и вывоз продукции каждый тик.
    machine.input.push_back(stack(kIron, 1));
    ++delivered;

    bool crafted = false;
    for (int tick = 0; tick < 40 && !crafted; ++tick) {
      const std::uint64_t before = f.system->stats().crafts;
      f.system->tick();
      for (const nd::ItemStack& out : machine.output) {
        if (out.def == kSteel) {
          steel += out.count;
        } else if (out.def == kSlag) {
          slag += out.count;
        }
      }
      machine.output.clear();
      crafted = f.system->stats().crafts > before;
    }
    REQUIRE(crafted);
  }

  REQUIRE(delivered == kCrafts);
  REQUIRE(f.system->stats().crafts == kCrafts);
  REQUIRE(steel == kCrafts); // ровно один продукт на партию
  REQUIRE(slag == kCrafts);  // ровно один побочный продукт на партию
  REQUIRE(machine.input.empty());
  REQUIRE(machine.output.empty());
  REQUIRE(f.system->staging(entity).empty());
}

// --- Поломка ---------------------------------------------------------------

TEST_CASE("industry_machines: broken machine freezes the batch and draws no power",
          "[industry_machines]") {
  Fixture f;
  const nd::EntityId entity = f.make_machine(kMachineSmelter);
  REQUIRE(f.system->enqueue(entity, order(kRecipeSteel)));
  nd::Machine& machine = f.component(entity);
  machine.input.push_back(stack(kIron, 2));

  f.run(5);
  REQUIRE(machine.state == machines::kStateWorking);
  const float frozen = machine.progress;
  REQUIRE(frozen > 0.0f);

  REQUIRE(f.system->set_broken(entity, true));
  f.system->tick();
  REQUIRE(machine.state == machines::kStateBroken);
  REQUIRE(machine.power_draw_w == 0.0f);
  REQUIRE(machine.heat_w == 0.0f);
  REQUIRE(machine.progress == frozen); // партия заморожена, входы не потеряны

  f.run(20);
  REQUIRE(f.system->stats().crafts == 0u);
  REQUIRE(f.system->stats().broken == 1u);

  REQUIRE(f.system->set_broken(entity, false));
  f.run(40);
  REQUIRE(f.system->stats().crafts == 1u);
  REQUIRE(machine.output.size() == 1u);
}

// --- Регистрация -----------------------------------------------------------

TEST_CASE("industry_machines: registration requires a Machine component", "[industry_machines]") {
  Fixture f;
  const nd::EntityId bare = f.registry.create();
  REQUIRE_FALSE(f.system->add_machine(bare)); // нет компонента Machine

  const nd::EntityId entity = f.make_machine(kMachineSmelter, tile(2, 2));
  REQUIRE(f.system->machine_count() == 1u);
  REQUIRE(f.system->entity_at(0) == entity);
  REQUIRE(f.system->entity_at(1) == nd::kNoEntity);
  REQUIRE_FALSE(f.system->add_machine(entity)); // повторная регистрация
  REQUIRE(f.system->has_machine(entity));
  REQUIRE(f.system->machine(entity) != nullptr);
  REQUIRE(f.system->machine(nd::kNoEntity) == nullptr);
  REQUIRE(f.system->order_count(nd::kNoEntity) == 0u);
  REQUIRE(f.system->machine_count() == 1u);
}

// --- Производительность ----------------------------------------------------

TEST_CASE("industry_machines: 1000 machines run 100 ticks inside the tick budget",
          "[industry_machines]") {
  constexpr int kMachines = 1000;
  constexpr int kTicks = 100;
  constexpr int kWarmup = 10;

  Fixture f;
  std::vector<nd::EntityId> entities;
  entities.reserve(kMachines);
  for (int i = 0; i < kMachines; ++i) {
    const nd::EntityId entity = f.make_machine(kMachineSmelter, tile(i % 40, i / 40));
    REQUIRE(f.system->enqueue(entity, order(kRecipeAlloy, machines::OrderMode::Repeat, 0)));
    nd::Machine& machine = f.component(entity);
    machine.input.push_back(stack(kIron, 255)); // запас на все 100 тиков
    entities.push_back(entity);
  }
  REQUIRE(f.system->machine_count() == static_cast<std::size_t>(kMachines));

  for (int tick = 0; tick < kWarmup; ++tick) {
    f.system->tick();
  }

  std::vector<double> samples;
  samples.reserve(kTicks);
  for (int tick = 0; tick < kTicks; ++tick) {
    const Clock::time_point start = Clock::now();
    f.system->tick();
    samples.push_back(millis(Clock::now() - start));
  }

  std::sort(samples.begin(), samples.end());
  const std::size_t rank = (samples.size() * 95 + 99) / 100; // ceil(0.95 * n)
  const double p95_ms = samples[rank - 1];
  std::printf("industry_machines: %d machines, p95 tick = %.3f ms\n", kMachines, p95_ms);

  // M6-MACHINES-02: 1000 станков укладываются в 2 мс на тик даже в Debug.
#if defined(ASAN_ENABLED) || defined(UBSAN_ENABLED) || defined(TSAN_ENABLED)
  constexpr double kP95BudgetMs = 20.0;
#else
  constexpr double kP95BudgetMs = 2.0;
#endif
  REQUIRE(p95_ms < kP95BudgetMs);

  // Прогон не потерял предметы: каждая партия — 1 железо -> 1 сталь + 1 шлак.
  const std::uint64_t crafts = f.system->stats().crafts;
  REQUIRE(crafts > 0u);
  REQUIRE(f.system->stats().produced_units == crafts);
  REQUIRE(f.system->stats().byproduct_units == crafts);

  std::uint64_t steel = 0;
  std::uint64_t slag = 0;
  std::uint64_t staged = 0;
  for (const nd::EntityId entity : entities) {
    const nd::Machine& machine = f.component(entity);
    steel += machines::count_units(machine.output, kSteel);
    slag += machines::count_units(machine.output, kSlag);
    staged += f.system->staging(entity).size();
  }
  REQUIRE(steel == crafts);
  REQUIRE(slag == crafts);
  REQUIRE(staged == 0u);
  REQUIRE(f.system->stats().working + f.system->stats().blocked + f.system->stats().idle +
              f.system->stats().broken ==
          static_cast<std::uint32_t>(kMachines));
}
