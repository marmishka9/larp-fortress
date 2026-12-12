#pragma once

// ---------------------------------------------------------------------------
// src/core/ecs/ecs.hpp — тонкая обёртка над entt::registry (M1-ECS-01).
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
// Порядок view не гарантирован. EntityId не хранится дольше сущности: EnTT
// сам ведёт версию; для долгоживущих структур используйте entity_value().
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <utility>

#include <entt/entt.hpp>

#include "contracts/core.hpp"
#include "contracts/entities.hpp"
#include "contracts/sim.hpp"

namespace nd::ecs {

// Дескриптор сущности — тот же entt::entity, что и в контракте core.hpp.
using EntityId = nd::EntityId;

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
  void clear();

private:
  Registry registry_{};
  std::size_t live_ = 0;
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
