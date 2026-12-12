#include "spike_core.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

namespace nd::spike {

namespace {

std::uint8_t decay(std::uint8_t value) noexcept {
  return value == 0 ? 0 : static_cast<std::uint8_t>(value - 1u);
}

bool same_tile(Vec3i a, Vec3i b) noexcept {
  return a.x == b.x && a.y == b.y && a.z == b.z;
}

} // namespace

bool World::in_bounds(Vec3i tile) noexcept {
  return tile.x >= 0 && tile.x < kGridSize && tile.y >= 0 && tile.y < kGridSize && tile.z >= 0 &&
         tile.z < kGridSize;
}

int World::index_of(Vec3i tile) noexcept {
  return (static_cast<int>(tile.z) * kGridSize + static_cast<int>(tile.y)) * kGridSize +
         static_cast<int>(tile.x);
}

const Tile& World::tile_at(Vec3i tile) const noexcept {
  static const Tile kEmpty{};
  if (!in_bounds(tile)) {
    return kEmpty;
  }
  return tiles_[static_cast<std::size_t>(index_of(tile))];
}

World::World(std::uint64_t seed) {
  seed_ = seed;
  rng_ = seed_from_u64(seed);

  // Пол: один слой твёрдых тайлов. Материал (1..3) зависит от seed, поэтому
  // сохранения и кадры двух разных seed различаются уже на старте.
  for (int y = 0; y < kGridSize; ++y) {
    for (int x = 0; x < kGridSize; ++x) {
      Tile tile;
      tile.type = TileType::Solid;
      tile.material = static_cast<std::uint8_t>(1 + rng_.range(0, 2));
      const Vec3i at{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y), kFloorZ};
      tiles_[static_cast<std::size_t>(index_of(at))] = tile;
    }
  }

  // Три жителя над полом. Разнесены по диагонали, чтобы их '@' были видны
  // в кадре и не перекрывали друг друга.
  for (int i = 0; i < kEntityCount; ++i) {
    const EntityId id = ecs_.create();
    ids_[static_cast<std::size_t>(i)] = id;

    Position position{};
    position.tile.x = static_cast<std::int16_t>(3 + 2 * i);
    position.tile.y = static_cast<std::int16_t>(3 + 2 * i);
    position.tile.z = static_cast<std::int16_t>(kFloorZ + 1);
    ecs_.emplace<Position>(id, position);

    Needs needs{};
    needs.hunger = static_cast<std::uint8_t>(180 + rng_.range(0, 40));
    needs.thirst = static_cast<std::uint8_t>(190 + rng_.range(0, 30));
    needs.sleep = static_cast<std::uint8_t>(200 + rng_.range(0, 20));
    needs.comfort = 255;
    needs.hygiene = 255;
    needs.social = static_cast<std::uint8_t>(210 + rng_.range(0, 20));
    needs.fun = static_cast<std::uint8_t>(200 + rng_.range(0, 30));
    needs.safety = 255;
    ecs_.emplace<Needs>(id, needs);

    Mood mood{};
    mood.stress = static_cast<std::int16_t>(rng_.range(0, 20));
    mood.mood = static_cast<std::int16_t>(rng_.range(-20, 20));
    ecs_.emplace<Mood>(id, mood);
  }
}

bool World::dig(Vec3i tile) noexcept {
  if (!in_bounds(tile)) {
    return false;
  }
  Tile& target = tiles_[static_cast<std::size_t>(index_of(tile))];
  if (target.type == TileType::Empty) {
    return false;
  }
  target.type = TileType::Empty;
  target.material = 0;
  return true;
}

void World::step(Tick ticks) {
  for (Tick i = 0; i < ticks; ++i) {
    tick_once();
  }
}

