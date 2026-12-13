#include "ruins_generator.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <utility>
#include <vector>

namespace nd {
namespace {

// --- детерминированный RNG ------------------------------------------------

constexpr std::uint64_t kGolden = 0x9E3779B97F4A7C15ull;

std::uint64_t mix64(std::uint64_t x) noexcept {
  x = (x ^ (x >> 30u)) * 0xBF58476D1CE4E5B9ull;
  x = (x ^ (x >> 27u)) * 0x94D049BB133111EBull;
  return x ^ (x >> 31u);
}

// splitmix64: всё состояние в объекте, без обращений к системному времени.
struct SplitMix64 {
  std::uint64_t state = 0;

  explicit SplitMix64(std::uint64_t seed) : state(seed) {}

  std::uint64_t next_u64() noexcept {
    state += kGolden;
    return mix64(state);
  }

  // Целое в [lo, hi]; при hi <= lo возвращает lo.
  int range(int lo, int hi) noexcept {
    if (hi <= lo) {
      return lo;
    }
    const std::uint64_t span =
        static_cast<std::uint64_t>(static_cast<std::int64_t>(hi) - static_cast<std::int64_t>(lo)) +
        1u;
    return lo + static_cast<int>(next_u64() % span);
  }
};

template <typename T> void shuffle(std::vector<T>& items, SplitMix64& rng) {
  for (int i = static_cast<int>(items.size()) - 1; i > 0; --i) {
    const int j = rng.range(0, i);
    std::swap(items[static_cast<std::size_t>(i)], items[static_cast<std::size_t>(j)]);
  }
}

// --- запись тайлов --------------------------------------------------------

std::uint8_t tile_id(RuinsTile type) noexcept {
  return static_cast<std::uint8_t>(type);
}

// Пишет проходимый/структурный тайл, отбрасывая координаты вне мира.
void write_tile(World& world, int x, int y, int z, RuinsTile type) noexcept {
  const Vec3i p{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                static_cast<std::int16_t>(z)};
  if (!world.in_bounds(p)) {
    return;
  }
  Tile& tile = world.at(p);
  tile.type = tile_id(type);
  tile.liquid = 0;
  tile.liquid_level = 0;
  tile.gas = 0;
  tile.gas_conc = 0;
}

bool position_in(const std::vector<Vec3i>& positions, Vec3i p) noexcept {
  for (const Vec3i& other : positions) {
    if (other.x == p.x && other.y == p.y && other.z == p.z) {
      return true;
    }
  }
  return false;
}

bool push_unique(std::vector<Vec3i>& positions, Vec3i p) {
  if (position_in(positions, p)) {
    return false;
  }
  positions.push_back(p);
  return true;
}

// --- вырезание геометрии --------------------------------------------------

void carve_room(World& world, const RuinsRoom& room) noexcept {
  for (int z = room.min.z; z <= room.max.z; ++z) {
    for (int y = room.min.y; y <= room.max.y; ++y) {
      for (int x = room.min.x; x <= room.max.x; ++x) {
        write_tile(world, x, y, z, RuinsTile::Room);
      }
    }
  }
}

// Г-образный коридор: сначала по x на высоте from.y, затем по y на x == to.x.
void carve_horizontal(World& world, Vec3i from, Vec3i to, int z0, int height) noexcept {
  const int x0 = std::min(from.x, to.x);
  const int x1 = std::max(from.x, to.x);
  const int y0 = std::min(from.y, to.y);
  const int y1 = std::max(from.y, to.y);

  for (int z = z0; z < z0 + height; ++z) {
    for (int x = x0; x <= x1; ++x) {
      write_tile(world, x, from.y, z, RuinsTile::Corridor);
    }
    for (int y = y0; y <= y1; ++y) {
      write_tile(world, to.x, y, z, RuinsTile::Corridor);
    }
  }
}

// Вертикальная лестничная шахта 1x1 между полами двух комнат.
void carve_stairs(World& world, Vec3i column, int low_z, int high_z, RuinsLayout& layout) {
  if (high_z < low_z) {
    std::swap(low_z, high_z);
  }
  for (int z = low_z; z <= high_z; ++z) {
    write_tile(world, column.x, column.y, z, RuinsTile::Stairs);
    const Vec3i p{column.x, column.y, static_cast<std::int16_t>(z)};
    push_unique(layout.stairs, p);
  }
}

// Двери ставим там, где коридор упирается в грань комнаты: тайл-оболочка
// становится Door, а внутренний тайл остаётся проходимым. Так двери всегда на
// границе комнаты и никогда не разрывают связность.
void detect_doors(World& world, const std::vector<RuinsRoom>& rooms, RuinsLayout& layout) {
  auto consider = [&](int shell_x, int shell_y, int z, int inner_x, int inner_y) {
    const Vec3i shell{static_cast<std::int16_t>(shell_x), static_cast<std::int16_t>(shell_y),
                      static_cast<std::int16_t>(z)};
    const Vec3i inner{static_cast<std::int16_t>(inner_x), static_cast<std::int16_t>(inner_y),
                      static_cast<std::int16_t>(z)};
    if (!world.in_bounds(shell) || !world.in_bounds(inner)) {
      return;
    }
    if (world.at(shell).type != tile_id(RuinsTile::Corridor)) {
      return;
    }
    if (!ruins_type_is_passable(world.at(inner).type)) {
      return;
    }
    world.at(shell).type = tile_id(RuinsTile::Door);
    push_unique(layout.doors, shell);
  };

  for (const RuinsRoom& room : rooms) {
    for (int z = room.min.z; z <= room.max.z; ++z) {
      for (int y = room.min.y; y <= room.max.y; ++y) {
        consider(room.min.x - 1, y, z, room.min.x, y);
        consider(room.max.x + 1, y, z, room.max.x, y);
      }
      for (int x = room.min.x; x <= room.max.x; ++x) {
        consider(x, room.min.y - 1, z, x, room.min.y);
        consider(x, room.max.y + 1, z, x, room.max.y);
      }
    }
  }
}

// Обшивка: непроходимые тайлы вокруг комнаты превращаются в Wall. Проходимые
// тайлы (коридор/дверь/шахта) не трогаются, поэтому связность сохраняется.
void build_walls(World& world, const std::vector<RuinsRoom>& rooms, int surface) noexcept {
  auto wall_if_solid = [&](int x, int y, int z) {
    if (z >= surface) {
      return;
    }
    const Vec3i p{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                  static_cast<std::int16_t>(z)};
    if (!world.in_bounds(p)) {
      return;
    }
    Tile& tile = world.at(p);
    if (ruins_type_is_passable(tile.type)) {
      return;
    }
    tile.type = tile_id(RuinsTile::Wall);
  };

  for (const RuinsRoom& room : rooms) {
    for (int z = room.min.z; z <= room.max.z; ++z) {
      for (int y = room.min.y; y <= room.max.y; ++y) {
        wall_if_solid(room.min.x - 1, y, z);
        wall_if_solid(room.max.x + 1, y, z);
      }
      for (int x = room.min.x; x <= room.max.x; ++x) {
        wall_if_solid(x, room.min.y - 1, z);
        wall_if_solid(x, room.max.y + 1, z);
      }
    }
    for (int y = room.min.y; y <= room.max.y; ++y) {
      for (int x = room.min.x; x <= room.max.x; ++x) {
        wall_if_solid(x, y, room.min.z - 1);
        wall_if_solid(x, y, room.max.z + 1);
      }
    }
  }
}

// --- шаблоны комнат -------------------------------------------------------

// Внутренние колонны/ниши. Колонна занимает всю высоту комнаты, но только
// строго внутри прямоугольника: периметр остаётся проходимым кольцом, а центр
// (где может стоять лестница) никогда не замуровывается. Поэтому шаблон не
// разрывает связность и не выходит за пределы своей комнаты.
void apply_room_template(World& world, RuinsRoom& room) {
  room.room_template = ruins_room_template_for(room.kind);

  const int min_x = room.min.x;
  const int max_x = room.max.x;
  const int min_y = room.min.y;
  const int max_y = room.max.y;
  if (max_x - min_x + 1 < 3 || max_y - min_y + 1 < 3) {
    room.room_template = RuinsRoomTemplate::Open;
    return;
  }

  const int center_x = room.center.x;
  const int center_y = room.center.y;

  auto pillar = [&](int x, int y) {
    if (x <= min_x || x >= max_x || y <= min_y || y >= max_y) {
      return; // только строго внутри: периметр — гарантированный проход
    }
    if (x == center_x && y == center_y) {
      return; // центр/лестничная клетка остаётся свободной
    }
    for (int z = room.min.z; z <= room.max.z; ++z) {
      write_tile(world, x, y, z, RuinsTile::Wall);
    }
  };

  switch (room.room_template) {
  case RuinsRoomTemplate::Open:
    break;
  case RuinsRoomTemplate::Pillars:
    for (int y = min_y + 1; y <= max_y - 1; y += 2) {
      for (int x = min_x + 1; x <= max_x - 1; x += 2) {
        pillar(x, y);
      }
    }
    break;
  case RuinsRoomTemplate::Alcoves:
    pillar(min_x + 1, min_y + 1);
    pillar(max_x - 1, max_y - 1);
    break;
  }
}

// --- контроль связности ---------------------------------------------------

// Ограничивающий параллелепипед всех комнат. Коридоры и шахты лежат внутри
// объединения комнат, поэтому BFS по этому боксу покрывает все вырезанные
// тайлы и не сканирует весь участок.
struct TileBounds {
  int min_x = 0;
  int min_y = 0;
  int min_z = 0;
  int max_x = -1;
  int max_y = -1;
  int max_z = -1;

