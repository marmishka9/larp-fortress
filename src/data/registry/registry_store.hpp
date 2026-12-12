#pragma once

// ---------------------------------------------------------------------------
// src/data/registry/registry_store.hpp — владелец загруженных дефов.
//
// Зона: src/data/registry/** (задача M2-REG-01).
//
// RegistryStore собирает дефы до `finalize()`:
//   * `add_<kind>()` складывает деф в вектор своего DefKind;
//   * `finalize()` сортирует каждый вектор по полному ключу (`key`),
//     назначает stable DefId 1..N внутри каждого DefKind (DefId 0 = none),
//     строит key->DefId и id->index;
//   * `view()` отдаёт borrowed `Registry` поверх состояния store.
//
// Владение: `Registry::Impl` принадлежит store и живёт в этом модуле
// (src/data/registry/registry.cpp). `Registry` — только указатель на Impl,
// поэтому view валиден, пока жив store, и копируется по значению.
//
// Повторный finalize детерминирован: тот же набор ключей даёт те же DefId.
// Добавление дефа после finalize сбрасывает построенные индексы (view снова
// пуст) до следующего finalize().
// ---------------------------------------------------------------------------

#include <cstddef>
#include <memory>
#include <utility>

#include "contracts/data.hpp"

namespace nd {

class RegistryStore {
public:
  RegistryStore();
  ~RegistryStore();

  // Store владеет единственным Impl; копирование запрещено.
  RegistryStore(const RegistryStore&) = delete;
  RegistryStore& operator=(const RegistryStore&) = delete;
  RegistryStore(RegistryStore&&) noexcept;
  RegistryStore& operator=(RegistryStore&&) noexcept;

  // --- накопление дефов ----------------------------------------------------
  // Деф принимается по значению и перемещается в store. `key` должен быть
  // полным ключом ("material:steel"): он используется для сортировки и
  // boundary-lookup. DefId назначается только в finalize().
  void add_material(MaterialDef def);
  void add_item(ItemDef def);
  void add_creature(CreatureDef def);
  void add_recipe(RecipeDef def);
  void add_machine(MachineDef def);
  void add_faction(FactionDef def);
  void add_body_plan(BodyPlanDef def);
  void add_condition(ConditionDef def);
  void add_thought(ThoughtDef def);
  void add_skill(SkillDef def);
  void add_fluid(FluidDef def);
  void add_gas(GasDef def);
  void add_tool(ToolDef def);
  void add_event(EventDef def);
  void add_syndrome(SyndromeDef def);
  void add_interaction(InteractionDef def);
  void add_plant(PlantDef def);

  // Сортирует по key, назначает DefId, строит key->DefId и id->index.
  // Идемпотентен: повторный вызов при неизменном наборе дефов не меняет id.
  void finalize();

  [[nodiscard]] bool finalized() const noexcept;

  // Borrowed view; валиден, пока жив store (до перезагрузки дефов).
  [[nodiscard]] Registry view() const noexcept;

  // Число дефов нужного вида / всего. Полезно загрузчику и тестам.
  [[nodiscard]] std::size_t size(DefKind kind) const noexcept;
  [[nodiscard]] std::size_t size() const noexcept;

private:
  std::unique_ptr<Registry::Impl> impl_; // owned by this store
};

} // namespace nd
