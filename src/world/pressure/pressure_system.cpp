// ---------------------------------------------------------------------------
// src/world/pressure/pressure_system.cpp — шаг клеточных жидкостей
// (M9-PRESSURE-01, двери/пробоины/утечки — M9-PRESSURE-02).
//
// Зона: src/world/pressure/** (AGENTS.md §2). Модель — в pressure_system.hpp.
//
// Производительность: индекс «тайл -> ячейка» плотный; в шаге нет аллокаций
// после прогрева; каждая пара тайлов обрабатывается один раз (пара принадлежит
// клетке с меньшим линейным индексом, если обе активны). Давление столба
// считается при обходе нижней клеткой верхней пары (+z), поэтому боковые пары
// того же шага уже видят напор. Дверь добавляет в pour() две проверки типа/
// флага и min() — на 40k тайлов это шум в пределах бюджета.
// ---------------------------------------------------------------------------

#include "pressure_system.hpp"

#include <algorithm>
#include <cstddef>

namespace nd {

namespace {

// Полное 6-соседство. +z идёт первым: нижний тайл пары одновременно узнаёт
// столб над собой, поэтому боковые пары этого шага видят уже обновлённое
// давление.
constexpr int kNeighbors6[6][3] = {{0, 0, 1},  {1, 0, 0},  {0, 1, 0},
                                   {-1, 0, 0}, {0, -1, 0}, {0, 0, -1}};

// 26-соседство (Moore). Порядок не важен для «одной пары на шаг» — её выбирает
// сравнение линейных индексов, — но +z тоже идёт первым ради столба.
constexpr int kNeighbors26[26][3] = {
    {0, 0, 1},   {1, 0, 0},   {1, 1, 0},   {1, -1, 0},   {1, 0, 1},   {1, 1, 1},  {1, -1, 1},
    {1, 0, -1},  {1, 1, -1},  {1, -1, -1}, {0, 1, 0},    {0, -1, 0},  {0, 1, 1},  {0, -1, 1},
    {0, 1, -1},  {0, -1, -1}, {-1, 0, 0},  {-1, 1, 0},   {-1, -1, 0}, {-1, 0, 1}, {-1, 1, 1},
    {-1, -1, 1}, {-1, 0, -1}, {-1, 1, -1}, {-1, -1, -1}, {0, 0, -1}};

// Координата тайла из целых (боксы пробоин/утечек считают в int).
Vec3i tile_pos(int x, int y, int z) noexcept {
  return Vec3i{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
               static_cast<std::int16_t>(z)};
}

} // namespace

// ---------------------------------------------------------------------------
// Запуск
// ---------------------------------------------------------------------------

void PressureSystem::update(World& world, float dt_seconds) {
  // NaN-safe: неположительный или NaN dt просто игнорируется.
  if (!(dt_seconds > 0.0f)) {
    return;
  }
  const float step_seconds =
      options_.tick_seconds > 0.0f ? options_.tick_seconds : kPressureTickSeconds;
  accumulator_ += dt_seconds;

  int steps = 0;
  // Допуск гасит накопленную float-ошибку (0.1f + 0.2f + ...), иначе шаг
  // съедается округлением.
  while (accumulator_ + 1e-5f >= step_seconds) {
    step_once(world);
    accumulator_ -= step_seconds;
    if (++steps >= kPressureMaxStepsPerUpdate) {
      accumulator_ = 0.0f; // догонять паузу бесконечными шагами нельзя
      break;
    }
  }
}

void PressureSystem::tick(World& world) {
  step_once(world);
}

void PressureSystem::step_once(World& world) {
  ensure_grid(world);
  ++stats_.ticks;
  if (cells_.empty()) {
    return;
  }

  // Ячейки стареют на шаг; любой перенос сбрасывает возраст. Порог
  // options().sleep_idle_steps усыпляет устоявшийся тайл.
  for (Cell& cell : cells_) {
    if (cell.idle < 255) {
      ++cell.idle;
    }
  }

  const std::size_t snapshot = cells_.size();
  const int neighbour_count = options_.diagonal ? 26 : 6;
  const int (*neighbours)[3] = options_.diagonal ? kNeighbors26 : kNeighbors6;
  int fall = static_cast<int>(options_.fall_units);
  if (fall <= 0 || fall > kLiquidMaxLevel) {
    fall = kLiquidMaxLevel;
  }

  for (std::size_t i = 0; i < snapshot; ++i) {
    const Vec3i pos = cells_[i].pos;
    if (cells_[i].level == 0) {
      continue;
    }

    // По умолчанию давление — собственный уровень; пара +z ниже добавит
    // гидростатический напор столба.
    cells_[i].pressure = cells_[i].level;

    const std::size_t self_linear = linear(pos);
    for (int n = 0; n < neighbour_count; ++n) {
      const int nx = static_cast<int>(pos.x) + neighbours[n][0];
      const int ny = static_cast<int>(pos.y) + neighbours[n][1];
      const int nz = static_cast<int>(pos.z) + neighbours[n][2];
      if (nx < 0 || ny < 0 || nz < 0 || nx >= size_.x || ny >= size_.y || nz >= size_.z) {
        continue;
      }
      const Vec3i next{static_cast<std::int16_t>(nx), static_cast<std::int16_t>(ny),
                       static_cast<std::int16_t>(nz)};
      const std::size_t next_linear = linear(next);
      const std::int32_t next_slot = index_[next_linear];
      // Если сосед активен и его линейный индекс меньше, пару обработает он:
      // каждая пара считается один раз за шаг, без пинг-понга.
      if (next_slot != 0 && next_linear < self_linear) {
        continue;
      }
      const std::int32_t next_cell = next_slot != 0 ? next_slot - 1 : -1;
      const int dz = neighbours[n][2];

      // Полный тайл: давление всё равно упирается в kLiquidMaxLevel, а вверх
      // места нет — пара +z ничего не меняет. Это же экономит чтение верхнего
      // тайла на затопленных плоскостях (бенчмарк 40k активных).
      if (dz > 0 && cells_[i].level >= kLiquidMaxLevel) {
        continue;
      }

      // Состояние соседа берём из активной ячейки, а для спящего/пустого
      // тайла читаем его один раз. Активный сосед не читается вовсе: пока
      // переноса нет (типичный устоявшийся мир), шаг не трогает его Tile.
      Tile* next_tile = nullptr;
      std::uint8_t next_fluid = 0;
      std::uint8_t next_level = 0;
      if (next_cell >= 0) {
        const Cell& neighbour = cells_[static_cast<std::size_t>(next_cell)];
        next_fluid = neighbour.fluid;
        next_level = neighbour.level;
      } else {
        next_tile = &world.at(next);
        next_fluid = next_tile->liquid;
        next_level = next_tile->liquid_level;
      }

      if (dz > 0) {
        if (neighbours[n][0] == 0 && neighbours[n][1] == 0 && next_fluid != 0 &&
            next_fluid == cells_[i].fluid) {
          // Столб: давление тайла = уровень + уровни той же жидкости выше.
          // Считаем свежим сканом (не больше kPressureMaxHeadTiles тайлов),
          // чтобы кеш верхних ячеек не влиял на напор.
          const int above_head = head_above(world, next, next_fluid);
          int head = static_cast<int>(next_level) + above_head;
          if (head > kPressureMaxHeadUnits) {
            head = kPressureMaxHeadUnits;
          }
          int pressure = static_cast<int>(cells_[i].level) + head;
          if (pressure > kLiquidMaxLevel) {
            pressure = kLiquidMaxLevel;
          }
          cells_[i].pressure = static_cast<std::uint16_t>(pressure);
        }
        // Гравитация: верхний отдаёт нижнему (вверх жидкость не течёт).
        if (next_level > 0 && cells_[i].level < kLiquidMaxLevel &&
            (cells_[i].fluid == 0 || cells_[i].fluid == next_fluid)) {
          Tile& above = next_tile != nullptr ? *next_tile : world.at(next);
          Tile& self = world.at(pos);
          pour(world, next, above, next_cell, pos, self, static_cast<std::int32_t>(i), fall);
        }
        continue;
      }

      if (dz < 0) {
        if (cells_[i].level > 0 && next_level < kLiquidMaxLevel &&
            (next_fluid == 0 || next_fluid == cells_[i].fluid) &&
            (next_tile == nullptr || passable(*next_tile))) {
          Tile& self = world.at(pos);
          Tile& below = next_tile != nullptr ? *next_tile : world.at(next);
          pour(world, pos, self, static_cast<std::int32_t>(i), next, below, next_cell, fall);
        }
        continue;
      }

      // Боковая пара: от большего давления к меньшему. Порог 2 единицы — это
      // «поровну» в 8-уровневом кванте и защита от пинг-понга двух тайлов.
      const int self_pressure = static_cast<int>(cells_[i].pressure);
      const int other_pressure =
          next_cell >= 0 ? static_cast<int>(cells_[static_cast<std::size_t>(next_cell)].pressure)
                         : pressure_of(world, next, *next_tile);
      const int delta = self_pressure - other_pressure;
      if (delta >= 2) {
        if (cells_[i].level > 0 && next_level < kLiquidMaxLevel &&
            (next_fluid == 0 || next_fluid == cells_[i].fluid) &&
            (next_tile == nullptr || passable(*next_tile))) {
          Tile& self = world.at(pos);
          Tile& other = next_tile != nullptr ? *next_tile : world.at(next);
          pour(world, pos, self, static_cast<std::int32_t>(i), next, other, next_cell, delta / 2);
        }
      } else if (delta <= -2) {
        if (next_level > 0 && cells_[i].level < kLiquidMaxLevel &&
            (cells_[i].fluid == 0 || cells_[i].fluid == next_fluid)) {
          Tile& self = world.at(pos);
          Tile& other = next_tile != nullptr ? *next_tile : world.at(next);
          pour(world, next, other, next_cell, pos, self, static_cast<std::int32_t>(i),
               (-delta) / 2);
        }
      }
    }
  }

  // Высохшие ячейки убираем, устоявшиеся усыпляем (их тайлы остаются в мире).
  const std::uint8_t sleep_after = options_.sleep_idle_steps;
  for (std::size_t i = 0; i < cells_.size();) {
    const bool empty = cells_[i].level == 0;
    const bool sleep = sleep_after != 0 && cells_[i].idle >= sleep_after;
    if (empty || sleep) {
      deactivate(i);
    } else {
      ++i;
    }
  }
}

// ---------------------------------------------------------------------------
// Прямая запись
// ---------------------------------------------------------------------------

bool PressureSystem::fill(World& world, Vec3i pos, DefId fluid, int level) {
  ensure_grid(world);
  if (!in_grid(pos)) {
    return false;
  }
  if (fluid != kInvalidDef && fluid > 0xFF) {
    return false; // Tile::liquid — uint8
  }

  Tile& tile = world.at(pos);
  if (level <= 0 || fluid == kInvalidDef) {
    tile.liquid = 0;
    tile.liquid_level = 0;
    world.mark_dirty(pos);
    const std::int32_t slot = index_[linear(pos)];
    if (slot != 0) {
      cells_[static_cast<std::size_t>(slot - 1)].fluid = 0;
      cells_[static_cast<std::size_t>(slot - 1)].level = 0;
    }
    return true;
  }

  const int clamped = level > kLiquidMaxLevel ? kLiquidMaxLevel : level;
  tile.liquid = static_cast<std::uint8_t>(fluid);
  tile.liquid_level = static_cast<std::uint8_t>(clamped);
  world.mark_dirty(pos);

  const std::int32_t slot = index_[linear(pos)];
  if (slot != 0) {
    Cell& cell = cells_[static_cast<std::size_t>(slot - 1)];
    cell.fluid = tile.liquid;
    cell.level = tile.liquid_level;
    cell.idle = 0;
  } else {
    activate(world, pos);
  }
  return true;
}

bool PressureSystem::wake(World& world, Vec3i pos) {
  ensure_grid(world);
  if (!in_grid(pos)) {
    return false;
  }
  const Tile& tile = world.at(pos);
  if (tile.liquid == 0 || tile.liquid_level == 0) {
    return false;
  }
  const std::size_t slot = linear(pos);
  if (index_[slot] != 0) {
    Cell& cell = cells_[static_cast<std::size_t>(index_[slot] - 1)];
    cell.fluid = tile.liquid;
    cell.level = tile.liquid_level;
    cell.idle = 0;
    return false;
  }
  activate(world, pos);
  return true;
}

std::uint32_t PressureSystem::wake_region(World& world, Vec3i min, Vec3i max) {
  ensure_grid(world);
  if (size_.x <= 0 || size_.y <= 0 || size_.z <= 0) {
    return 0;
  }
  const int x0 = std::max(0, std::min<int>(min.x, max.x));
  const int y0 = std::max(0, std::min<int>(min.y, max.y));
  const int z0 = std::max(0, std::min<int>(min.z, max.z));
  const int x1 = std::min<int>(size_.x - 1, std::max<int>(min.x, max.x));
  const int y1 = std::min<int>(size_.y - 1, std::max<int>(min.y, max.y));
  const int z1 = std::min<int>(size_.z - 1, std::max<int>(min.z, max.z));
  if (x1 < x0 || y1 < y0 || z1 < z0) {
    return 0;
  }

  std::uint32_t added = 0;
  for (int z = z0; z <= z1; ++z) {
    for (int y = y0; y <= y1; ++y) {
      for (int x = x0; x <= x1; ++x) {
        if (wake(world, Vec3i{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                              static_cast<std::int16_t>(z)})) {
          ++added;
        }
      }
    }
  }
  return added;
}

std::uint32_t PressureSystem::rebuild(World& world) {
  ensure_grid(world);
  cells_.clear();
  std::fill(index_.begin(), index_.end(), 0);
  std::fill(chunk_counts_.begin(), chunk_counts_.end(), 0);
  awake_chunks_ = 0;

  std::uint32_t added = 0;
  for (int z = 0; z < size_.z; ++z) {
    for (int y = 0; y < size_.y; ++y) {
      for (int x = 0; x < size_.x; ++x) {
        const Vec3i pos{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                        static_cast<std::int16_t>(z)};
        const Tile& tile = world.at(pos);
        if (tile.liquid != 0 && tile.liquid_level > 0) {
          activate(world, pos);
          ++added;
        }
      }
    }
  }
  return added;
}

// ---------------------------------------------------------------------------
// Пробоина, утечка, выравнивание (M9-PRESSURE-02)
// ---------------------------------------------------------------------------

std::uint32_t PressureSystem::breach(World& world, Vec3i min, Vec3i max) {
  ensure_grid(world);
  if (size_.x <= 0 || size_.y <= 0 || size_.z <= 0) {
    return 0;
  }
  const int x0 = std::max(0, std::min<int>(min.x, max.x));
  const int y0 = std::max(0, std::min<int>(min.y, max.y));
  const int z0 = std::max(0, std::min<int>(min.z, max.z));
  const int x1 = std::min<int>(size_.x - 1, std::max<int>(min.x, max.x));
  const int y1 = std::min<int>(size_.y - 1, std::max<int>(min.y, max.y));
  const int z1 = std::min<int>(size_.z - 1, std::max<int>(min.z, max.z));
  if (x1 < x0 || y1 < y0 || z1 < z0) {
    return 0;
  }

  std::uint32_t opened = 0;
  for (int z = z0; z <= z1; ++z) {
    for (int y = y0; y <= y1; ++y) {
      for (int x = x0; x <= x1; ++x) {
        const Vec3i pos = tile_pos(x, y, z);
        Tile& tile = world.at(pos);
        if (passable(tile)) {
          continue; // уже открыто: пробоина не трогает воздух и жидкость
        }
        tile.type = 0;
        tile.flags = static_cast<std::uint16_t>(tile.flags & ~kPressureTileFlagBlocking);
        world.mark_dirty(pos);
        ++opened;
      }
    }
  }
  if (opened == 0) {
    return 0;
  }
  stats_.breaches += opened;

  // Будим окрестность дыры: спящий бак по соседству иначе не узнает о проломе.
  wake_region(world, tile_pos(x0 - 1, y0 - 1, z0 - 1), tile_pos(x1 + 1, y1 + 1, z1 + 1));
  return opened;
}

int PressureSystem::leak(World& world, Vec3i pos, int units) {
  ensure_grid(world);
  if (!in_grid(pos) || units <= 0) {
    return 0;
  }
  Tile& tile = world.at(pos);
  if (tile.liquid == 0 || tile.liquid_level == 0) {
    return 0;
  }

  int removed = units;
  if (removed > static_cast<int>(tile.liquid_level)) {
    removed = static_cast<int>(tile.liquid_level);
  }
  // uint8 никогда не уходит в минус: removed <= liquid_level.
  tile.liquid_level = static_cast<std::uint8_t>(tile.liquid_level - removed);
  if (tile.liquid_level == 0) {
    tile.liquid = 0;
    ++stats_.drains;
  }
  world.mark_dirty(pos);
  stats_.leaked_units += static_cast<std::uint64_t>(removed);

  const std::int32_t slot = cell_of(pos);
  if (slot >= 0) {
    Cell& cell = cells_[static_cast<std::size_t>(slot)];
    cell.fluid = tile.liquid;
    cell.level = tile.liquid_level;
    cell.idle = 0;
    if (cell.level == 0) {
      deactivate(static_cast<std::size_t>(slot)); // дыра высохла
    }
  } else if (tile.liquid_level > 0) {
    activate(world, pos); // мокрый тайл обязан участвовать в обмене
  }
  return removed;
}

int PressureSystem::equalize(World& world, Vec3i a, Vec3i b, int max_units) {
  ensure_grid(world);
  if (!in_grid(a) || !in_grid(b)) {
    return 0;
  }
  if (a.x == b.x && a.y == b.y && a.z == b.z) {
    return 0;
  }
  Tile& ta = world.at(a);
  Tile& tb = world.at(b);
  if (!passable(ta) || !passable(tb)) {
    return 0; // стена жидкость не принимает и не отдаёт
  }

  Vec3i hi_pos = a;
  Vec3i lo_pos = b;
  Tile* hi = &ta;
  Tile* lo = &tb;
  if (tb.liquid_level > ta.liquid_level) {
    hi_pos = b;
    lo_pos = a;
    hi = &tb;
    lo = &ta;
  }
  if (hi->liquid == 0 || hi->liquid_level == 0) {
    return 0; // обе стороны сухие
  }
  if (lo->liquid != 0 && lo->liquid != hi->liquid) {
    return 0; // жидкости не смешиваются
  }

  const int delta = static_cast<int>(hi->liquid_level) - static_cast<int>(lo->liquid_level);
  if (delta < 2) {
    return 0; // в 8-уровневом кванте это «поровну»
  }
  int move = delta / 2;
  if (max_units > 0 && move > max_units) {
    move = max_units;
  }
  const int free = kLiquidMaxLevel - static_cast<int>(lo->liquid_level);
  if (move > free) {
    move = free;
  }
  if (move > static_cast<int>(hi->liquid_level)) {
    move = static_cast<int>(hi->liquid_level);
  }
  if (move <= 0) {
    return 0;
  }

  const int before = static_cast<int>(hi->liquid_level);
  pour(world, hi_pos, *hi, cell_of(hi_pos), lo_pos, *lo, cell_of(lo_pos), move);
  // Оба тайла остаются в автомате: equalize() — не разовая замена тайлов, а
  // один шаг выравнивания, после которого поток продолжает тик.
  wake(world, hi_pos);
  wake(world, lo_pos);
  return before - static_cast<int>(hi->liquid_level);
}

std::uint32_t PressureSystem::wet_tiles(const World& world) const {
  std::uint32_t wet = 0;
  for (int z = 0; z < world.size.z; ++z) {
    for (int y = 0; y < world.size.y; ++y) {
      for (int x = 0; x < world.size.x; ++x) {
        const Tile& tile = world.at(tile_pos(x, y, z));
        if (tile.liquid != 0 && tile.liquid_level > 0) {
          ++wet;
        }
      }
    }
  }
  return wet;
}

void PressureSystem::reset() {
  cells_.clear();
  index_.clear();
  chunk_counts_.clear();
  size_ = {};
  chunks_x_ = 0;
  chunks_y_ = 0;
  chunks_z_ = 0;
  awake_chunks_ = 0;
  accumulator_ = 0.0f;
  stats_ = PressureStats{};
}

// ---------------------------------------------------------------------------
// Состояние
// ---------------------------------------------------------------------------

bool PressureSystem::active(Vec3i pos) const noexcept {
  if (index_.empty() || !in_grid(pos)) {
    return false;
  }
  return index_[linear(pos)] != 0;
}

bool PressureSystem::chunk_sleeping(ChunkPos pos) const noexcept {
  if (pos.x < 0 || pos.y < 0 || pos.z < 0 || pos.x >= chunks_x_ || pos.y >= chunks_y_ ||
      pos.z >= chunks_z_) {
    return true;
  }
  return chunk_counts_[chunk_linear(pos)] == 0;
}

int PressureSystem::level_at(const World& world, Vec3i pos) const noexcept {
  if (!world.in_bounds(pos)) {
    return 0;
  }
  return static_cast<int>(world.at(pos).liquid_level);
}

int PressureSystem::head_at(const World& world, Vec3i pos) const noexcept {
  if (!world.in_bounds(pos)) {
    return 0;
  }
  const Tile& tile = world.at(pos);
  if (tile.liquid == 0 || tile.liquid_level == 0) {
    return 0;
  }
  return head_above(world, pos, tile.liquid);
}

int PressureSystem::pressure_at(const World& world, Vec3i pos) const noexcept {
  if (!world.in_bounds(pos)) {
    return 0;
  }
  return pressure_of(world, pos, world.at(pos));
}

// ---------------------------------------------------------------------------
// Внутренние шаги
// ---------------------------------------------------------------------------

void PressureSystem::ensure_grid(const World& world) {
  if (size_.x == world.size.x && size_.y == world.size.y && size_.z == world.size.z) {
    return;
  }
  size_ = world.size;
  cells_.clear();

  std::size_t count = 0;
  if (size_.x > 0 && size_.y > 0 && size_.z > 0) {
    count = static_cast<std::size_t>(size_.x) * static_cast<std::size_t>(size_.y) *
            static_cast<std::size_t>(size_.z);
  }
  index_.assign(count, 0);

  chunks_x_ = 0;
  chunks_y_ = 0;
  chunks_z_ = 0;
  if (size_.x > 0 && size_.y > 0 && size_.z > 0) {
    chunks_x_ =
        static_cast<std::uint16_t>((static_cast<int>(size_.x) + Chunk::SIZE - 1) / Chunk::SIZE);
    chunks_y_ =
        static_cast<std::uint16_t>((static_cast<int>(size_.y) + Chunk::SIZE - 1) / Chunk::SIZE);
    chunks_z_ =
        static_cast<std::uint16_t>((static_cast<int>(size_.z) + Chunk::SIZE - 1) / Chunk::SIZE);
  }
  const std::size_t chunk_count = static_cast<std::size_t>(chunks_x_) *
                                  static_cast<std::size_t>(chunks_y_) *
                                  static_cast<std::size_t>(chunks_z_);
  chunk_counts_.assign(chunk_count, 0);
  awake_chunks_ = 0;
}

bool PressureSystem::in_grid(Vec3i p) const noexcept {
  return p.x >= 0 && p.y >= 0 && p.z >= 0 && p.x < size_.x && p.y < size_.y && p.z < size_.z;
}

std::size_t PressureSystem::linear(Vec3i p) const noexcept {
  return (static_cast<std::size_t>(p.z) * static_cast<std::size_t>(size_.y) +
          static_cast<std::size_t>(p.y)) *
             static_cast<std::size_t>(size_.x) +
         static_cast<std::size_t>(p.x);
}

ChunkPos PressureSystem::chunk_of(Vec3i p) const noexcept {
  return ChunkPos{static_cast<std::int16_t>(p.x / Chunk::SIZE),
                  static_cast<std::int16_t>(p.y / Chunk::SIZE),
                  static_cast<std::int16_t>(p.z / Chunk::SIZE)};
}

std::size_t PressureSystem::chunk_linear(ChunkPos p) const noexcept {
  return (static_cast<std::size_t>(p.z) * static_cast<std::size_t>(chunks_y_) +
          static_cast<std::size_t>(p.y)) *
             static_cast<std::size_t>(chunks_x_) +
         static_cast<std::size_t>(p.x);
}

int PressureSystem::head_above(const World& world, Vec3i pos, std::uint8_t fluid) const noexcept {
  if (fluid == 0) {
    return 0;
  }
  const int top = static_cast<int>(pos.z) + 1;
  const int limit = std::min<int>(static_cast<int>(world.size.z), top + kPressureMaxHeadTiles);
  int head = 0;
  for (int z = top; z < limit; ++z) {
    const Tile& above = world.at(Vec3i{pos.x, pos.y, static_cast<std::int16_t>(z)});
    if (above.liquid != fluid || above.liquid_level == 0) {
      break;
    }
    head += static_cast<int>(above.liquid_level);
    if (head >= kPressureMaxHeadUnits) {
      return kPressureMaxHeadUnits;
    }
  }
  return head;
}

int PressureSystem::pressure_of(const World& world, Vec3i pos, const Tile& tile) const noexcept {
  if (tile.liquid == 0 || tile.liquid_level == 0) {
    return 0;
  }
  const int total = static_cast<int>(tile.liquid_level) + head_above(world, pos, tile.liquid);
  return total > kLiquidMaxLevel ? kLiquidMaxLevel : total;
}

bool PressureSystem::passable(const Tile& tile) noexcept {
  if (tile.type == kPressureTileTypeWall) {
    return false;
  }
  return (tile.flags & kPressureTileFlagBlocking) == 0;
}

bool PressureSystem::door(const Tile& tile) noexcept {
  if (tile.type == kPressureTileTypeDoor) {
    return true;
  }
  return (tile.flags & kPressureTileFlagDoor) != 0;
}

int PressureSystem::door_cap() const noexcept {
  const int cap = static_cast<int>(options_.door_units);
  if (cap <= 0) {
    return 0; // герметичная дверь: жидкость не проходит
  }
  return cap > kLiquidMaxLevel ? kLiquidMaxLevel : cap;
}

std::int32_t PressureSystem::cell_of(Vec3i p) const noexcept {
  if (index_.empty() || !in_grid(p)) {
    return -1;
  }
  const std::int32_t slot = index_[linear(p)];
  return slot != 0 ? slot - 1 : -1;
}

std::int32_t PressureSystem::activate(World& world, Vec3i p) {
  const std::size_t slot = linear(p);
  if (index_[slot] != 0) {
    return index_[slot] - 1;
  }

  const Tile& tile = world.at(p);
  Cell cell;
  cell.pos = p;
  cell.fluid = tile.liquid;
  cell.level = tile.liquid_level;
  int pressure = static_cast<int>(cell.level) + head_above(world, p, tile.liquid);
  if (pressure > kLiquidMaxLevel) {
    pressure = kLiquidMaxLevel;
  }
  cell.pressure = static_cast<std::uint16_t>(pressure);
  cell.idle = 0;

  const std::int32_t cell_index = static_cast<std::int32_t>(cells_.size());
  cells_.push_back(cell);
  index_[slot] = cell_index + 1;

  const std::size_t chunk = chunk_linear(chunk_of(p));
  if (chunk_counts_[chunk] == 0) {
    ++awake_chunks_;
  }
  ++chunk_counts_[chunk];
  return cell_index;
}

void PressureSystem::deactivate(std::size_t cell_index) {
  const Vec3i pos = cells_[cell_index].pos;
  index_[linear(pos)] = 0;

  const std::size_t chunk = chunk_linear(chunk_of(pos));
  if (chunk_counts_[chunk] > 0) {
    --chunk_counts_[chunk];
    if (chunk_counts_[chunk] == 0) {
      --awake_chunks_;
    }
  }

  const std::size_t last = cells_.size() - 1;
  if (cell_index != last) {
    cells_[cell_index] = cells_[last];
    index_[linear(cells_[cell_index].pos)] = static_cast<std::int32_t>(cell_index) + 1;
  }
  cells_.pop_back();
}

void PressureSystem::pour(World& world, Vec3i from_pos, Tile& from, std::int32_t from_cell,
                          Vec3i to_pos, Tile& to, std::int32_t to_cell, int units) {
  if (units <= 0 || from.liquid == 0 || from.liquid_level == 0) {
    return;
  }
  if (!passable(from) || !passable(to)) {
    return;
  }
  if (to.liquid != 0 && to.liquid != from.liquid) {
    return; // жидкости не смешиваются
  }
  const int free = kLiquidMaxLevel - static_cast<int>(to.liquid_level);
  if (free <= 0) {
    return;
  }

  int move = units;
  if (move > from.liquid_level) {
    move = from.liquid_level;
  }
  if (move > free) {
    move = free;
  }
  // Дверь ограничивает пропускную способность: один перенос несёт не больше
  // door_units единиц (0 — герметична). Правило общее для боковых переливов,
  // гравитации и equalize(), поэтому затопление через дверь медленнее пролома.
  const bool through_door = door(from) || door(to);
  if (through_door) {
    const int cap = door_cap();
    if (cap == 0) {
      return;
    }
    if (move > cap) {
      move = cap;
    }
  }
  if (move <= 0) {
    return;
  }

  const std::uint8_t fluid = from.liquid;
  const bool dry_target = to.liquid == 0;
  from.liquid_level = static_cast<std::uint8_t>(from.liquid_level - move);
  to.liquid = fluid;
  to.liquid_level = static_cast<std::uint8_t>(to.liquid_level + move);
  if (from.liquid_level == 0) {
    from.liquid = 0;
    ++stats_.drains;
  }
  if (dry_target) {
    ++stats_.floods;
  }
  ++stats_.transfers;
  if (through_door) {
    ++stats_.door_transfers;
  }
  stats_.units_moved += static_cast<std::uint64_t>(move);
  world.mark_dirty(from_pos);
  world.mark_dirty(to_pos);

  if (from_cell >= 0) {
    Cell& cell = cells_[static_cast<std::size_t>(from_cell)];
    cell.idle = 0;
    cell.fluid = from.liquid;
    cell.level = from.liquid_level;
  }
  if (to_cell >= 0) {
    Cell& cell = cells_[static_cast<std::size_t>(to_cell)];
    cell.idle = 0;
    cell.fluid = to.liquid;
    cell.level = to.liquid_level;
  } else {
    activate(world, to_pos);
  }
}

} // namespace nd
