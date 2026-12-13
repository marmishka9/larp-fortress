#include "registry_store.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace nd {

namespace data_registry_detail {

// Прозрачный компаратор: boundary-lookup по std::string_view без аллокаций.
struct StringLess {
  using is_transparent = void;

  bool operator()(std::string_view lhs, std::string_view rhs) const noexcept {
    return lhs < rhs;
  }
};

using StringMap = std::map<std::string, DefId, StringLess>;

// Type-erased часть таблицы: индексы и lookup, без знания конкретного Def.
struct DefTableBase {
  StringMap by_full_key;                  // "material:steel" -> DefId
  StringMap by_name;                      // "steel"          -> DefId
  std::vector<std::uint32_t> id_to_index; // [DefId] -> sorted index
  std::vector<const void*> by_index;      // sorted index -> const Def*

  [[nodiscard]] std::size_t count() const noexcept {
    return by_index.size();
  }

  void reset_indices() noexcept {
    by_full_key.clear();
    by_name.clear();
    id_to_index.clear();
    by_index.clear();
  }

  [[nodiscard]] const void* at(DefId id) const noexcept {
    if (id == kInvalidDef || static_cast<std::size_t>(id) >= id_to_index.size()) {
      return nullptr;
    }
    const std::uint32_t index = id_to_index[id];
    if (static_cast<std::size_t>(index) >= by_index.size()) {
      return nullptr;
    }
    return by_index[index];
  }

  [[nodiscard]] DefId find_full(std::string_view key) const noexcept {
    const auto it = by_full_key.find(key);
    return it == by_full_key.end() ? kInvalidDef : it->second;
  }

  [[nodiscard]] DefId find_name(std::string_view name) const noexcept {
    const auto it = by_name.find(name);
    return it == by_name.end() ? kInvalidDef : it->second;
  }
};

// Одна таблица на один DefKind. DefId 0 зарезервирован, поэтому после
// сортировки id = sorted_index + 1.
template <typename Def> struct DefTable final : DefTableBase {
  std::vector<Def> defs;

  void finalize() {
    // DefId — uint16, 0 = none: не больше 65535 дефов на один DefKind.
    // Нарушение — ошибка контента/загрузчика; view остаётся пустым, а не
    // отдаёт обрезанные id.
    if (defs.size() > 0xFFFFu) {
      reset_indices();
      return;
    }

    std::stable_sort(defs.begin(), defs.end(),
                     [](const Def& lhs, const Def& rhs) { return lhs.key < rhs.key; });

    reset_indices();
    by_index.reserve(defs.size());
    id_to_index.assign(defs.size() + 1, 0);

    for (std::size_t index = 0; index < defs.size(); ++index) {
      Def& def = defs[index];
      const auto id = static_cast<DefId>(index + 1);
      def.id = static_cast<decltype(def.id)>(id);

      id_to_index[id] = static_cast<std::uint32_t>(index);
      by_index.push_back(&def);

      by_full_key.emplace(def.key, id);

      // "material:steel" -> bare name "steel" for find(kind, name).
      const std::string_view full = def.key;
      const auto colon = full.rfind(':');
      const std::string_view name = colon == std::string_view::npos ? full : full.substr(colon + 1);
      by_name.emplace(std::string{name}, id);
    }
  }
};

template <typename Def> void store_add(std::unique_ptr<Registry::Impl>& impl, Def def);

template <typename Def>
[[nodiscard]] const Def* typed_at(const Registry::Impl* impl, DefKind kind, DefId id) noexcept;

} // namespace data_registry_detail

