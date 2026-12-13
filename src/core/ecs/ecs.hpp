#pragma once

// ---------------------------------------------------------------------------
// src/core/ecs/ecs.hpp — тонкая обёртка над entt::registry (M1-ECS-01/02).
//
// Зона: src/core/ecs/** (AGENTS.md §2). Контракты — include/contracts/core.hpp,
// entities.hpp, sim.hpp (только типы; зона их не меняет).
//
// Зачем обёртка:
//   * единая точка create/destroy и учёта числа живых сущностей;
//   * доступ к горячим компонентам через dense-пулы EnTT (sparse set хранит
//     компоненты одного типа плотным массивом, поэтому проход по view идёт по
//     непрерывной памяти и не аллоцирует в цикле);
//   * стабильный, узкий API для систем, чтобы они не зависели от деталей EnTT.
//
// Горячие компоненты (плотные пулы EnTT):
//   * nd::Position — целый тайл (Vec3i) + подтайловое смещение (Vec2f);
//   * nd::Needs    — 8 байт, по одному на NeedKind (sim.hpp);
//   * nd::Mood     — пара int16 (stress/mood).
// Система пишет: ecs.for_each<nd::Position, nd::Needs, nd::Mood>(...).
//
// M1-ECS-02 добавляет три вещи, которых не хватало системам:
//   * group<Owned...>(entt::get<...>, entt::exclude<...>) и for_each_group<>() —
//     итерация по сортированной группе EnTT с детерминированным порядком;
//   * безопасное удаление во время итерации: destroy_deferred() +
//     flush_destroyed() и erase_if<>() (сбор → удаление, итератор не ломается);
//   * estimate_archetype<>()/count_matching<>() — оценка размера «архетипа»
//     (набора компонентов) по пулам, чтобы система могла выбрать, от какого
//     пула вести итерацию, и сверить её с бюджетом.
//
// Порядок view не гарантирован (EnTT может поменять лидирующий пул). Порядок
// owning-группы стабилен, пока набор участников не изменился. EntityId не
// хранится дольше сущности: EnTT сам ведёт версию; для долгоживущих структур
// используйте entity_value().
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include <entt/entt.hpp>

#include "contracts/core.hpp"
#include "contracts/entities.hpp"
#include "contracts/sim.hpp"

namespace nd::ecs {

// Дескриптор сущности — тот же entt::entity, что и в контракте core.hpp.
using EntityId = nd::EntityId;

// Оценка «архетипа» — комбинации компонентов, по которой идёт итерация.
//
// EnTT не хранит архетипы (компоненты лежат в sparse set), поэтому оценка
// считается по пулам:
//   * `matched`       — точное число сущностей, у которых есть ВСЕ компоненты
//     пака (один проход по view, O(matched));
//   * `smallest_pool` — размер самого маленького пула пака, то есть верхняя
//     оценка, которую view использует как лидирующий (`size_hint()`);
//   * `signature`     — FNV-1a по entt::type_hash компонентов; стабильна внутри
//     сборки и годится для логов/счётчиков, но не для сейвов и не между
//     компиляторами.
//
// `matched <= smallest_pool` всегда: разница — «дыры» (сущности с частью
// компонентов). Если разница велика, дешевле вести итерацию от другого пака.
struct ArchetypeEstimate {
  std::uint64_t signature = 0;
  std::size_t matched = 0;
  std::size_t smallest_pool = 0;
};

namespace detail {

// Размер view: у мульти-вида есть size_hint() (верхняя оценка), у одиночного —
// size() (точное число). Обе формы существуют не всегда, поэтому SFINAE.
template <class View> std::size_t view_size_hint(const View& view) noexcept {
  if constexpr (requires { view.size_hint(); }) {
    return view.size_hint();
  } else if constexpr (requires { view.size(); }) {
    return view.size();
  } else {
    return 0;
  }
}

inline constexpr std::uint64_t kFnvOffset = 1469598103934665603ull;
inline constexpr std::uint64_t kFnvPrime = 1099511628211ull;

constexpr std::uint64_t hash_mix(std::uint64_t hash, std::uint64_t value) noexcept {
  return (hash ^ value) * kFnvPrime;
}

} // namespace detail

// Сигнатура набора компонентов: FNV-1a по type_hash. Не стабильна между
// сборками — для логов/счётчиков, не для сейвов.
template <class... Components> constexpr std::uint64_t archetype_signature() noexcept {
  static_assert(sizeof...(Components) > 0, "archetype needs at least one component");
  std::uint64_t hash = detail::kFnvOffset;
  ((hash = detail::hash_mix(hash, entt::type_hash<Components>::value())), ...);
  return hash;
}

// Обёртка над entt::registry. Копирование запрещено: реестр — единственный
// владелец пулов. Перемещение разрешено (registry перемещаемый).
class Ecs {
public:
  using Registry = entt::registry;

