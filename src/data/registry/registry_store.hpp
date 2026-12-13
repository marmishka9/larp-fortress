#pragma once

// ---------------------------------------------------------------------------
// src/data/registry/registry_store.hpp — владелец загруженных дефов.
//
// Зона: src/data/registry/** (задачи M2-REG-01, M2-REG-02).
//
// RegistryStore собирает дефы в рабочий набор (working set):
//   * `add_<kind>()` складывает деф в вектор своего DefKind;
//   * `finalize()` сортирует каждый вектор по полному ключу (`key`),
//     назначает stable DefId 1..N внутри каждого DefKind (DefId 0 = none),
//     строит key->DefId и id->index и публикует набор как новую версию;
//   * `view()` отдаёт borrowed `Registry` поверх активной версии.
//
// Версии (M2-REG-02):
//   * `finalize()` при непустом рабочем наборе публикует новую версию;
//     номера монотонно растут (1, 2, ...), `kNoRegistryVersion` = 0 = нет;
//   * опубликованные версии неизменяемы и остаются в истории store, поэтому
//     `Registry`, полученный до замены, продолжает отдавать старые дефы;
//   * `replace(next)` и move-assignment заменяют активный набор атомарно:
//     новый набор виден целиком, старый уходит в историю, а невалидный /
//     нефинализированный набор отвергается без каких-либо изменений;
//   * `view(version)` даёт view конкретной сохранённой версии;
//   * `clear_history()` оставляет только активную версию; view отброшенных
//     версий после этого невалиден (вызывающий отвечает за их отсутствие).
//
// Повторный `finalize()` без нового рабочего набора идемпотентен: DefId и
// версия не меняются, указатели на дефы остаются валидными.
//
// Владение: `Registry::Impl` принадлежит store и живёт в этом модуле
// (src/data/registry/registry.cpp). `Registry` — только указатель на Impl,
// поэтому view валиден, пока жив store (и пока версия не отброшена
// `clear_history()`), и копируется по значению.
//
// Потокобезопасность: замена набора — граница загрузки/тика; store не
// потокобезопасен и не должен менять набор во время тика.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

#include "contracts/data.hpp"

namespace nd {

// Версия опубликованного набора дефов. 0 = версии ещё нет.
using RegistryVersion = std::uint32_t;
inline constexpr RegistryVersion kNoRegistryVersion = 0;

class RegistryStore {
public:
  RegistryStore();
  ~RegistryStore();

  // Store владеет опубликованными версиями и рабочим набором; копирование
  // запрещено. Move переносит их без копирования дефов, указатели на дефы
  // остаются валидными.
  RegistryStore(const RegistryStore&) = delete;
  RegistryStore& operator=(const RegistryStore&) = delete;
  RegistryStore(RegistryStore&&) noexcept;
  // Атомарная замена: принятый набор становится активным, уже опубликованные
  // версии этого store остаются в истории (старые view живы). Номера версий
  // принятого набора перенумеровываются, чтобы остаться уникальными.
  RegistryStore& operator=(RegistryStore&&) noexcept;

  // --- накопление дефов ----------------------------------------------------
  // Деф принимается по значению и перемещается в рабочий набор. `key` должен
  // быть полным ключом ("material:steel"): он используется для сортировки и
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

  // Публикует рабочий набор как новую версию: сортирует по key, назначает
  // DefId, строит key->DefId и id->index. Повторный вызов без новых дефов
  // идемпотентен и не создаёт версию.
  void finalize();

  [[nodiscard]] bool finalized() const noexcept;

  // Borrowed view активной версии; валиден, пока жив store.
  [[nodiscard]] Registry view() const noexcept;

  // Borrowed view конкретной сохранённой версии. Неизвестная/отброшенная
  // версия даёт пустой Registry.
  [[nodiscard]] Registry view(RegistryVersion version) const noexcept;

  // Номер активной версии или kNoRegistryVersion.
  [[nodiscard]] RegistryVersion version() const noexcept;

  // Есть ли версия в истории store.
  [[nodiscard]] bool has_version(RegistryVersion version) const noexcept;

  // Сколько версий хранится (включая активную).
  [[nodiscard]] std::size_t history_size() const noexcept;

  // Атомарно заменяет активный набор на `next`. `next` обязан содержать
  // опубликованную версию; иначе замена отвергается, store не меняется, и
  // возвращается kNoRegistryVersion. При успехе возвращает новую версию.
  RegistryVersion replace(RegistryStore&& next);

  // Отбрасывает все версии, кроме активной. View отброшенных версий после
  // этого использовать нельзя.
  void clear_history();

  // Число дефов нужного вида / всего. Полезно загрузчику и тестам. Считает
  // активную версию (до первого finalize — 0).
  [[nodiscard]] std::size_t size(DefKind kind) const noexcept;
  [[nodiscard]] std::size_t size() const noexcept;

private:
  // Опубликованная неизменяемая версия набора.
  struct Committed {
    RegistryVersion version = kNoRegistryVersion;
    std::unique_ptr<Registry::Impl> impl; // owned by this store
  };

  [[nodiscard]] Registry::Impl* active_impl() noexcept;
  [[nodiscard]] const Registry::Impl* active_impl() const noexcept;

  // Переносит опубликованные версии `other` в историю этого store (с новыми
  // номерами) и делает последнюю активной; рабочий набор `other` переносится.
  void absorb(RegistryStore&& other) noexcept;

  // Старые версии впереди, активная — back(). Пусто = ещё ничего не
  // опубликовано.
  std::vector<Committed> history_;
  // Мутабельный набор до finalize(); через view() не виден.
  std::unique_ptr<Registry::Impl> working_;
  RegistryVersion next_version_ = 1;
};

} // namespace nd