void World::tick_once() {
  nd::advance(clock_, 1);

  // Ходьба раз в 5 тиков; порядок сущностей фиксирован ids_, поэтому RNG
  // потребляется детерминированно и не зависит от порядка view EnTT.
  const bool move = (clock_.tick % 5u) == 0u;

  for (std::size_t i = 0; i < static_cast<std::size_t>(kEntityCount); ++i) {
    const EntityId id = ids_[i];
    Position& position = ecs_.get<Position>(id);
    Needs& needs = ecs_.get<Needs>(id);
    Mood& mood = ecs_.get<Mood>(id);

    needs.hunger = decay(needs.hunger);
    needs.thirst = decay(needs.thirst);
    needs.sleep = decay(needs.sleep);
    needs.comfort = decay(needs.comfort);
    needs.hygiene = decay(needs.hygiene);
    needs.social = decay(needs.social);
    needs.fun = decay(needs.fun);
    needs.safety = decay(needs.safety);

    if (move) {
      const int next_x = std::clamp(static_cast<int>(position.tile.x) + rng_.range(-1, 1),
                                    static_cast<int>(kRoamMin), static_cast<int>(kRoamMax));
      const int next_y = std::clamp(static_cast<int>(position.tile.y) + rng_.range(-1, 1),
                                    static_cast<int>(kRoamMin), static_cast<int>(kRoamMax));
      position.tile.x = static_cast<std::int16_t>(next_x);
      position.tile.y = static_cast<std::int16_t>(next_y);
      mood.mood = static_cast<std::int16_t>(
          std::clamp(static_cast<int>(mood.mood) + rng_.range(-1, 1), -100, 100));
      mood.stress = static_cast<std::int16_t>(
          std::clamp(static_cast<int>(mood.stress) + rng_.range(0, 1), 0, 100));
    }
  }
}

std::array<EntitySnapshot, kEntityCount> World::entity_snapshots() const {
  std::array<EntitySnapshot, kEntityCount> snapshots{};
  for (std::size_t i = 0; i < static_cast<std::size_t>(kEntityCount); ++i) {
    const EntityId id = ids_[i];
    snapshots[i].tile = ecs_.get<Position>(id).tile;
    snapshots[i].needs = ecs_.get<Needs>(id);
    snapshots[i].mood = ecs_.get<Mood>(id);
  }
  return snapshots;
}

std::string World::frame() const {
  std::array<Vec3i, kEntityCount> entity_tiles{};
  for (std::size_t i = 0; i < static_cast<std::size_t>(kEntityCount); ++i) {
    entity_tiles[i] = ecs_.get<Position>(ids_[i]).tile;
  }

  std::string out;
  out.reserve(static_cast<std::size_t>((kGridSize + 1) * kGridSize));

  // Вид сверху: для каждой колонки берём самый верхний объект. Приоритет у
  // сущности ('@'), затем твёрдый тайл ('#'), иначе пусто ('.').
  for (int y = 0; y < kGridSize; ++y) {
    for (int x = 0; x < kGridSize; ++x) {
      char glyph = '.';
      for (int z = kGridSize - 1; z >= 0; --z) {
        const Vec3i column{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                           static_cast<std::int16_t>(z)};

        bool entity_here = false;
        for (const Vec3i& entity_tile : entity_tiles) {
          entity_here = entity_here || same_tile(entity_tile, column);
        }
        if (entity_here) {
          glyph = '@';
          break;
        }
        if (tile_at(column).type != TileType::Empty) {
          glyph = '#';
          break;
        }
      }
      out.push_back(glyph);
    }
    out.push_back('\n');
  }
  return out;
}

bool World::save(const std::string& path) const {
  Archive archive;
  archive.writing = true;

  std::array<char, kSaveMagic.size()> magic = kSaveMagic;
  archive.bytes(magic.data(), magic.size());

  std::uint32_t endian_tag = kArchiveEndianTag;
  archive.field(endian_tag);

  std::uint32_t version = kSaveVersion;
  archive.field(version);

  std::uint32_t grid_size = static_cast<std::uint32_t>(kGridSize);
  archive.field(grid_size);

  std::uint32_t tile_count = static_cast<std::uint32_t>(kTileCount);
  archive.field(tile_count);

  std::uint64_t seed = seed_;
  archive.field(seed);

  std::uint64_t tick = clock_.tick;
  archive.field(tick);
  std::uint32_t tick_in_day = clock_.tick_in_day;
  archive.field(tick_in_day);
  std::uint32_t day = clock_.day;
  archive.field(day);
  std::uint32_t month = clock_.month;
  archive.field(month);
  std::uint32_t year = clock_.year;
  archive.field(year);

  std::uint64_t rng_state = rng_.state;
  archive.field(rng_state);

  std::uint32_t entity_count = static_cast<std::uint32_t>(kEntityCount);
  archive.field(entity_count);

  const Tile* tile_data = tiles_.data();
  archive.bytes(const_cast<Tile*>(tile_data), sizeof(Tile) * static_cast<std::size_t>(kTileCount));

  for (std::size_t i = 0; i < static_cast<std::size_t>(kEntityCount); ++i) {
    const EntityId id = ids_[i];
    Vec3i tile = ecs_.get<Position>(id).tile;
    archive.field(tile);

    Needs needs = ecs_.get<Needs>(id);
    archive.bytes(&needs, sizeof(Needs));

    Mood mood = ecs_.get<Mood>(id);
    archive.bytes(&mood, sizeof(Mood));
  }

  if (!archive.ok()) {
    return false;
  }

  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out) {
    return false;
  }
  out.write(reinterpret_cast<const char*>(archive.storage.data()),
            static_cast<std::streamsize>(archive.storage.size()));
  return static_cast<bool>(out);
}