  Ecs() = default;
  Ecs(const Ecs&) = delete;
  Ecs& operator=(const Ecs&) = delete;
  Ecs(Ecs&&) = default;
  Ecs& operator=(Ecs&&) = default;
  ~Ecs() = default;

  // Создаёт сущность. Счётчик size() ведётся только для create/destroy через
  // обёртку; сущности, созданные напрямую через registry(), в него не попадут.
  EntityId create();

  // Уничтожает сущность немедленно; идемпотентно (мёртвый дескриптор — no-op).
  // Внутри view/group each() используйте destroy_deferred()/erase_if(): прямое
  // удаление перемещает последний элемент пула и ломает итератор.
  void destroy(EntityId entity);

  // true, если EnTT считает дескриптор живым.
  bool alive(EntityId entity) const noexcept;

  // Число живых сущностей, созданных через обёртку.
  std::size_t size() const noexcept {
    return live_;
  }

  // Прямой доступ к реестру: для операций, не покрытых обёрткой
  // (ctx, group, on_construct и т.п.).
  Registry& registry() noexcept {
    return registry_;
  }
  const Registry& registry() const noexcept {
    return registry_;
  }

  // view< A, B >() — EnTT-вью по компонентам; плотные пулы, без аллокаций.
  template <class... Components> auto view() {
    static_assert(sizeof...(Components) > 0, "view needs at least one component");
    return registry_.view<Components...>();
  }

  template <class... Components> auto view() const {
    static_assert(sizeof...(Components) > 0, "view needs at least one component");
    return registry_.view<Components...>();
  }

  // Итерация по всем сущностям, у которых есть Components... .
  // Func получает (EntityId, Components&...) либо без EntityId — как в EnTT.
  template <class... Components, class Func> void for_each(Func&& fn) {
    static_assert(sizeof...(Components) > 0, "for_each needs at least one component");
    registry_.view<Components...>().each(std::forward<Func>(fn));
  }

  template <class... Components, class Func> void for_each(Func&& fn) const {
    static_assert(sizeof...(Components) > 0, "for_each needs at least one component");
    registry_.view<Components...>().each(std::forward<Func>(fn));
  }

  // --- Группы ------------------------------------------------------------
  // Формы те же, что у entt::registry::group:
  //   auto g = ecs.group<nd::Position, nd::Needs>();                  // owning
  //   auto g = ecs.group<nd::Position>(entt::get<nd::Needs>);         // partial
  //   auto g = ecs.group<nd::Position>(entt::get<nd::Needs>,
  //                                    entt::exclude<nd::Mood>);
  // Owned-пулы сортируются и хранят участников подряд, поэтому проход по
  // группе быстрее view и не зависит от того, какой пул оказался меньшим.
  // Цена: группа «занимает» owned-компоненты (второй owning-группой те же
  // пулы владеть нельзя, sort() по ним запрещён).
  template <class... Owned> auto group() {
    static_assert(sizeof...(Owned) > 0, "group needs at least one owned component");
    return registry_.group<Owned...>();
  }

  template <class... Owned, class... Get> auto group(entt::get_t<Get...> get) {
    static_assert(sizeof...(Owned) + sizeof...(Get) > 0, "group needs at least one component");
    return registry_.group<Owned...>(get);
  }

  template <class... Owned, class... Get, class... Exclude>
  auto group(entt::get_t<Get...> get, entt::exclude_t<Exclude...> exclude) {
    static_assert(sizeof...(Owned) + sizeof...(Get) > 0, "group needs at least one component");
    return registry_.group<Owned...>(get, exclude);
  }

  // Итерация по owning-группе без ручного создания: группа кешируется внутри
  // реестра, повторный вызов почти бесплатен. Для get/exclude используйте
  // group(...).each(...).
  template <class... Owned, class Func> void for_each_group(Func&& fn) {
    static_assert(sizeof...(Owned) > 0, "for_each_group needs at least one component");
    registry_.group<Owned...>().each(std::forward<Func>(fn));
  }