// Состояние, которым владеет RegistryStore. Порядок таблиц в tuple обязан
// совпадать с порядком DefKind (Material..Plant); table_slots строится из него
// один раз в конструкторе, поэтому runtime-доступ по DefKind — O(1).
struct Registry::Impl {
  std::tuple<
      data_registry_detail::DefTable<MaterialDef>, data_registry_detail::DefTable<ItemDef>,
      data_registry_detail::DefTable<CreatureDef>, data_registry_detail::DefTable<RecipeDef>,
      data_registry_detail::DefTable<MachineDef>, data_registry_detail::DefTable<FactionDef>,
      data_registry_detail::DefTable<BodyPlanDef>, data_registry_detail::DefTable<ConditionDef>,
      data_registry_detail::DefTable<ThoughtDef>, data_registry_detail::DefTable<SkillDef>,
      data_registry_detail::DefTable<FluidDef>, data_registry_detail::DefTable<GasDef>,
      data_registry_detail::DefTable<ToolDef>, data_registry_detail::DefTable<EventDef>,
      data_registry_detail::DefTable<SyndromeDef>, data_registry_detail::DefTable<InteractionDef>,
      data_registry_detail::DefTable<PlantDef>>
      tables;

  std::array<data_registry_detail::DefTableBase*, static_cast<std::size_t>(DefKind::Count)>
      table_slots{};

  bool finalized = false;

  Impl() {
    std::size_t index = 0;
    std::apply([this, &index](auto&... current) { ((table_slots[index++] = &current), ...); },
               tables);
    assert(index == table_slots.size());
  }

  [[nodiscard]] data_registry_detail::DefTableBase& table(DefKind kind) noexcept {
    assert(is_valid_def_kind(kind));
    return *table_slots[static_cast<std::size_t>(kind)];
  }

  [[nodiscard]] const data_registry_detail::DefTableBase& table(DefKind kind) const noexcept {
    assert(is_valid_def_kind(kind));
    return *table_slots[static_cast<std::size_t>(kind)];
  }

  template <typename Fn> void for_each_table(Fn fn) {
    std::apply(
        [&fn](auto&... current) {
          (fn(static_cast<data_registry_detail::DefTableBase&>(current)), ...);
        },
        tables);
  }

  template <typename Def> void add(Def def) {
    // Индексы/указатели построены поверх векторов: добавление после finalize
    // их инвалидирует, поэтому view честно пуст до следующего finalize().
    if (finalized) {
      for_each_table([](data_registry_detail::DefTableBase& current) { current.reset_indices(); });
      finalized = false;
    }
    std::get<data_registry_detail::DefTable<Def>>(tables).defs.push_back(std::move(def));
  }

  void finalize_all() {
    std::apply([](auto&... current) { (current.finalize(), ...); }, tables);
    finalized = true;
  }

  // Интернирование тегов — зона M2-TAGS-01 (src/data/tags/**); в этом view
  // карты тегов пока нет, поэтому корректный ответ — «нет такого тега».
  [[nodiscard]] const TagId* tag(std::string_view /*key*/) const noexcept {
    return nullptr;
  }
};

namespace data_registry_detail {

template <typename Def> void store_add(std::unique_ptr<Registry::Impl>& impl, Def def) {
  if (impl == nullptr) {
    impl = std::make_unique<Registry::Impl>();
  }
  impl->add(std::move(def));
}

template <typename Def>
[[nodiscard]] const Def* typed_at(const Registry::Impl* impl, DefKind kind, DefId id) noexcept {
  if (impl == nullptr) {
    return nullptr;
  }
  return static_cast<const Def*>(impl->table(kind).at(id));
}

} // namespace data_registry_detail

RegistryStore::RegistryStore() = default;

RegistryStore::~RegistryStore() = default;

RegistryStore::RegistryStore(RegistryStore&&) noexcept = default;

RegistryStore& RegistryStore::operator=(RegistryStore&& other) noexcept {
  if (this == &other) {
    return *this;
  }

  // Незавершённый рабочий набор этого store отбрасывается: активным станет
  // набор из `other`, а всё опубликованное уходит в историю.
  working_.reset();

  if (other.history_.empty() && other.working_ == nullptr) {
    history_.clear();
    other.next_version_ = 1;
    return *this;
  }

  absorb(std::move(other));
  return *this;
}

