// src/render/glyph/glyph_renderer.cpp — ASCII glyph renderer core (M3-RENDER-01).
//
// Zone: src/render/glyph/** (AGENTS.md §2). Pure CPU: contracts only, no
// Godot, no allocations outside the owned glyph buffer/pending list.

#include "glyph_renderer.hpp"

#include <algorithm>
#include <cmath>

namespace nd {

namespace {

// Camera coordinates are float; clamp before turning them into tile indices so
// a camera parked far outside the map (or a NaN) cannot overflow int16.
int floor_to_int(float value) noexcept {
  if (std::isnan(value)) {
    return 0;
  }
  double result = std::floor(static_cast<double>(value));
  if (result < -32767.0) {
    result = -32767.0;
  } else if (result > 32767.0) {
    result = 32767.0;
  }
  return static_cast<int>(result);
}

int clamp_i16(int value) noexcept {
  if (value < -32768) {
    return -32768;
  }
  if (value > 32767) {
    return 32767;
  }
  return value;
}

std::uint8_t liquid_color(std::uint8_t liquid) noexcept {
  switch (liquid) {
  case 1: // water
    return static_cast<std::uint8_t>(DfColor::Blue);
  case 2: // lava/magma
    return static_cast<std::uint8_t>(DfColor::LightRed);
  case 3: // oil
    return static_cast<std::uint8_t>(DfColor::Brown);
  case 4: // acid/poison
    return static_cast<std::uint8_t>(DfColor::Green);
  default:
    return static_cast<std::uint8_t>(DfColor::LightCyan);
  }
}

// Material ids are not frozen in the render contract yet. This is a stable
// placeholder mapping: a non-zero material picks a palette colour, and type
// supplies a sensible default when the material is unset.
std::uint8_t material_color(std::uint8_t type, std::uint16_t material) noexcept {
  switch (material) {
  case 0:
    break; // fall through to the type default
  case 1:  // stone
    return static_cast<std::uint8_t>(DfColor::Gray);
  case 2: // dirt/sand
    return static_cast<std::uint8_t>(DfColor::Brown);
  case 3: // wood
    return static_cast<std::uint8_t>(DfColor::Yellow);
  case 4: // metal
    return static_cast<std::uint8_t>(DfColor::White);
  case 5: // glass
    return static_cast<std::uint8_t>(DfColor::LightCyan);
  case 6: // ice
    return static_cast<std::uint8_t>(DfColor::LightBlue);
  case 7: // vegetation
    return static_cast<std::uint8_t>(DfColor::Green);
  default: {
    static constexpr std::uint8_t kCycle[8] = {
        static_cast<std::uint8_t>(DfColor::Gray),   static_cast<std::uint8_t>(DfColor::Brown),
        static_cast<std::uint8_t>(DfColor::White),  static_cast<std::uint8_t>(DfColor::Cyan),
        static_cast<std::uint8_t>(DfColor::Yellow), static_cast<std::uint8_t>(DfColor::Green),
        static_cast<std::uint8_t>(DfColor::Red),    static_cast<std::uint8_t>(DfColor::Blue),
    };
    return kCycle[material % 8u];
  }
  }

  switch (type) {
  case kTileTypeFloor:
    return static_cast<std::uint8_t>(DfColor::Brown);
  case kTileTypeWall:
    return static_cast<std::uint8_t>(DfColor::Gray);
  case kTileTypeRoad:
    return static_cast<std::uint8_t>(DfColor::Yellow);
  case kTileTypeRamp:
    return static_cast<std::uint8_t>(DfColor::Gray);
  case kTileTypeDoor:
    return static_cast<std::uint8_t>(DfColor::LightCyan);
  default:
    return static_cast<std::uint8_t>(DfColor::Gray);
  }
}

} // namespace

// --- GlyphBuffer -----------------------------------------------------------

void GlyphBuffer::resize(int width, int height) {
  width_ = std::max(0, width);
  height_ = std::max(0, height);
  cells_.assign(static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_),
                empty_glyph());
  dirty_ = DirtyRect{};
}

bool GlyphBuffer::set(int x, int y, const GlyphInstance& glyph) noexcept {
  if (x < 0 || y < 0 || x >= width_ || y >= height_) {
    return false;
  }
  GlyphInstance& cell = cells_[index_of(x, y)];
  // Compare fields, not bytes: GlyphInstance has one tail-padding byte and a
  // memcmp would treat indeterminate padding as a change.
  if (cell.glyph == glyph.glyph && cell.fg == glyph.fg && cell.bg == glyph.bg &&
      cell.flags == glyph.flags) {
    return false;
  }
  cell = glyph;
  mark_dirty_cell(x, y);
  return true;
}

void GlyphBuffer::mark_dirty_cell(int x, int y) noexcept {
  if (!dirty_.valid()) {
    dirty_ = DirtyRect{x, y, x, y};
    return;
  }
  if (x < dirty_.x0) {
    dirty_.x0 = x;
  }
  if (y < dirty_.y0) {
    dirty_.y0 = y;
  }
  if (x > dirty_.x1) {
    dirty_.x1 = x;
  }
  if (y > dirty_.y1) {
    dirty_.y1 = y;
  }
}

