#include "world.hpp"

#include "tile/tile_grid.hpp"

namespace nd {

namespace {

// Возвращается для координат вне сетки: контракт отдаёт ссылку и не имеет
// канала ошибок, поэтому валидный Tile безопаснее падения в тике. Запись в
// этот тайл отбрасывается логически (значение общее для всех OOB-вызовов).
Tile& fallback_tile() noexcept {
  static Tile tile{};
  return tile;
}

const Tile& fallback_tile_const() noexcept {
  static const Tile tile{};
  return tile;
}

} // namespace

// Хранение чанков. `grid` владеет чанками; активные множества (fluid/temp/gas)
// и флаги (dirty/sleeping/has_entities) лежат внутри Chunk по контракту, так
// что второй копии нет.
struct World::Impl {
  TileGrid grid;
};

struct SpatialIndex::Impl {};
struct PathSearch::Impl {};

namespace {

// Ленивая инициализация: хранилище создаётся при первом обращении, а его
// размер синхронизируется с публичным World::size. Пустой World с size == 0
// остаётся пустым и не аллоцирует чанки до первого in-bounds доступа.
World::Impl* ensure_storage(World& world) {
  if (world.impl == nullptr) {
    world.impl = new World::Impl();
  }
  if (!world.impl->grid.matches(world.size)) {
    world.impl->grid.reset(world.size);
  }
  return world.impl;
}

} // namespace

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
  if (!in_bounds(p)) {
    return fallback_tile();
  }
  return ensure_storage(*this)->grid.at(p);
}

const Tile& World::at(Vec3i p) const {
  if (!in_bounds(p) || impl == nullptr || !impl->grid.matches(size)) {
    return fallback_tile_const();
  }
  return impl->grid.at(p);
}

Chunk* World::chunk(ChunkPos p) {
  return ensure_storage(*this)->grid.chunk(p);
}

bool World::in_bounds(Vec3i p) const {
  return p.x >= 0 && p.y >= 0 && p.z >= 0 && p.x < size.x && p.y < size.y && p.z < size.z;
}

void World::mark_dirty(Vec3i p) {
  if (!in_bounds(p)) {
    return;
  }
  ensure_storage(*this)->grid.mark_dirty(p);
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