void RegistryStore::add_material(MaterialDef def) {
  data_registry_detail::store_add(working_, std::move(def));
}
void RegistryStore::add_item(ItemDef def) {
  data_registry_detail::store_add(working_, std::move(def));
}
void RegistryStore::add_creature(CreatureDef def) {
  data_registry_detail::store_add(working_, std::move(def));
}
void RegistryStore::add_recipe(RecipeDef def) {
  data_registry_detail::store_add(working_, std::move(def));
}
void RegistryStore::add_machine(MachineDef def) {
  data_registry_detail::store_add(working_, std::move(def));
}
void RegistryStore::add_faction(FactionDef def) {
  data_registry_detail::store_add(working_, std::move(def));
}
void RegistryStore::add_body_plan(BodyPlanDef def) {
  data_registry_detail::store_add(working_, std::move(def));
}
void RegistryStore::add_condition(ConditionDef def) {
  data_registry_detail::store_add(working_, std::move(def));
}
void RegistryStore::add_thought(ThoughtDef def) {
  data_registry_detail::store_add(working_, std::move(def));
}
void RegistryStore::add_skill(SkillDef def) {
  data_registry_detail::store_add(working_, std::move(def));
}
void RegistryStore::add_fluid(FluidDef def) {
  data_registry_detail::store_add(working_, std::move(def));
}
void RegistryStore::add_gas(GasDef def) {
  data_registry_detail::store_add(working_, std::move(def));
}
void RegistryStore::add_tool(ToolDef def) {
  data_registry_detail::store_add(working_, std::move(def));
}
void RegistryStore::add_event(EventDef def) {
  data_registry_detail::store_add(working_, std::move(def));
}
void RegistryStore::add_syndrome(SyndromeDef def) {
  data_registry_detail::store_add(working_, std::move(def));
}
void RegistryStore::add_interaction(InteractionDef def) {
  data_registry_detail::store_add(working_, std::move(def));
}
void RegistryStore::add_plant(PlantDef def) {
  data_registry_detail::store_add(working_, std::move(def));
}

void RegistryStore::finalize() {
  if (working_ != nullptr) {
    // Публикуем рабочий набор как новую неизменяемую версию. Импл не
    // копируется: активным становится он же, а прежняя версия остаётся в
    // истории, поэтому старые view и указатели на дефы живы.
    working_->finalize_all();
    Committed committed;
    committed.version = next_version_++;
    committed.impl = std::move(working_);
    history_.push_back(std::move(committed));
    return;
  }

  // Повторный finalize без новых дефов: пересобираем индексы активной версии
  // на месте. Сортировка уже отсортированного вектора не меняет адреса дефов,
  // поэтому DefId и view стабильны.
  if (!history_.empty()) {
    history_.back().impl->finalize_all();
  }
}

bool RegistryStore::finalized() const noexcept {
  return !history_.empty() && history_.back().impl->finalized;
}

Registry::Impl* RegistryStore::active_impl() noexcept {
  return history_.empty() ? nullptr : history_.back().impl.get();
}

const Registry::Impl* RegistryStore::active_impl() const noexcept {
  return history_.empty() ? nullptr : history_.back().impl.get();
}

Registry RegistryStore::view() const noexcept {
  return Registry(active_impl());
}

Registry RegistryStore::view(RegistryVersion version) const noexcept {
  for (const Committed& committed : history_) {
    if (committed.version == version) {
      return Registry(committed.impl.get());
    }
  }
  return Registry();
}

RegistryVersion RegistryStore::version() const noexcept {
  return history_.empty() ? kNoRegistryVersion : history_.back().version;
}

bool RegistryStore::has_version(RegistryVersion version) const noexcept {
  if (version == kNoRegistryVersion) {
    return false;
  }
  for (const Committed& committed : history_) {
    if (committed.version == version) {
      return true;
    }
  }
  return false;
}

std::size_t RegistryStore::history_size() const noexcept {
  return history_.size();
}

