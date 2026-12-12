#include "world.hpp"

namespace nd {

namespace {

// Контракт возвращает ссылку, поэтому до появления хранения чанков отдаём
// валидный нулевой Tile вместо падения.
Tile& fallback_tile() {
  static Tile tile{};
  return tile;
}

const Tile& fallback_tile_const() {
  static const Tile tile{};
  return tile;
}

} // namespace

void register_world() {
  // TODO(T0.9): хранение чанков и активных множеств (жидкости, температура,
  // газ) появится в M1.
}

Tile& World::at(Vec3i p) {
  (void)p;
  return fallback_tile();
}

const Tile& World::at(Vec3i p) const {
  (void)p;
  return fallback_tile_const();
}

Chunk* World::chunk(ChunkPos p) {
  (void)p;
  return nullptr;
}

bool World::in_bounds(Vec3i p) const {
  return p.x >= 0 && p.y >= 0 && p.z >= 0 && p.x < size.x && p.y < size.y && p.z < size.z;
}

void World::mark_dirty(Vec3i p) {
  (void)p;
}

// --- SpatialIndex ----------------------------------------------------------
// TODO(T0.9): сетка/дерево для запросов по радиусу появится в M1.

void SpatialIndex::insert(EntityId e, Vec3i p) {
  (void)e;
  (void)p;
}

void SpatialIndex::update(EntityId e, Vec3i p) {
  (void)e;
  (void)p;
}

void SpatialIndex::remove(EntityId e) {
  (void)e;
}

void SpatialIndex::query_radius(Vec3i center, float radius, std::vector<EntityId>& out) const {
  (void)center;
  (void)radius;
  (void)out;
}

} // namespace nd