bool World::load(const std::string& path) {
  std::ifstream in(path, std::ios::binary | std::ios::ate);
  if (!in) {
    return false;
  }
  const std::streamoff size = in.tellg();
  if (size <= 0) {
    return false;
  }
  in.seekg(0, std::ios::beg);
  if (!in) {
    return false;
  }

  std::vector<std::byte> bytes(static_cast<std::size_t>(size));
  if (!in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size))) {
    return false;
  }

  Archive archive;
  archive.writing = false;
  archive.storage = std::move(bytes);
  archive.position = 0;

  std::array<char, kSaveMagic.size()> magic{};
  archive.bytes(magic.data(), magic.size());

  std::uint32_t endian_tag = 0;
  archive.field(endian_tag);
  std::uint32_t version = 0;
  archive.field(version);
  std::uint32_t grid_size = 0;
  archive.field(grid_size);
  std::uint32_t tile_count = 0;
  archive.field(tile_count);
  std::uint64_t seed = 0;
  archive.field(seed);
  std::uint64_t tick = 0;
  archive.field(tick);
  std::uint32_t tick_in_day = 0;
  archive.field(tick_in_day);
  std::uint32_t day = 0;
  archive.field(day);
  std::uint32_t month = 0;
  archive.field(month);
  std::uint32_t year = 0;
  archive.field(year);
  std::uint64_t rng_state = 0;
  archive.field(rng_state);
  std::uint32_t entity_count = 0;
  archive.field(entity_count);

  if (!archive.ok() || magic != kSaveMagic || endian_tag != kArchiveEndianTag ||
      version != kSaveVersion || grid_size != static_cast<std::uint32_t>(kGridSize) ||
      tile_count != static_cast<std::uint32_t>(kTileCount) ||
      entity_count != static_cast<std::uint32_t>(kEntityCount)) {
    return false;
  }

  std::array<Tile, kTileCount> tiles{};
  archive.bytes(tiles.data(), sizeof(Tile) * static_cast<std::size_t>(kTileCount));

  std::array<EntitySnapshot, kEntityCount> snapshots{};
  for (std::size_t i = 0; i < static_cast<std::size_t>(kEntityCount); ++i) {
    archive.field(snapshots[i].tile);
    archive.bytes(&snapshots[i].needs, sizeof(Needs));
    archive.bytes(&snapshots[i].mood, sizeof(Mood));
  }

  if (!archive.ok()) {
    return false;
  }

  // Коммит только после полной валидации: неудачный load не портит мир.
  ecs_.clear();
  tiles_ = tiles;
  seed_ = seed;
  clock_ = Clock{};
  clock_.tick = tick;
  clock_.tick_in_day = tick_in_day;
  clock_.day = day;
  clock_.month = month;
  clock_.year = year;
  rng_.state = rng_state;

  for (std::size_t i = 0; i < static_cast<std::size_t>(kEntityCount); ++i) {
    const EntityId id = ecs_.create();
    ids_[i] = id;

    Position position{};
    position.tile = snapshots[i].tile;
    ecs_.emplace<Position>(id, position);
    ecs_.emplace<Needs>(id, snapshots[i].needs);
    ecs_.emplace<Mood>(id, snapshots[i].mood);
  }

  return true;
}

} // namespace nd::spike