RegistryVersion RegistryStore::replace(RegistryStore&& next) {
  // Атомарность: нефинализированный набор (или замена store самим собой) не
  // заменяет текущий и не трогает ни историю, ни рабочий набор этого store.
  if (&next == this || next.history_.empty()) {
    return kNoRegistryVersion;
  }

  working_.reset();
  next.working_.reset(); // недоделанный набор замены не применяем
  absorb(std::move(next));
  return version();
}

void RegistryStore::clear_history() {
  if (history_.size() <= 1) {
    return;
  }
  Committed keep = std::move(history_.back());
  history_.clear();
  history_.push_back(std::move(keep));
}

void RegistryStore::absorb(RegistryStore&& other) noexcept {
  // Прежние версии этого store остаются: так view, взятые до замены, живы.
  history_.reserve(history_.size() + other.history_.size());
  for (Committed& committed : other.history_) {
    committed.version = next_version_++;
    history_.push_back(std::move(committed));
  }
  other.history_.clear();

  if (other.working_ != nullptr) {
    working_ = std::move(other.working_);
  }
  other.working_.reset();
  other.next_version_ = 1;
}

std::size_t RegistryStore::size(DefKind kind) const noexcept {
  const Registry::Impl* impl = active_impl();
  if (impl == nullptr || !is_valid_def_kind(kind)) {
    return 0;
  }
  return impl->table(kind).count();
}

std::size_t RegistryStore::size() const noexcept {
  const Registry::Impl* impl = active_impl();
  if (impl == nullptr) {
    return 0;
  }
  std::size_t total = 0;
  for (const data_registry_detail::DefTableBase* table : impl->table_slots) {
    total += table->count();
  }
  return total;
}

// ---------------------------------------------------------------------------
// Registry view (borrowed, delegating into Registry::Impl).
// ---------------------------------------------------------------------------

const MaterialDef* Registry::material(DefId id) const {
  return data_registry_detail::typed_at<MaterialDef>(impl_, DefKind::Material, id);
}
const ItemDef* Registry::item(DefId id) const {
  return data_registry_detail::typed_at<ItemDef>(impl_, DefKind::Item, id);
}
const CreatureDef* Registry::creature(DefId id) const {
  return data_registry_detail::typed_at<CreatureDef>(impl_, DefKind::Creature, id);
}
const RecipeDef* Registry::recipe(DefId id) const {
  return data_registry_detail::typed_at<RecipeDef>(impl_, DefKind::Recipe, id);
}
const MachineDef* Registry::machine(DefId id) const {
  return data_registry_detail::typed_at<MachineDef>(impl_, DefKind::Machine, id);
}
const FactionDef* Registry::faction(DefId id) const {
  return data_registry_detail::typed_at<FactionDef>(impl_, DefKind::Faction, id);
}
const BodyPlanDef* Registry::body_plan(BodyPlanId id) const {
  return data_registry_detail::typed_at<BodyPlanDef>(impl_, DefKind::BodyPlan, id);
}
const ConditionDef* Registry::condition(DefId id) const {
  return data_registry_detail::typed_at<ConditionDef>(impl_, DefKind::Condition, id);
}
const ThoughtDef* Registry::thought(DefId id) const {
  return data_registry_detail::typed_at<ThoughtDef>(impl_, DefKind::Thought, id);
}
const SkillDef* Registry::skill(SkillId id) const {
  return data_registry_detail::typed_at<SkillDef>(impl_, DefKind::Skill, id);
}
const FluidDef* Registry::fluid(DefId id) const {
  return data_registry_detail::typed_at<FluidDef>(impl_, DefKind::Fluid, id);
}
const GasDef* Registry::gas(DefId id) const {
  return data_registry_detail::typed_at<GasDef>(impl_, DefKind::Gas, id);
}
const ToolDef* Registry::tool(DefId id) const {
  return data_registry_detail::typed_at<ToolDef>(impl_, DefKind::Tool, id);
}
const EventDef* Registry::event(DefId id) const {
  return data_registry_detail::typed_at<EventDef>(impl_, DefKind::Event, id);
}
const SyndromeDef* Registry::syndrome(DefId id) const {
  return data_registry_detail::typed_at<SyndromeDef>(impl_, DefKind::Syndrome, id);
}
const InteractionDef* Registry::interaction(DefId id) const {
  return data_registry_detail::typed_at<InteractionDef>(impl_, DefKind::Interaction, id);
}
const PlantDef* Registry::plant(DefId id) const {
  return data_registry_detail::typed_at<PlantDef>(impl_, DefKind::Plant, id);
}

