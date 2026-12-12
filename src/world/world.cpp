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

// T0.9 stub, переписан под контракт v0.1. Хранение чанков появится в M3.
struct World::Impl {};
struct SpatialIndex::Impl {};
struct PathSearch::Impl {};

World::~World() {
  delete impl;
}

World::World(World&& other) noexcept : impl(other.impl), size(other.size) {
  other.impl = nullptr;
  other.size = {};
}

World& World::operator=(World&& other) noexcept {
  if (this != &other) {
    delete impl;
    impl = other.impl;
    size = other.size;
    other.impl = nullptr;
    other.size = {};
  }
  return *this;
}

void register_world() {}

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

SpatialIndex::~SpatialIndex() {
  delete impl;
}

SpatialIndex::SpatialIndex(SpatialIndex&& other) noexcept : impl(other.impl) {
  other.impl = nullptr;
}

SpatialIndex& SpatialIndex::operator=(SpatialIndex&& other) noexcept {
  if (this != &other) {
    delete impl;
    impl = other.impl;
    other.impl = nullptr;
  }
  return *this;
}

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
  out.clear();
}

PathSearch::~PathSearch() {
  delete impl;
}

PathSearch::PathSearch(PathSearch&& other) noexcept
    : impl(other.impl), search_id(other.search_id), done(other.done) {
  other.impl = nullptr;
  other.search_id = kInvalidPathSearch;
  other.done = true;
}

PathSearch& PathSearch::operator=(PathSearch&& other) noexcept {
  if (this != &other) {
    delete impl;
    impl = other.impl;
    search_id = other.search_id;
    done = other.done;
    other.impl = nullptr;
    other.search_id = kInvalidPathSearch;
    other.done = true;
  }
  return *this;
}

PathResult PathSearch::step(std::uint32_t budget_nodes) {
  (void)budget_nodes;
  done = true;
  PathResult result;
  result.search_id = search_id;
  result.partial = false;
  return result;
}

} // namespace nd