  bool empty() const noexcept {
    return max_x < min_x || max_y < min_y || max_z < min_z;
  }
  std::size_t width() const noexcept {
    return empty() ? 0 : static_cast<std::size_t>(max_x - min_x + 1);
  }
  std::size_t height() const noexcept {
    return empty() ? 0 : static_cast<std::size_t>(max_y - min_y + 1);
  }
  std::size_t depth() const noexcept {
    return empty() ? 0 : static_cast<std::size_t>(max_z - min_z + 1);
  }
  bool contains(int x, int y, int z) const noexcept {
    return !empty() && x >= min_x && x <= max_x && y >= min_y && y <= max_y && z >= min_z &&
           z <= max_z;
  }
  bool contains(Vec3i p) const noexcept {
    return contains(p.x, p.y, p.z);
  }
  std::size_t index(int x, int y, int z) const noexcept {
    return (static_cast<std::size_t>(z - min_z) * height() + static_cast<std::size_t>(y - min_y)) *
               width() +
           static_cast<std::size_t>(x - min_x);
  }
};

TileBounds rooms_bounds(const std::vector<RuinsRoom>& rooms) noexcept {
  TileBounds bounds;
  if (rooms.empty()) {
    return bounds;
  }
  bounds.min_x = rooms.front().min.x;
  bounds.min_y = rooms.front().min.y;
  bounds.min_z = rooms.front().min.z;
  bounds.max_x = rooms.front().max.x;
  bounds.max_y = rooms.front().max.y;
  bounds.max_z = rooms.front().max.z;
  for (const RuinsRoom& room : rooms) {
    bounds.min_x = std::min(bounds.min_x, static_cast<int>(room.min.x));
    bounds.min_y = std::min(bounds.min_y, static_cast<int>(room.min.y));
    bounds.min_z = std::min(bounds.min_z, static_cast<int>(room.min.z));
    bounds.max_x = std::max(bounds.max_x, static_cast<int>(room.max.x));
    bounds.max_y = std::max(bounds.max_y, static_cast<int>(room.max.y));
    bounds.max_z = std::max(bounds.max_z, static_cast<int>(room.max.z));
  }
  return bounds;
}

// BFS по проходимым тайлам руин (6-связность). Возвращает карту достижимости
// в координатах ограничивающего бокса; проходимыми считаются Room/Corridor/
// Door/Stairs/маркеры (см. ruins_type_is_passable).
std::vector<std::uint8_t> flood_ruins(const World& world, const TileBounds& bounds, Vec3i start) {
  if (bounds.empty()) {
    return {};
  }
  std::vector<std::uint8_t> visited(bounds.width() * bounds.height() * bounds.depth(), 0);
  if (!bounds.contains(start) || !world.in_bounds(start) ||
      !ruins_type_is_passable(world.at(start).type)) {
    return visited;
  }

  std::deque<Vec3i> queue;
  queue.push_back(start);
  visited[bounds.index(start.x, start.y, start.z)] = 1;

  const int dx[6] = {1, -1, 0, 0, 0, 0};
  const int dy[6] = {0, 0, 1, -1, 0, 0};
  const int dz[6] = {0, 0, 0, 0, 1, -1};

  while (!queue.empty()) {
    const Vec3i p = queue.front();
    queue.pop_front();
    for (int d = 0; d < 6; ++d) {
      const int nx = static_cast<int>(p.x) + dx[d];
      const int ny = static_cast<int>(p.y) + dy[d];
      const int nz = static_cast<int>(p.z) + dz[d];
      if (!bounds.contains(nx, ny, nz)) {
        continue;
      }
      const std::size_t idx = bounds.index(nx, ny, nz);
      if (visited[idx] != 0) {
        continue;
      }
      const Vec3i n{static_cast<std::int16_t>(nx), static_cast<std::int16_t>(ny),
                    static_cast<std::int16_t>(nz)};
      if (!world.in_bounds(n) || !ruins_type_is_passable(world.at(n).type)) {
        continue;
      }
      visited[idx] = 1;
      queue.push_back(n);
    }
  }
  return visited;
}

// Гарантия «все комнаты достижимы». Штатно цепочка коридоров уже соединяет
// комнаты; если шаблон/геометрия всё же оставили комнату отрезанной, из
// первой комнаты пробивается ремонтный Г-образный тоннель и лестница. Проход
// повторяется, пока BFS не увидит все центры (не более rooms.size() раз).
void ensure_connectivity(World& world, const std::vector<RuinsRoom>& rooms, int corridor_height,
                         RuinsLayout& layout) {
  if (rooms.size() < 2) {
    return;
  }
  const TileBounds bounds = rooms_bounds(rooms);
  if (bounds.empty()) {
    return;
  }
  const RuinsRoom& anchor = rooms.front();

  for (std::size_t attempt = 0; attempt < rooms.size(); ++attempt) {
    const std::vector<std::uint8_t> visited = flood_ruins(world, bounds, anchor.center);
    bool repaired = false;
    for (std::size_t i = 1; i < rooms.size(); ++i) {
      const Vec3i center = rooms[i].center;
      const bool reached =
          bounds.contains(center) && visited[bounds.index(center.x, center.y, center.z)] != 0;
      if (reached) {
        continue;
      }
      carve_horizontal(world, anchor.center, center, anchor.floor_z, corridor_height);
      carve_stairs(world, center, anchor.floor_z, rooms[i].floor_z, layout);

      RuinsCorridor corridor;
      corridor.from = anchor.center;
      corridor.to = center;
      corridor.vertical = anchor.floor_z != rooms[i].floor_z;
      layout.corridors.push_back(corridor);
      repaired = true;
      break; // после ремонта пересчитываем достижимость
    }
    if (!repaired) {
      return;
    }
  }
}

// --- наполнение комнат ----------------------------------------------------

void place_markers(World& world, const RuinsRoom& room, const RuinsConfig& config, SplitMix64& rng,
                   RuinsLayout& layout) {
  // Пул тайлов пола комнаты; перемешиваем детерминированно.
  std::vector<Vec3i> pool;
  for (int y = room.min.y; y <= room.max.y; ++y) {
    for (int x = room.min.x; x <= room.max.x; ++x) {
      const Vec3i p{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                    static_cast<std::int16_t>(room.floor_z)};
      if (world.in_bounds(p) && ruins_type_is_passable(world.at(p).type) &&
          world.at(p).type != tile_id(RuinsTile::Stairs) &&
          world.at(p).type != tile_id(RuinsTile::Door)) {
        pool.push_back(p);
      }
    }
  }
  if (pool.empty()) {
    return;
  }
  shuffle(pool, rng);

  std::size_t cursor = 0;
  auto take = [&]() -> Vec3i {
    const Vec3i p = pool[cursor];
    ++cursor;
    return p;
  };
  auto mark = [&](Vec3i p, RuinsTile type) { world.at(p).type = tile_id(type); };

  // Узел питания/сети — по одному на комнату.
  if (cursor < pool.size()) {
    const Vec3i p = take();
    if (push_unique(layout.power_nodes, p)) {
      mark(p, RuinsTile::PowerNode);
    }
  }

  // Лут: позиции уникальны (push_unique), категория берётся из таблицы
  // комнаты по порядковому номеру — внутри комнаты категории не повторяются.
  const int loot_count = std::max(0, config.loot_per_room);
  int loot_ordinal = 0;
  for (int i = 0; i < loot_count && cursor < pool.size(); ++i) {
    const Vec3i p = take();
    if (push_unique(layout.loot, p)) {
      mark(p, RuinsTile::Loot);
      layout.loot_kinds.push_back(ruins_loot_kind_for(room.kind, loot_ordinal));
      ++loot_ordinal;
    }
  }

  const int spawn_count = std::max(0, config.spawn_per_room);
  for (int i = 0; i < spawn_count && cursor < pool.size(); ++i) {
    const Vec3i p = take();
    if (push_unique(layout.spawn_points, p)) {
      mark(p, RuinsTile::SpawnPoint);
    }
  }
}

void apply_lighting(World& world, const RuinsRoom& room, const RuinsConfig& config,
                    RuinsLayout& layout) {
  if (!config.place_lighting) {
    return;
  }
  for (int z = room.min.z; z <= room.max.z; ++z) {
    for (int y = room.min.y; y <= room.max.y; ++y) {
      for (int x = room.min.x; x <= room.max.x; ++x) {
        const Vec3i p{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                      static_cast<std::int16_t>(z)};
        if (!world.in_bounds(p)) {
          continue;
        }
        Tile& tile = world.at(p);
        if (ruins_type_is_passable(tile.type)) {
          tile.light = config.light_level;
        }
      }
    }
  }
  const Vec3i lamp{room.center.x, room.center.y, room.max.z};
  layout.lights.push_back(lamp);
}

RuinsRoomKind kind_from_roll(int roll) noexcept {
  const int clamped = std::clamp(roll, 0, kRuinsRoomKindCount - 1);
  return static_cast<RuinsRoomKind>(clamped);
}

} // namespace

RuinsConfig default_ruins_config(const SiteParams& params) noexcept {
  RuinsConfig config;
  const int hz = static_cast<int>(params.size.z);
  const int surface = hz > 0 ? std::clamp(static_cast<int>(params.surface_z), 0, hz - 1) : 0;
  const int horizontal = std::min(static_cast<int>(params.size.x), static_cast<int>(params.size.y));

  if (horizontal < 24) {
    config.min_rooms = 2;
    config.max_rooms = 3;
    config.min_room_size = 3;
    config.max_room_size = 4;
    config.room_height = 3;
    config.loot_per_room = 1;
  } else if (horizontal < 48) {
    config.min_rooms = 3;
    config.max_rooms = 5;
  }

  if (surface < 16) {
    config.ceiling_margin = 1;
    config.room_height = std::min(config.room_height, 3);
  }
  return config;
}

RuinsRoomTemplate ruins_room_template_for(RuinsRoomKind kind) noexcept {
  switch (kind) {
  case RuinsRoomKind::Bunker:
    return RuinsRoomTemplate::Pillars;
  case RuinsRoomKind::Laboratory:
    return RuinsRoomTemplate::Open;
  case RuinsRoomKind::Warehouse:
    return RuinsRoomTemplate::Pillars;
  case RuinsRoomKind::Server:
    return RuinsRoomTemplate::Alcoves;
  case RuinsRoomKind::Tunnel:
    return RuinsRoomTemplate::Open;
  }
  return RuinsRoomTemplate::Open;
}

RuinsLootKind ruins_loot_kind_for(RuinsRoomKind kind, int ordinal) noexcept {
  const int base = static_cast<int>(kind);
  const int safe_ordinal = ordinal > 0 ? ordinal : 0;
  const int index = (base * 2 + safe_ordinal) % kRuinsLootKindCount;
  return static_cast<RuinsLootKind>(index);
}

RuinsGenerator::RuinsGenerator(SiteParams params)
    : params_(params), config_(default_ruins_config(params)) {}

RuinsGenerator::RuinsGenerator(SiteParams params, RuinsConfig config)
    : params_(params), config_(config) {}

RuinsLayout RuinsGenerator::generate(World& world) const {
  RuinsLayout layout;
  const Vec3i size = params_.size;
  if (size.x <= 0 || size.y <= 0 || size.z <= 0) {
    return layout;
  }

  world.size = size;
  const int sx = size.x;
  const int sy = size.y;
  const int sz = size.z;
  const int surface = std::clamp(static_cast<int>(params_.surface_z), 0, sz - 1);

  // Верхняя граница (не включая), выше которой комнаты не заходят: между
  // потолком руин и поверхностью остаётся скала.
  const int ceiling_margin = std::max(1, config_.ceiling_margin);
  const int max_top_exclusive = surface - ceiling_margin;
  const int z_bottom = std::clamp(config_.floor_margin, 0, std::max(0, surface - 1));
  if (max_top_exclusive <= z_bottom) {
    return layout; // слишком мелко для руин — мир не трогаем
  }

  const int room_height = std::clamp(config_.room_height, 1, max_top_exclusive - z_bottom);
  const int z_top = max_top_exclusive - room_height; // самый высокий пол

  // --- сетка размещения комнат -------------------------------------------
  int margin = std::max(1, config_.cell_gap / 2);
  int usable_x = sx - 2 * margin;
  int usable_y = sy - 2 * margin;
  if (usable_x < 3 || usable_y < 3) {
    margin = 0;
    usable_x = sx;
    usable_y = sy;
  }
  if (usable_x < 1 || usable_y < 1) {
    return layout;
  }

  const int min_room = std::max(1, config_.min_room_size);
  const int max_room = std::max(min_room, config_.max_room_size);
  const int cell_gap = std::max(1, config_.cell_gap);
  const int nominal_cell = max_room + cell_gap;

  const int cols = std::max(1, usable_x / nominal_cell);
  const int rows = std::max(1, usable_y / nominal_cell);
  const int cell_w = std::max(1, usable_x / cols);
  const int cell_h = std::max(1, usable_y / rows);

  const int local_max_w = std::min(max_room, cell_w);
  const int local_max_h = std::min(max_room, cell_h);
  if (local_max_w < 1 || local_max_h < 1) {
    return layout;
  }
  const int local_min_w = std::min(min_room, local_max_w);
  const int local_min_h = std::min(min_room, local_max_h);

  SplitMix64 rng(params_.seed ^ 0x5255494E53ull); // "RUINS"

  const int total_cells = cols * rows;
  const int target = std::clamp(rng.range(config_.min_rooms, config_.max_rooms), 1, total_cells);

  // Порядок обхода камер детерминированно перемешиваем и берём первые `target`.
  std::vector<int> cells(static_cast<std::size_t>(total_cells));
  for (int i = 0; i < total_cells; ++i) {
    cells[static_cast<std::size_t>(i)] = i;
  }
  shuffle(cells, rng);

  const int corridor_height = std::clamp(config_.corridor_height, 1, room_height);

  for (int k = 0; k < target; ++k) {
    const int cell = cells[static_cast<std::size_t>(k)];
    const int col = cell % cols;
    const int row = cell / cols;
    const int cell_x0 = margin + col * cell_w;
    const int cell_y0 = margin + row * cell_h;

    const int w = std::clamp(rng.range(local_min_w, local_max_w), 1, cell_w);
    const int h = std::clamp(rng.range(local_min_h, local_max_h), 1, cell_h);
    const int slack_x = cell_w - w;
    const int slack_y = cell_h - h;
    const int off_x = slack_x > 2 ? 1 + rng.range(0, slack_x - 2) : slack_x / 2;
    const int off_y = slack_y > 2 ? 1 + rng.range(0, slack_y - 2) : slack_y / 2;

    int x0 = cell_x0 + off_x;
    int y0 = cell_y0 + off_y;
    x0 = std::clamp(x0, 0, std::max(0, sx - w));
    y0 = std::clamp(y0, 0, std::max(0, sy - h));

    int floor_z = z_top;
    if (k == 1) {
      floor_z = z_bottom; // гарантирует лестницу между первыми двумя комнатами
    } else if (k > 1) {
      floor_z = rng.range(z_bottom, z_top);
    }

    RuinsRoom room;
    room.min = {static_cast<std::int16_t>(x0), static_cast<std::int16_t>(y0),
                static_cast<std::int16_t>(floor_z)};
    room.max = {static_cast<std::int16_t>(x0 + w - 1), static_cast<std::int16_t>(y0 + h - 1),
                static_cast<std::int16_t>(floor_z + room_height - 1)};
    room.center = {static_cast<std::int16_t>(x0 + (w - 1) / 2),
                   static_cast<std::int16_t>(y0 + (h - 1) / 2), static_cast<std::int16_t>(floor_z)};
    room.floor_z = static_cast<std::int16_t>(floor_z);
    room.kind =
        k == 0 ? RuinsRoomKind::Bunker : kind_from_roll(rng.range(0, kRuinsRoomKindCount - 1));
    room.index = static_cast<std::uint16_t>(k);
    layout.rooms.push_back(room);
  }

  if (layout.rooms.empty()) {
    return layout;
  }

  // --- вырезание ----------------------------------------------------------
  for (const RuinsRoom& room : layout.rooms) {
    carve_room(world, room);
  }

  // Шаблоны планировки — до коридоров и шахт: тоннели прорезают колонны, а не
  // наоборот, поэтому шаблон не может замуровать проход.
  if (config_.place_room_templates) {
    for (RuinsRoom& room : layout.rooms) {
      apply_room_template(world, room);
    }
  }

  for (std::size_t i = 1; i < layout.rooms.size(); ++i) {
    const RuinsRoom& a = layout.rooms[i - 1];
    const RuinsRoom& b = layout.rooms[i];
    carve_horizontal(world, a.center, b.center, a.floor_z, corridor_height);

    RuinsCorridor corridor;
    corridor.from = a.center;
    corridor.to = b.center;
    corridor.vertical = a.floor_z != b.floor_z;
    layout.corridors.push_back(corridor);
  }

  // Лестницы вырезаем последними, после всех коридоров: иначе коридор
  // следующей комнаты может перезаписать тайл шахты своим Corridor.
  for (std::size_t i = 1; i < layout.rooms.size(); ++i) {
    const RuinsRoom& a = layout.rooms[i - 1];
    const RuinsRoom& b = layout.rooms[i];
    if (a.floor_z != b.floor_z) {
      carve_stairs(world, b.center, a.floor_z, b.floor_z, layout);
    }
  }

  // Контроль связности: штатно все комнаты уже соединены цепочкой, но если
  // геометрия/шаблон оставили комнату отрезанной — пробиваем ремонтный тоннель.
  ensure_connectivity(world, layout.rooms, corridor_height, layout);

  detect_doors(world, layout.rooms, layout);
  build_walls(world, layout.rooms, surface);

  // Пулы и RNG наполнения не должны зависеть от порядка уже размещённого,
  // поэтому каждую комнату наполняем своим потоком от seed + индекса.
  for (const RuinsRoom& room : layout.rooms) {
    SplitMix64 room_rng(params_.seed ^ (0xC0FFEEull + static_cast<std::uint64_t>(room.index)));
    place_markers(world, room, config_, room_rng, layout);
    apply_lighting(world, room, config_, layout);
  }

  layout.generated = true;
  return layout;
}

RuinsLayout generate_ruins(World& world, const SiteParams& params) {
  return RuinsGenerator(params).generate(world);
}

RuinsLayout generate_ruins(World& world, const SiteParams& params, const RuinsConfig& config) {
  return RuinsGenerator(params, config).generate(world);
}

} // namespace nd