// --- AsciiRenderer ---------------------------------------------------------

void AsciiRenderer::mark_dirty(Vec3i tile) {
  pending_dirty_.push_back(tile);
}

void AsciiRenderer::render(const World& world, const Camera& camera, int width, int height,
                           RenderSnapshot& out) {
  stats_ = RenderStats{};
  stats_.full_rebuild = true;

  buffer_.resize(width, height);
  const int origin_x = clamp_i16(floor_to_int(camera.center.x) - buffer_.width() / 2);
  const int origin_y = clamp_i16(floor_to_int(camera.center.y) - buffer_.height() / 2);
  origin_ =
      Vec3i{static_cast<std::int16_t>(origin_x), static_cast<std::int16_t>(origin_y), camera.z};

  last_camera_ = camera;
  last_world_size_ = world.size;
  last_width_ = buffer_.width();
  last_height_ = buffer_.height();
  has_last_ = true;

  for (int screen_y = 0; screen_y < last_height_; ++screen_y) {
    const int tile_y = origin_.y + screen_y;
    for (int screen_x = 0; screen_x < last_width_; ++screen_x) {
      write_cell(world, screen_x, screen_y, origin_.x + screen_x, tile_y, camera.z);
    }
  }

  publish(camera, out);
}

bool AsciiRenderer::update(World& world, const Camera& camera, int width, int height,
                           RenderSnapshot& out) {
  if (!layout_matches(camera, width, height, world.size)) {
    render(world, camera, width, height, out);
    return true;
  }

  stats_ = RenderStats{};
  stats_.full_rebuild = false;
  buffer_.clear_dirty();

  const int z = camera.z;

  // 1. Tiles queued explicitly (entity/item glyph changes). Chunk-level world
  //    dirtiness is too coarse for a unit stepping across a floor tile.
  if (!pending_dirty_.empty()) {
    for (const Vec3i& tile : pending_dirty_) {
      if (tile.z != z) {
        continue;
      }
      const int screen_x = static_cast<int>(tile.x) - origin_.x;
      const int screen_y = static_cast<int>(tile.y) - origin_.y;
      if (screen_x < 0 || screen_y < 0 || screen_x >= last_width_ || screen_y >= last_height_) {
        continue;
      }
      write_cell(world, screen_x, screen_y, tile.x, tile.y, z);
    }
    pending_dirty_.clear();
  }

  // 2. World dirty chunks that overlap the visible slice. Only the visible
  //    z-layer of each chunk is touched; the flag is consumed here so the
  //    next update does not rebuild the same chunk again.
  if (z >= 0 && z < world.size.z && last_width_ > 0 && last_height_ > 0) {
    int visible_x0 = origin_.x;
    int visible_y0 = origin_.y;
    int visible_x1 = origin_.x + last_width_ - 1;
    int visible_y1 = origin_.y + last_height_ - 1;
    visible_x0 = std::max(visible_x0, 0);
    visible_y0 = std::max(visible_y0, 0);
    visible_x1 = std::min<int>(visible_x1, world.size.x - 1);
    visible_y1 = std::min<int>(visible_y1, world.size.y - 1);

    if (visible_x0 <= visible_x1 && visible_y0 <= visible_y1) {
      const int chunk_z = z / Chunk::SIZE;
      const int chunk_x0 = visible_x0 / Chunk::SIZE;
      const int chunk_x1 = visible_x1 / Chunk::SIZE;
      const int chunk_y0 = visible_y0 / Chunk::SIZE;
      const int chunk_y1 = visible_y1 / Chunk::SIZE;

      for (int chunk_y = chunk_y0; chunk_y <= chunk_y1; ++chunk_y) {
        for (int chunk_x = chunk_x0; chunk_x <= chunk_x1; ++chunk_x) {
          Chunk* chunk = world.chunk(ChunkPos{static_cast<std::int16_t>(chunk_x),
                                              static_cast<std::int16_t>(chunk_y),
                                              static_cast<std::int16_t>(chunk_z)});
          if (chunk == nullptr || (chunk->flags & kChunkFlagDirty) == 0) {
            continue;
          }

          const int tile_x0 = std::max(visible_x0, chunk_x * Chunk::SIZE);
          const int tile_x1 = std::min(visible_x1, chunk_x * Chunk::SIZE + Chunk::SIZE - 1);
          const int tile_y0 = std::max(visible_y0, chunk_y * Chunk::SIZE);
          const int tile_y1 = std::min(visible_y1, chunk_y * Chunk::SIZE + Chunk::SIZE - 1);

          for (int tile_y = tile_y0; tile_y <= tile_y1; ++tile_y) {
            for (int tile_x = tile_x0; tile_x <= tile_x1; ++tile_x) {
              write_cell(world, tile_x - origin_.x, tile_y - origin_.y, tile_x, tile_y, z);
            }
          }

          chunk->flags &= static_cast<std::uint16_t>(~kChunkFlagDirty);
          ++stats_.chunks_updated;
        }
      }
    }
  }

  if (stats_.glyphs_changed == 0) {
    return false;
  }
  publish(camera, out);
  return true;
}