  // --- Оценка архетипа ---------------------------------------------------
  // Точное число сущностей со всеми перечисленными компонентами.
  template <class... Components> std::size_t count_matching() const {
    return estimate_archetype<Components...>().matched;
  }

  // Один проход по view: точное число совпадений + верхняя оценка по пулам.
  template <class... Components> ArchetypeEstimate estimate_archetype() const {
    static_assert(sizeof...(Components) > 0, "estimate_archetype needs at least one component");
    ArchetypeEstimate estimate;
    estimate.signature = archetype_signature<Components...>();
    const auto components_view = registry_.view<Components...>();
    estimate.smallest_pool = detail::view_size_hint(components_view);
    for (const EntityId entity : components_view) {
      (void)entity;
      ++estimate.matched;
    }
    return estimate;
  }

  // --- Безопасное удаление ----------------------------------------------
  // EnTT держит компоненты в sparse set: destroy() перемещает последний
  // элемент пула в освободившуюся ячейку и уменьшает размер, поэтому вызов
  // destroy() внутри view/group each() оставляет итератор за концом пула.
  // Очередь отложенного удаления копит дескрипторы и уничтожает их после
  // прохода: безопасно, без аллокаций в цикле (растёт только вектор очереди).
  void destroy_deferred(EntityId entity);

  // Уничтожает накопленное и очищает очередь. Возвращает число реально
  // удалённых сущностей: уже мёртвые/продублированные дескрипторы
  // пропускаются. Вызывать один раз в конце прохода (или в конце тика).
  std::size_t flush_destroyed();

  // Сколько дескрипторов ждёт flush (включая уже мёртвые).
  std::size_t pending_destroy() const noexcept {
    return pending_.size();
  }

  // Удаляет все сущности из view<Components...>, для которых предикат
  // bool(EntityId, Components&...) вернул true, и возвращает их число.
  // Сначала собирает, потом удаляет: итерация и удаление не пересекаются.
  template <class... Components, class Pred> std::size_t erase_if(Pred&& pred) {
    static_assert(sizeof...(Components) > 0, "erase_if needs at least one component");
    auto components_view = registry_.view<Components...>();
    std::vector<EntityId> doomed;
    doomed.reserve(detail::view_size_hint(components_view));
    for (const EntityId entity : components_view) {
      if (pred(entity, registry_.get<Components>(entity)...)) {
        doomed.push_back(entity);
      }
    }
    for (const EntityId entity : doomed) {
      destroy(entity);
    }
    return doomed.size();
  }

  // Тонкие обёртки над реестром: emplace/get/try_get.
  template <class Component, class... Args> Component& emplace(EntityId entity, Args&&... args) {
    return registry_.emplace<Component>(entity, std::forward<Args>(args)...);
  }

  template <class Component> Component& get(EntityId entity) {
    return registry_.get<Component>(entity);
  }

  template <class Component> const Component& get(EntityId entity) const {
    return registry_.get<Component>(entity);
  }

  template <class Component> Component* try_get(EntityId entity) noexcept {
    return registry_.try_get<Component>(entity);
  }

  template <class Component> const Component* try_get(EntityId entity) const noexcept {
    return registry_.try_get<Component>(entity);
  }

  // Уничтожает все сущности и сбрасывает пулы; size() становится 0.
  // Очередь отложенного удаления тоже очищается (уничтожать уже нечего).
  void clear();

private:
  Registry registry_{};
  std::size_t live_ = 0;
  // Дескрипторы, ждущие flush_destroyed(). Вектор, а не deque: проход один,
  // push_back амортизирован; reserve() не делаем, чтобы не платить за всех.
  std::vector<EntityId> pending_{};
};

// Синоним для читаемости в системах: EcsWorld == Ecs.
using EcsWorld = Ecs;

// Названия горячих компонентов ECS. Типы — из контрактов, без дублирования.
using PositionComponent = nd::Position;
using NeedsComponent = nd::Needs;
using MoodComponent = nd::Mood;

// Сырое числовое значение дескриптора: для сохранений/путей, где EntityId
// нельзя держать долго. Перед использованием проверяйте registry-валидность.
std::uint32_t entity_value(EntityId entity) noexcept;
EntityId entity_from_value(std::uint32_t value) noexcept;

} // namespace nd::ecs
