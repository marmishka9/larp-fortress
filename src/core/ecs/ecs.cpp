#include "ecs.hpp"

namespace nd::ecs {

namespace {

// EnTT 3.16 exposes alive(); other builds expose valid(). Accept either name
// so the module never hard-codes a single spelling (and never trips a
// deprecation warning under -Werror). The unused branch is discarded.
template <class Registry> bool registry_alive(const Registry& registry, EntityId entity) {
  if constexpr (requires { registry.alive(entity); }) {
    return registry.alive(entity);
  } else {
    return registry.valid(entity);
  }
}

} // namespace

EntityId Ecs::create() {
  const EntityId entity = registry_.create();
  ++live_;
  return entity;
}

void Ecs::destroy(EntityId entity) {
  // Идемпотентно: повторное уничтожение того же (уже мёртвого) дескриптора
  // не трогает пулы и не портит счётчик.
  if (!registry_alive(registry_, entity)) {
    return;
  }
  registry_.destroy(entity);
  if (live_ > 0) {
    --live_;
  }
}

bool Ecs::alive(EntityId entity) const noexcept {
  return registry_alive(registry_, entity);
}

void Ecs::clear() {
  registry_.clear();
  live_ = 0;
}

std::uint32_t entity_value(EntityId entity) noexcept {
  return static_cast<std::uint32_t>(entity);
}

EntityId entity_from_value(std::uint32_t value) noexcept {
  return static_cast<EntityId>(value);
}

} // namespace nd::ecs
