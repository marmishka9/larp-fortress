// src/industry/machines/machines.cpp — станки и рецепты (M6-MACHINES-01/02).
//
// Зона: src/industry/machines/** (AGENTS.md §2). Контракт: contracts/industry.hpp.
//
// Устройство:
//   * Runtime станка — настройки, очередь заказов и staging продукции; само
//     состояние (def/recipe/progress/power_draw_w/heat_w/state/input/output)
//     живёт в компоненте nd::Machine того же entt::registry, чтобы его видели
//     power (PowerSystem) и ui, и не было второй копии истины;
//   * один тик станка — линейный проход без аллокаций: разгрузка staging,
//     выбор заказа по тегам, проверка питания, транзакционное списание входов,
//     прогресс, выдача продуктов. Векторы заказов/staging получают reserve при
//     регистрации, буферы inspect/consume переиспользуются;
//   * входы списываются только вместе с запуском партии: `consume_inputs`
//     ведёт журнал изъятий и откатывает его при нехватке, поэтому предмет не
//     может «пропасть» между проверкой и стартом;
//   * продукция, которой не хватило места в Machine::output, остаётся в
//     staging (кусками по 255 единиц) и раскладывается на следующих тиках:
//     сумма «output + staging» всегда равна выданному количеству;
//   * порядок обхода = порядок регистрации, RNG — xorshift64 системы:
//     прогон детерминирован при одинаковой последовательности вызовов;
//   * заказ с меньшим priority (1 — высокий) выбирается раньше; при равенстве
//     сохраняется порядок постановки в очередь;
//   * износ растёт только на рабочих тиках; при достижении kMaxWear станок
//     ломается и замораживает партию, ремонт обнуляет износ;
//   * обслуживание (maintain) снимает износ по навыку и выдаёт временный бонус
//     к качеству на несколько следующих партий; очередь/прогресс не трогаются.

#include "machines.hpp"

#include <algorithm>
#include <utility>