bool AsciiRenderer::layout_matches(const Camera& camera, int width, int height,
                                   Vec3i world_size) const {
  if (!has_last_) {
    return false;
  }
  if (width != last_width_ || height != last_height_) {
    return false;
  }
  if (camera.z != last_camera_.z || camera.zoom != last_camera_.zoom) {
    return false;
  }
  if (camera.center.x != last_camera_.center.x || camera.center.y != last_camera_.center.y) {
    return false;
  }
  return world_size.x == last_world_size_.x && world_size.y == last_world_size_.y &&
         world_size.z == last_world_size_.z;
}

GlyphInstance AsciiRenderer::base_glyph(const Tile& tile) const {
  GlyphInstance glyph{};
  // Terrain background: floor/wall/empty stay black. Only water tints it.
  glyph.bg = static_cast<std::uint8_t>(DfColor::Black);

  if (tile.liquid != 0 && tile.liquid_level > 0) {
    glyph.glyph = kGlyphLiquid;
    glyph.fg = liquid_color(tile.liquid);
    glyph.flags = kGlyphFlagBold; // all liquids stay bold by default
    if (tile.liquid == kLiquidWaterId) {
      // Shallow water: blue background, not bold; deep water: brighter
      // background and bold. The DF palette has no DarkBlue, so depth also
      // uses bold.
      if (tile.liquid_level >= kLiquidDeepLevel) {
        glyph.bg = static_cast<std::uint8_t>(DfColor::LightBlue);
      } else {
        glyph.bg = static_cast<std::uint8_t>(DfColor::Blue);
        glyph.flags = 0;
      }
    }
  } else if (tile.type == kTileTypeEmpty) {
    if (tile.gas != 0 && tile.gas_conc > 0) {
      glyph.glyph = kGlyphGas;
      glyph.fg = static_cast<std::uint8_t>(DfColor::DarkGray);
    } else {
      glyph.glyph = kGlyphEmpty;
      glyph.fg = static_cast<std::uint8_t>(DfColor::DarkGray);
    }
  } else {
    switch (tile.type) {
    case kTileTypeFloor:
      glyph.glyph = kGlyphFloor;
      break;
    case kTileTypeWall:
      glyph.glyph = kGlyphWall;
      break;
    case kTileTypeRoad:
      glyph.glyph = kGlyphRoad;
      break;
    case kTileTypeRamp:
      glyph.glyph = kGlyphRamp;
      break;
    case kTileTypeDoor:
      glyph.glyph = kGlyphDoor;
      break;
    default:
      // Unknown surface types stay solid until the mapping grows.
      glyph.glyph = kGlyphWall;
      break;
    }
    glyph.fg = material_color(tile.type, tile.material);
  }

  if (!palette_enabled_) {
    glyph.fg = glyph.glyph == kGlyphEmpty ? static_cast<std::uint8_t>(DfColor::DarkGray)
                                          : static_cast<std::uint8_t>(DfColor::Gray);
    glyph.bg = static_cast<std::uint8_t>(DfColor::Black);
    glyph.flags = 0;
  }
  return glyph;
}

GlyphInstance AsciiRenderer::cell_glyph(const World& world, int tile_x, int tile_y,
                                        int tile_z) const {
  if (tile_x < 0 || tile_y < 0 || tile_z < 0 || tile_x >= world.size.x || tile_y >= world.size.y ||
      tile_z >= world.size.z) {
    // Outside the world, including the whole slice when z is out of range.
    return empty_glyph();
  }

  const Vec3i pos{static_cast<std::int16_t>(tile_x), static_cast<std::int16_t>(tile_y),
                  static_cast<std::int16_t>(tile_z)};
  GlyphInstance glyph = base_glyph(world.at(pos));
  if (overlay_.fn != nullptr) {
    overlay_.fn(overlay_.user, pos, glyph);
  }
  return glyph;
}

void AsciiRenderer::write_cell(const World& world, int screen_x, int screen_y, int tile_x,
                               int tile_y, int tile_z) {
  ++stats_.tiles_visited;
  if (buffer_.set(screen_x, screen_y, cell_glyph(world, tile_x, tile_y, tile_z))) {
    ++stats_.glyphs_changed;
  }
}

void AsciiRenderer::publish(const Camera& camera, RenderSnapshot& out) {
  // camera_tile is the top-left visible tile: glyph index (row-major) maps to
  // tile = camera_tile + (x, y) on the snapshot's z slice.
  out.camera_tile = origin_;
  out.z = camera.z;
  out.glyphs = buffer_.cells();
  out.version = ++version_;
}

} // namespace nd