const TagId* Registry::tag(std::string_view key) const {
  return impl_ == nullptr ? nullptr : impl_->tag(key);
}

std::optional<DefRef> Registry::def(DefKind kind, DefId id) const {
  if (impl_ == nullptr || !is_valid_def_kind(kind)) {
    return std::nullopt;
  }
  const void* ptr = impl_->table(kind).at(id);
  if (ptr == nullptr) {
    return std::nullopt;
  }

  switch (kind) {
  case DefKind::Material:
    return DefRef{static_cast<const MaterialDef*>(ptr)};
  case DefKind::Item:
    return DefRef{static_cast<const ItemDef*>(ptr)};
  case DefKind::Creature:
    return DefRef{static_cast<const CreatureDef*>(ptr)};
  case DefKind::Recipe:
    return DefRef{static_cast<const RecipeDef*>(ptr)};
  case DefKind::Machine:
    return DefRef{static_cast<const MachineDef*>(ptr)};
  case DefKind::Faction:
    return DefRef{static_cast<const FactionDef*>(ptr)};
  case DefKind::BodyPlan:
    return DefRef{static_cast<const BodyPlanDef*>(ptr)};
  case DefKind::Condition:
    return DefRef{static_cast<const ConditionDef*>(ptr)};
  case DefKind::Thought:
    return DefRef{static_cast<const ThoughtDef*>(ptr)};
  case DefKind::Skill:
    return DefRef{static_cast<const SkillDef*>(ptr)};
  case DefKind::Fluid:
    return DefRef{static_cast<const FluidDef*>(ptr)};
  case DefKind::Gas:
    return DefRef{static_cast<const GasDef*>(ptr)};
  case DefKind::Tool:
    return DefRef{static_cast<const ToolDef*>(ptr)};
  case DefKind::Event:
    return DefRef{static_cast<const EventDef*>(ptr)};
  case DefKind::Syndrome:
    return DefRef{static_cast<const SyndromeDef*>(ptr)};
  case DefKind::Interaction:
    return DefRef{static_cast<const InteractionDef*>(ptr)};
  case DefKind::Plant:
    return DefRef{static_cast<const PlantDef*>(ptr)};
  case DefKind::Count:
    break;
  }
  return std::nullopt;
}

DefId Registry::find(std::string_view key) const {
  if (impl_ == nullptr || key.empty()) {
    return kInvalidDef;
  }
  const auto colon = key.find(':');
  if (colon == std::string_view::npos) {
    return kInvalidDef;
  }
  const std::string_view prefix = key.substr(0, colon);
  for (std::size_t index = 0; index < static_cast<std::size_t>(DefKind::Count); ++index) {
    const auto kind = static_cast<DefKind>(index);
    if (prefix == def_kind_prefix(kind)) {
      return impl_->table(kind).find_full(key);
    }
  }
  return kInvalidDef;
}

DefId Registry::find(DefKind kind, std::string_view name) const {
  if (impl_ == nullptr || !is_valid_def_kind(kind) || name.empty()) {
    return kInvalidDef;
  }
  const auto colon = name.find(':');
  if (colon == std::string_view::npos) {
    return impl_->table(kind).find_name(name);
  }
  // Полный ключ чужого вида в этот namespace не попадает.
  if (name.substr(0, colon) != def_kind_prefix(kind)) {
    return kInvalidDef;
  }
  return impl_->table(kind).find_full(name);
}

} // namespace nd