namespace nd {
namespace machines {
namespace {

// Стек, из которого нельзя взять/в который нельзя влить единицы.
bool usable_stack(const ItemStack& stack) noexcept {
  return stack.def != kInvalidDef && stack.count != 0;
}

// Ключ индекса runtimes_: EnTT хранит version в самом entity, поэтому
// приводим к 32-битному числу, как это делает sim/work/id_index.
std::uint32_t entity_key(EntityId entity) noexcept {
  return static_cast<std::uint32_t>(entity);
}

} // namespace

// --- Селекторы и совместимость ---------------------------------------------

bool selector_matches(const ReagentSelector& selector, const ItemStack& stack,
                      const TagQuery& tags) noexcept {
  if (selector.kind != DefKind::Item) {
    return false; // жидкости/газы — зона industry/fluids
  }
  if (!usable_stack(stack)) {
    return false;
  }
  if (selector.def != kInvalidDef && stack.def != selector.def) {
    return false;
  }
  if (selector.material != kInvalidDef && stack.material != selector.material) {
    return false;
  }
  if (selector.tag != 0 && !tags.matches(stack.def, selector.tag)) {
    return false;
  }
  return true;
}

bool recipe_allowed(const MachineDef& machine, const RecipeDef& recipe) noexcept {
  if (machine.recipe_tags.empty() || recipe.machine_tags.empty()) {
    return true;
  }
  for (const TagId wanted : recipe.machine_tags) {
    if (std::find(machine.recipe_tags.begin(), machine.recipe_tags.end(), wanted) !=
        machine.recipe_tags.end()) {
      return true;
    }
  }
  return false;
}

// --- Входы -----------------------------------------------------------------

bool inspect_inputs(const std::vector<ItemStack>& input, const RecipeDef& recipe,
                    const TagQuery& tags, std::vector<std::uint16_t>& scratch, EntityId machine,
                    Vec3i target, std::uint8_t priority,
                    std::vector<HaulRequest>* missing) noexcept {
  if (missing != nullptr) {
    missing->clear();
  }
  scratch.resize(input.size());
  for (std::size_t i = 0; i < input.size(); ++i) {
    scratch[i] = input[i].count;
  }

  bool satisfied = true;
  for (const ReagentSelector& selector : recipe.inputs) {
    std::uint32_t needed = selector.count == 0 ? 1u : selector.count;
    for (std::size_t i = 0; i < input.size() && needed > 0; ++i) {
      if (scratch[i] == 0 || !selector_matches(selector, input[i], tags)) {
        continue;
      }
      const std::uint32_t take = std::min<std::uint32_t>(needed, scratch[i]);
      scratch[i] = static_cast<std::uint16_t>(scratch[i] - take);
      needed -= take;
    }
    if (needed == 0) {
      continue;
    }
    satisfied = false;
    if (missing != nullptr) {
      HaulRequest request;
      request.item = selector.def; // 0 для тег-селектора: sim подберёт по тегу
      request.count = static_cast<std::uint16_t>(std::min<std::uint32_t>(needed, 0xFFFFu));
      request.machine = machine;
      request.target = target;
      request.priority = priority;
      missing->push_back(request);
    }
  }
  return satisfied;
}

bool consume_inputs(std::vector<ItemStack>& input, const RecipeDef& recipe, const TagQuery& tags,
                    std::vector<InputTake>& log, std::vector<DefId>* reagent_materials) noexcept {
  log.clear();
  if (reagent_materials != nullptr) {
    reagent_materials->clear();
    reagent_materials->reserve(recipe.inputs.size());
  }

  for (const ReagentSelector& selector : recipe.inputs) {
    std::uint32_t needed = selector.count == 0 ? 1u : selector.count;
    DefId material = selector.material; // материал по умолчанию — заданный селектором
    for (std::size_t i = 0; i < input.size() && needed > 0; ++i) {
      ItemStack& stack = input[i];
      if (!selector_matches(selector, stack, tags)) {
        continue;
      }
      const std::uint32_t take = std::min<std::uint32_t>(needed, stack.count);
      if (material == kInvalidDef) {
        material = stack.material;
      }
      stack.count = static_cast<std::uint8_t>(stack.count - take);
      InputTake entry;
      entry.index = static_cast<std::uint32_t>(i);
      entry.count = static_cast<std::uint8_t>(take);
      log.push_back(entry);
      needed -= take;
    }
    if (needed != 0) {
      // Откат всей транзакции: ни одна единица не пропала.
      for (std::size_t i = log.size(); i > 0; --i) {
        const InputTake& entry = log[i - 1];
        input[entry.index].count =
            static_cast<std::uint8_t>(input[entry.index].count + entry.count);
      }
      log.clear();
      if (reagent_materials != nullptr) {
        reagent_materials->clear();
      }
      return false;
    }
    if (reagent_materials != nullptr) {
      reagent_materials->push_back(material);
    }
  }

  // Пустые и битые стеки после успешного списания не должны занимать буфер.
  input.erase(std::remove_if(input.begin(), input.end(),
                             [](const ItemStack& stack) { return !usable_stack(stack); }),
              input.end());
  return true;
}

std::vector<HaulRequest> pending_inputs(const Machine& machine, const RecipeDef& recipe,
                                        EntityId entity, Vec3i target, std::uint8_t priority,
                                        const TagQuery& tags) {
  std::vector<std::uint16_t> scratch;
  std::vector<HaulRequest> missing;
  (void)inspect_inputs(machine.input, recipe, tags, scratch, entity, target, priority, &missing);
  return missing;
}

// --- Качество и упаковка ---------------------------------------------------

std::uint8_t craft_quality(std::uint16_t worker_skill_level, const RecipeDef& recipe,
                           std::uint8_t machine_bonus) noexcept {
  const std::uint32_t skill = worker_skill_level;
  const std::uint32_t required = recipe.skill_level;
  std::uint32_t quality = machine_bonus;
  if (skill > required) {
    quality += (skill - required) / 5u;
  }
  return static_cast<std::uint8_t>(std::min<std::uint32_t>(quality, kMaxQuality));
}

bool same_stack(const ItemStack& a, const ItemStack& b) noexcept {
  return a.def == b.def && a.material == b.material && a.quality == b.quality &&
         a.durability == b.durability && a.record == b.record;
}

std::uint32_t place_units(std::vector<ItemStack>& dst, std::uint32_t limit, const ItemStack& stack,
                          std::uint32_t units) noexcept {
  if (stack.def == kInvalidDef || units == 0) {
    return 0;
  }
  std::uint32_t left = units;

  // Сначала вливаем в уже существующие стеки того же вида — это не занимает
  // новых слотов и не зависит от лимита.
  for (ItemStack& existing : dst) {
    if (left == 0) {
      break;
    }
    if (!usable_stack(existing) || !same_stack(existing, stack)) {
      continue;
    }
    if (existing.count >= kMaxStackCount) {
      continue;
    }
    const std::uint32_t room = static_cast<std::uint32_t>(kMaxStackCount - existing.count);
    const std::uint32_t added = std::min(room, left);
    existing.count = static_cast<std::uint8_t>(existing.count + added);
    left -= added;
  }

  // Затем новые стеки, пока не упёрлись в лимит стеков.
  while (left > 0 && (limit == kUnlimitedStacks || dst.size() < limit)) {
    const std::uint32_t chunk = std::min<std::uint32_t>(left, kMaxStackCount);
    ItemStack created = stack;
    created.count = static_cast<std::uint8_t>(chunk);
    dst.push_back(created);
    left -= chunk;
  }

  return units - left;
}

std::uint32_t count_units(const std::vector<ItemStack>& stacks, DefId item) noexcept {
  if (item == kInvalidDef) {
    return 0;
  }
  std::uint32_t total = 0;
  for (const ItemStack& stack : stacks) {
    if (stack.def == item && stack.count != 0) {
      total += stack.count;
    }
  }
  return total;
}

DefId primary_product(const RecipeDef& recipe) noexcept {
  for (const ProductDef& product : recipe.outputs) {
    if (product.kind == DefKind::Item && product.def != kInvalidDef) {
      return product.def;
    }
  }
  for (const ProductDef& product : recipe.byproducts) {
    if (product.kind == DefKind::Item && product.def != kInvalidDef) {
      return product.def;
    }
  }
  return kInvalidDef;
}

// --- MachineSystem ---------------------------------------------------------

MachineSystem::MachineSystem(entt::registry& registry, MachineDefs defs)
    : registry_(&registry), defs_(defs) {}

MachineSystem::Runtime* MachineSystem::find(EntityId entity) noexcept {
  if (entity == kNoEntity) {
    return nullptr;
  }
  const auto it = index_.find(entity_key(entity));
  if (it == index_.end() || it->second >= runtimes_.size()) {
    return nullptr;
  }
  return &runtimes_[it->second];
}

const MachineSystem::Runtime* MachineSystem::find(EntityId entity) const noexcept {
  if (entity == kNoEntity) {
    return nullptr;
  }
  const auto it = index_.find(entity_key(entity));
  if (it == index_.end() || it->second >= runtimes_.size()) {
    return nullptr;
  }
  return &runtimes_[it->second];
}

std::vector<MachineSystem::Runtime>::iterator MachineSystem::find_it(EntityId entity) noexcept {
  if (entity == kNoEntity) {
    return runtimes_.end();
  }
  const auto it = index_.find(entity_key(entity));
  if (it == index_.end() || it->second >= runtimes_.size()) {
    return runtimes_.end();
  }
  return runtimes_.begin() + static_cast<std::ptrdiff_t>(it->second);
}

bool MachineSystem::add_machine(EntityId entity, Vec3i pos) {
  if (entity == kNoEntity || registry_ == nullptr || find(entity) != nullptr) {
    return false;
  }
  Machine* machine = registry_->try_get<Machine>(entity);
  if (machine == nullptr) {
    return false; // компонент Machine не добавлен
  }

  Runtime runtime;
  runtime.entity = entity;
  runtime.pos = pos;
  runtime.def = defs_.find_machine(machine->def);
  const std::size_t queue = runtime.def != nullptr && runtime.def->queue != 0
                                ? runtime.def->queue
                                : static_cast<std::size_t>(4);
  runtime.orders.reserve(queue);
  runtime.staging.reserve(4);
  runtime.reagent_materials.reserve(4);
  const std::size_t slot = runtimes_.size();
  runtimes_.push_back(std::move(runtime));
  index_[entity_key(entity)] = slot;
  return true;
}

bool MachineSystem::remove_machine(EntityId entity) {
  const auto it = find_it(entity);
  if (it == runtimes_.end()) {
    return false;
  }
  if (registry_ != nullptr) {
    Machine* machine = registry_->try_get<Machine>(entity);
    if (machine != nullptr && !flush_staging(*it, *machine)) {
      return false; // не теряем готовую продукцию: сначала нужно место в output
    }
  }
  const std::size_t removed = static_cast<std::size_t>(it - runtimes_.begin());
  runtimes_.erase(it);
  index_.erase(entity_key(entity));
  // Порядок регистрации сохраняется, поэтому сдвинутые позиции переиндексируем.
  for (std::size_t i = removed; i < runtimes_.size(); ++i) {
    index_[entity_key(runtimes_[i].entity)] = i;
  }
  return true;
}

bool MachineSystem::has_machine(EntityId entity) const noexcept {
  return find(entity) != nullptr;
}

EntityId MachineSystem::entity_at(std::size_t index) const noexcept {
  return index < runtimes_.size() ? runtimes_[index].entity : kNoEntity;
}

Machine* MachineSystem::machine(EntityId entity) noexcept {
  if (registry_ == nullptr || find(entity) == nullptr) {
    return nullptr;
  }
  return registry_->try_get<Machine>(entity);
}

const Machine* MachineSystem::machine(EntityId entity) const noexcept {
  if (registry_ == nullptr || find(entity) == nullptr) {
    return nullptr;
  }
  return registry_->try_get<Machine>(entity);
}

bool MachineSystem::set_worker_skill(EntityId entity, std::uint16_t level) {
  Runtime* runtime = find(entity);
  if (runtime == nullptr) {
    return false;
  }
  runtime->worker_skill = level;
  return true;
}

bool MachineSystem::set_quality_bonus(EntityId entity, std::uint8_t bonus) {
  Runtime* runtime = find(entity);
  if (runtime == nullptr) {
    return false;
  }
  runtime->quality_bonus = static_cast<std::uint8_t>(std::min<std::uint32_t>(bonus, 2));
  return true;
}

bool MachineSystem::set_power_available(EntityId entity, float watts) {
  Runtime* runtime = find(entity);
  if (runtime == nullptr) {
    return false;
  }
  runtime->power_available_w = watts >= kUnlimitedPowerW ? kUnlimitedPowerW : std::max(0.0f, watts);
  return true;
}

bool MachineSystem::set_output_limit(EntityId entity, std::uint32_t stacks) {
  Runtime* runtime = find(entity);
  if (runtime == nullptr) {
    return false;
  }
  runtime->output_limit = stacks;
  return true;
}

bool MachineSystem::set_broken(EntityId entity, bool broken) {
  Runtime* runtime = find(entity);
  if (runtime == nullptr) {
    return false;
  }
  runtime->broken = broken;
  if (!broken) {
    // Ремонт восстанавливает ресурс: иначе wear >= 1 сломал бы станок снова
    // на ближайшем рабочем тике.
    runtime->wear = 0.0f;
  }
  return true;
}

bool MachineSystem::set_wear_per_second(EntityId entity, float wear_per_second) {
  Runtime* runtime = find(entity);
  if (runtime == nullptr) {
    return false;
  }
  // NaN не должен попадать в накопление: он бы навсегда «заразил» wear.
  runtime->wear_per_second = wear_per_second > 0.0f ? wear_per_second : 0.0f;
  return true;
}

float MachineSystem::wear(EntityId entity) const noexcept {
  const Runtime* runtime = find(entity);
  return runtime != nullptr ? runtime->wear : 0.0f;
}

bool MachineSystem::set_wear(EntityId entity, float wear) {
  Runtime* runtime = find(entity);
  if (runtime == nullptr) {
    return false;
  }
  const float clamped = wear > 0.0f ? wear : 0.0f;
  runtime->wear = clamped < kMaxWear ? clamped : kMaxWear;
  return true;
}

std::uint32_t maintenance_bonus_crafts(float skill01) noexcept {
  // `!(skill01 > 0)` отсекает и ноль, и отрицательные, и NaN.
  if (!(skill01 > 0.0f)) {
    return 0u;
  }
  const float skill = skill01 < 1.0f ? skill01 : 1.0f;
  const float scaled = 1.0f + skill * static_cast<float>(kMaintenanceBonusCrafts - 1u);
  const std::uint32_t crafts = static_cast<std::uint32_t>(scaled);
  return crafts < kMaintenanceBonusCrafts ? crafts : kMaintenanceBonusCrafts;
}

bool MachineSystem::maintain(EntityId entity, float skill01) {
  Runtime* runtime = find(entity);
  // `!(skill01 > 0)` отсекает и ноль, и отрицательные, и NaN.
  if (runtime == nullptr || !(skill01 > 0.0f)) {
    return false;
  }
  if (runtime->broken) {
    // Обслуживание не заменяет ремонт: у сломанного станка износ == kMaxWear, и
    // снятие половины вернуло бы его в строй, обойдя `set_broken(false)`.
    return false;
  }
  const float skill = skill01 < 1.0f ? skill01 : 1.0f;
  const float reduction = skill * kMaintenanceWearReduction;
  runtime->wear = runtime->wear > reduction ? runtime->wear - reduction : 0.0f;
  // Окно зависит от навыка: 1..3 будущих партии. Заряд уже идущей бонусной
  // партии (craft_maintenance) зарезервирован за ней и не должен пропадать при
  // повторном обслуживании в её середине: считаем будущие заряды отдельно,
  // берём максимум (повторный maintain не сокращает окно) и возвращаем заряд
  // идущей партии.
  const std::uint32_t skill_crafts = maintenance_bonus_crafts(skill);
  const std::uint32_t reserved_current = runtime->craft_maintenance ? 1u : 0u;
  const std::uint32_t existing_future = runtime->maintenance_crafts > reserved_current
                                            ? runtime->maintenance_crafts - reserved_current
                                            : 0u;
  const std::uint32_t future = existing_future > skill_crafts ? existing_future : skill_crafts;
  runtime->maintenance_crafts = future + reserved_current;
  ++stats_.maintenances;
  return true;
}

std::uint32_t MachineSystem::maintenance_crafts_left(EntityId entity) const noexcept {
  const Runtime* runtime = find(entity);
  return runtime != nullptr ? runtime->maintenance_crafts : 0u;
}

bool MachineSystem::maintenance_due(EntityId entity) const noexcept {
  const Runtime* runtime = find(entity);
  return runtime != nullptr && !runtime->broken && runtime->wear >= kMaintenanceDueWear;
}

bool MachineSystem::enqueue(EntityId entity, MachineOrder order) {
  Runtime* runtime = find(entity);
  if (runtime == nullptr || order.recipe == kInvalidDef) {
    return false;
  }
  const RecipeDef* recipe = defs_.find_recipe(order.recipe);
  if (recipe == nullptr) {
    return false;
  }
  if (runtime->def != nullptr && !recipe_allowed(*runtime->def, *recipe)) {
    return false; // рецепт не для этого станка (теги recipe_tags/machine_tags)
  }
  if (runtime->def != nullptr && runtime->def->queue != 0 &&
      runtime->orders.size() >= runtime->def->queue) {
    return false;
  }
  if (order.count == 0) {
    order.count = 1;
  }
  if (order.priority < kMinOrderPriority) {
    order.priority = kMinOrderPriority;
  } else if (order.priority > kMaxOrderPriority) {
    order.priority = kMaxOrderPriority;
  }
  runtime->orders.push_back(order);
  return true;
}

std::size_t MachineSystem::order_count(EntityId entity) const noexcept {
  const Runtime* runtime = find(entity);
  return runtime != nullptr ? runtime->orders.size() : 0;
}

const MachineOrder* MachineSystem::order_at(EntityId entity, std::size_t index) const noexcept {
  const Runtime* runtime = find(entity);
  if (runtime == nullptr || index >= runtime->orders.size()) {
    return nullptr;
  }
  return &runtime->orders[index];
}

bool MachineSystem::cancel_order(EntityId entity, std::size_t index) {
  Runtime* runtime = find(entity);
  if (runtime == nullptr || index >= runtime->orders.size()) {
    return false;
  }
  if (runtime->crafting && index == runtime->active_order) {
    return false; // входы партии уже списаны: отмена потеряла бы предметы
  }
  runtime->orders.erase(runtime->orders.begin() + static_cast<std::ptrdiff_t>(index));
  if (runtime->active_order != kNoOrder) {
    if (index < runtime->active_order) {
      --runtime->active_order;
    } else if (index == runtime->active_order) {
      runtime->active_order = kNoOrder;
      runtime->recipe = nullptr;
    }
  }
  return true;
}

const std::vector<ItemStack>& MachineSystem::staging(EntityId entity) const noexcept {
  static const std::vector<ItemStack> kEmpty;
  const Runtime* runtime = find(entity);
  return runtime != nullptr ? runtime->staging : kEmpty;
}

void MachineSystem::collect_demands(std::vector<HaulRequest>& out) {
  out.clear();
  if (registry_ == nullptr) {
    stats_.demand_requests = 0;
    return;
  }
  for (Runtime& runtime : runtimes_) {
    if (runtime.broken) {
      continue;
    }
    const Machine* machine = registry_->try_get<Machine>(runtime.entity);
    if (machine == nullptr) {
      continue;
    }
    // Идущая партия уже списала входы: спрос заявляется только на следующую.
    if (runtime.crafting) {
      continue;
    }
    std::size_t order_index = kNoOrder;
    const RecipeDef* recipe = order_recipe(runtime, order_index);
    if (recipe == nullptr) {
      continue;
    }
    const std::uint8_t priority = order_index < runtime.orders.size()
                                      ? runtime.orders[order_index].priority
                                      : kDefaultHaulPriority;
    (void)inspect_inputs(machine->input, *recipe, defs_.tags, inspect_scratch_, runtime.entity,
                         runtime.pos, priority, &demand_scratch_);
    out.insert(out.end(), demand_scratch_.begin(), demand_scratch_.end());
  }
  stats_.demand_requests = static_cast<std::uint32_t>(out.size());
}

// --- Выбор рецепта ---------------------------------------------------------

const RecipeDef* MachineSystem::order_recipe(Runtime& rt, std::size_t& index) noexcept {
  index = kNoOrder;
  const RecipeDef* best_recipe = nullptr;
  std::uint8_t best_priority = 0; // 0 = ещё не выбран ни один заказ
  for (std::size_t i = 0; i < rt.orders.size(); ++i) {
    const RecipeDef* recipe = defs_.find_recipe(rt.orders[i].recipe);
    if (recipe == nullptr) {
      continue;
    }
    if (rt.def != nullptr && !recipe_allowed(*rt.def, *recipe)) {
      continue; // заказ не для этого станка: ждёт, не удаляется
    }
    const std::uint8_t priority = rt.orders[i].priority;
    // Строго меньше — при равном приоритете остаётся более ранний заказ
    // (детерминированность и «очередь не переставляется»).
    if (best_recipe == nullptr || priority < best_priority) {
      best_recipe = recipe;
      best_priority = priority;
      index = i;
      if (priority == kMinOrderPriority) {
        break; // лучше уже не будет
      }
    }
  }
  return best_recipe;
}

const RecipeDef* MachineSystem::select_recipe(Runtime& rt) noexcept {
  if (rt.crafting && rt.recipe != nullptr) {
    return rt.recipe; // партия уже начата: рецепт не меняем до её завершения
  }
  std::size_t index = kNoOrder;
  const RecipeDef* recipe = order_recipe(rt, index);
  rt.active_order = index;
  rt.recipe = recipe;
  return recipe;
}

// --- Тик -------------------------------------------------------------------

void MachineSystem::tick(float dt_seconds) {
  if (!(dt_seconds > 0.0f)) {
    dt_seconds = 0.0f; // отрицательное время и NaN не должны двигать прогресс
  }
  stats_.machines = static_cast<std::uint32_t>(runtimes_.size());
  stats_.idle = 0;
  stats_.working = 0;
  stats_.blocked = 0;
  stats_.broken = 0;
  stats_.missing_components = 0;
  stats_.demand_requests = 0;

  for (Runtime& runtime : runtimes_) {
    Machine* machine = registry_ != nullptr ? registry_->try_get<Machine>(runtime.entity) : nullptr;
    if (machine == nullptr) {
      ++stats_.missing_components;
      continue;
    }
    step_machine(runtime, *machine, dt_seconds);
    switch (machine->state) {
    case kStateWorking:
      ++stats_.working;
      break;
    case kStateBlocked:
      ++stats_.blocked;
      break;
    case kStateBroken:
      ++stats_.broken;
      break;
    default:
      ++stats_.idle;
      break;
    }
  }
  ++stats_.ticks;
}

void MachineSystem::step_machine(Runtime& rt, Machine& machine, float dt_seconds) {
  if (rt.broken) {
    // Поломка замораживает партию: списанные входы не возвращаются, прогресс
    // сохраняется, после ремонта работа продолжится с того же места.
    machine.state = kStateBroken;
    machine.power_draw_w = 0.0f;
    machine.heat_w = 0.0f;
    return;
  }

  // Сначала разгружаем готовое: пока output полон, новую партию не начинаем и
  // входы не трогаем.
  if (!flush_staging(rt, machine)) {
    machine.state = kStateBlocked;
    machine.power_draw_w = 0.0f;
    machine.heat_w = 0.0f;
    return;
  }

  const RecipeDef* recipe = select_recipe(rt);
  if (recipe == nullptr) {
    machine.state = kStateIdle;
    machine.recipe = kInvalidDef;
    machine.progress = 0.0f;
    machine.power_draw_w = 0.0f;
    machine.heat_w = 0.0f;
    rt.crafting = false;
    return;
  }
  machine.recipe = recipe->id;

  // Brownout: мощности меньше RecipeDef::power_w — партия замирает.
  if (recipe->power_w > rt.power_available_w + kPowerEpsilonW) {
    machine.state = kStateBlocked;
    machine.power_draw_w = 0.0f;
    machine.heat_w = 0.0f;
    return;
  }

  if (!rt.crafting) {
    if (!inspect_inputs(machine.input, *recipe, defs_.tags, inspect_scratch_, rt.entity, rt.pos,
                        kDefaultHaulPriority, nullptr) ||
        !consume_inputs(machine.input, *recipe, defs_.tags, take_log_, &rt.reagent_materials)) {
      machine.state = kStateBlocked; // нет входа / входы забрали между проверкой и стартом
      machine.power_draw_w = 0.0f;
      machine.heat_w = 0.0f;
      machine.progress = 0.0f;
      return;
    }
    rt.crafting = true;
    machine.progress = 0.0f;
    // Бонус обслуживания входит в бонус станка; craft_quality сам насыщает
    // результат на kMaxQuality. Партия «запоминает», начата ли она с бонусом:
    // списывается он только на её завершении (обслуживание в середине партии не
    // тратит окно на уже идущую партию).
    const std::uint32_t bonus = static_cast<std::uint32_t>(rt.quality_bonus) +
                                (rt.maintenance_crafts > 0 ? kMaintenanceQualityBonus : 0u);
    rt.craft_quality = craft_quality(
        rt.worker_skill, *recipe, static_cast<std::uint8_t>(std::min<std::uint32_t>(bonus, 0xFFu)));
    rt.craft_maintenance = rt.maintenance_crafts > 0;
  }

  machine.state = kStateWorking;
  machine.power_draw_w = recipe->power_w;
  machine.heat_w = (rt.def != nullptr ? rt.def->heat_w : 0.0f) + recipe->heat_w;

  if (dt_seconds <= 0.0f) {
    return; // пересчёт состояния без сдвига прогресса
  }

  // Износ растёт только на рабочих тиках. Партия замирает до ремонта, входы
  // уже списаны и после ремонта продолжат ту же партию — ничего не теряется.
  if (rt.wear_per_second > 0.0f) {
    rt.wear += rt.wear_per_second * dt_seconds;
    if (rt.wear >= kMaxWear) {
      rt.wear = kMaxWear;
      rt.broken = true;
      ++stats_.wear_failures;
      machine.state = kStateBroken;
      machine.power_draw_w = 0.0f;
      machine.heat_w = 0.0f;
      return;
    }
  }

  if (!(recipe->work_seconds > 0.0f)) {
    machine.progress = 0.0f;
    rt.crafting = false;
    complete_craft(rt, machine, *recipe);
    return;
  }

  machine.progress += dt_seconds / recipe->work_seconds;
  if (machine.progress + kProgressEpsilon < 1.0f) {
    return;
  }
  machine.progress = 0.0f;
  rt.crafting = false;
  complete_craft(rt, machine, *recipe);
}

void MachineSystem::complete_craft(Runtime& rt, Machine& machine, const RecipeDef& recipe) {
  std::uint32_t produced = 0;
  for (const ProductDef& product : recipe.outputs) {
    produced += produce(rt, machine, product);
  }
  std::uint32_t byproduct = 0;
  for (const ProductDef& product : recipe.byproducts) {
    byproduct += produce(rt, machine, product);
  }

  ++rt.crafts;
  ++stats_.crafts;
  stats_.produced_units += produced;
  stats_.byproduct_units += byproduct;
  // Окно бонуса тратится только партиями, которые с ним начались.
  if (rt.craft_maintenance) {
    if (rt.maintenance_crafts > 0) {
      --rt.maintenance_crafts;
    }
    rt.craft_maintenance = false;
  }
  advance_order(rt, machine, recipe);
}

std::uint32_t MachineSystem::produce(Runtime& rt, Machine& machine, const ProductDef& product) {
  if (product.kind != DefKind::Item || product.def == kInvalidDef) {
    return 0; // жидкости/газы и пустые продукты моделирует другая зона
  }
  if (product.probability_pct < 100 && next_percent() >= product.probability_pct) {
    return 0;
  }

  const std::uint32_t units = product.count == 0 ? 1u : product.count;
  DefId material = product.material;
  if (material == kInvalidDef && product.from_reagent != 0 &&
      product.from_reagent <= rt.reagent_materials.size()) {
    material = rt.reagent_materials[product.from_reagent - 1];
  }

  ItemStack stack;
  stack.def = product.def;
  stack.material = material;
  stack.quality = rt.craft_quality;

  const std::uint32_t placed = place_units(machine.output, rt.output_limit, stack, units);
  const std::uint32_t left = units - placed;
  // Не влезло — держим в staging (слияние и нарезка по 255 там же): продукт не
  // теряется, а раскладывается в output на следующих тиках.
  if (left > 0) {
    (void)place_units(rt.staging, kUnlimitedStacks, stack, left);
  }
  return units;
}

bool MachineSystem::flush_staging(Runtime& rt, Machine& machine) noexcept {
  if (rt.staging.empty()) {
    return true;
  }
  std::size_t kept = 0;
  for (std::size_t i = 0; i < rt.staging.size(); ++i) {
    ItemStack stack = rt.staging[i];
    const std::uint32_t placed = place_units(machine.output, rt.output_limit, stack,
                                             static_cast<std::uint32_t>(stack.count));
    const std::uint32_t left = static_cast<std::uint32_t>(stack.count) - placed;
    if (left == 0) {
      continue;
    }
    stack.count = static_cast<std::uint8_t>(left);
    rt.staging[kept++] = stack;
  }
  rt.staging.resize(kept);
  return rt.staging.empty();
}

void MachineSystem::advance_order(Runtime& rt, const Machine& machine, const RecipeDef& recipe) {
  if (rt.active_order >= rt.orders.size()) {
    return;
  }
  const MachineOrder& order = rt.orders[rt.active_order];
  bool done = false;
  switch (order.mode) {
  case OrderMode::Once:
    done = true;
    break;
  case OrderMode::Repeat:
    done = false;
    break;
  case OrderMode::Until: {
    const DefId item = primary_product(recipe);
    done = item == kInvalidDef ||
           count_units(machine.output, item) + count_units(rt.staging, item) >= order.count;
    break;
  }
  }
  if (done) {
    rt.orders.erase(rt.orders.begin() + static_cast<std::ptrdiff_t>(rt.active_order));
    rt.active_order = kNoOrder;
    rt.recipe = nullptr;
  }
}

std::uint32_t MachineSystem::next_percent() noexcept {
  // xorshift64: детерминированный и без зависимостей от платформенного RNG.
  rng_state_ ^= rng_state_ << 13;
  rng_state_ ^= rng_state_ >> 7;
  rng_state_ ^= rng_state_ << 17;
  return static_cast<std::uint32_t>(rng_state_ % 100ull);
}

} // namespace machines
} // namespace nd
