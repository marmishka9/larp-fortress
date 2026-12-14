#pragma once

// ---------------------------------------------------------------------------
// src/render/glyph/glyph_renderer.hpp — ASCII glyph renderer core (M3-RENDER-01).
//
// Zone: src/render/glyph/** (AGENTS.md §2).
//
// Pure CPU half of the renderer (docs/ARCHITECTURE.md §11): it turns a visible
// slice of a `World` into `RenderSnapshot::glyphs`. No Godot types, no GPU, no
// side effects outside the glyph buffer — the GDExtension/UI side uploads the
// snapshot later.
//
// Pipeline:
//   * `GlyphBuffer` owns a row-major w*h array of `GlyphInstance` plus a dirty
//     rectangle (the changed region of the last update);
//   * `AsciiRenderer::render()` builds the whole visible slice (camera/z/zoom
//     or screen size changed);
//   * `AsciiRenderer::update()` rebuilds only tiles whose chunk is flagged by
//     `World::mark_dirty()` (plus tiles queued with `mark_dirty()` on the
//     renderer) and publishes a snapshot only when a glyph actually changed;
//   * entity/item overlays plug in as one callback so gameplay glyphs win over
//     the terrain glyph without render knowing about components.
//
// Mapping is intentionally data-free (there is no material registry in the
// render contract yet): tile `type` selects the glyph, `material`/`liquid`
// select the palette colour. When the material registry lands, only
// `material_color()`/`liquid_color()` need to change.
//
// Coordinates: one glyph cell == one tile. `Camera::center` is the screen
// centre in tile units, `Camera::z` is the slice, `Camera::zoom` (pixels per
// tile) only participates in change detection — the glyph grid itself is
// always one cell per tile. Tiles outside the world draw as empty ('.'), so a
// camera outside the map is safe.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <vector>

#include "contracts/render.hpp"
#include "contracts/world.hpp"
#include "glyph_palette.hpp"
#include "glyph_ranges.hpp"

namespace nd {

// Glyph atlas codes. The atlas index is the ASCII code so tests, logs and
// tools can read a buffer without a lookup table (the atlas itself is 32x32
// and maps ASCII glyphs one-to-one).
inline constexpr std::uint16_t kGlyphEmpty = '.';
inline constexpr std::uint16_t kGlyphFloor = ',';
inline constexpr std::uint16_t kGlyphWall = '#';
inline constexpr std::uint16_t kGlyphRoad = '=';
inline constexpr std::uint16_t kGlyphRamp = '^';
inline constexpr std::uint16_t kGlyphDoor = '+';
inline constexpr std::uint16_t kGlyphLiquid = '~';
inline constexpr std::uint16_t kGlyphGas = ':';

// Liquid ids and the depth threshold used by the background tint: water is
// liquid 1 (contracts/world.hpp). Levels 0..7; `>= kLiquidDeepLevel` reads as
// deep water and gets the brighter background plus bold, the shallow one a
// plain blue background. Other liquids keep the black terrain background.
inline constexpr std::uint8_t kLiquidWaterId = 1;
inline constexpr std::uint8_t kLiquidDeepLevel = 4;

// Tile `type` ids understood by the built-in mapping (docs/SPEC.md §17).
// Anything else renders as a wall in the material colour, so future tile kinds
// stay visible before the mapping is extended.
inline constexpr std::uint8_t kTileTypeEmpty = 0;
inline constexpr std::uint8_t kTileTypeFloor = 1;
inline constexpr std::uint8_t kTileTypeWall = 2;
inline constexpr std::uint8_t kTileTypeRoad = 3;
inline constexpr std::uint8_t kTileTypeRamp = 4;
inline constexpr std::uint8_t kTileTypeDoor = 5;

// Every built-in glyph is printable ASCII, hence inside the ASCII block of the
// uint16/atlas glyph ranges (glyph_ranges.hpp). This keeps DF compatibility
// while entity/item/UI glyphs later use the reserved blocks above 0x0100.
static_assert(glyph_in_range(kGlyphEmpty, GlyphRangeId::Ascii) &&
                  glyph_in_range(kGlyphFloor, GlyphRangeId::Ascii) &&
                  glyph_in_range(kGlyphWall, GlyphRangeId::Ascii) &&
                  glyph_in_range(kGlyphRoad, GlyphRangeId::Ascii) &&
                  glyph_in_range(kGlyphRamp, GlyphRangeId::Ascii) &&
                  glyph_in_range(kGlyphDoor, GlyphRangeId::Ascii) &&
                  glyph_in_range(kGlyphLiquid, GlyphRangeId::Ascii) &&
                  glyph_in_range(kGlyphGas, GlyphRangeId::Ascii),
              "built-in glyphs must stay inside the ASCII glyph range");

// Render bits stored in GlyphInstance::flags.
inline constexpr std::uint8_t kGlyphFlagBold = 1u << 0;
inline constexpr std::uint8_t kGlyphFlagBlink = 1u << 1;
inline constexpr std::uint8_t kGlyphFlagOverlay = 1u << 2;

// Default empty cell: '.' in dark gray on black.
constexpr GlyphInstance empty_glyph() noexcept {
  GlyphInstance glyph{};
  glyph.glyph = kGlyphEmpty;
  glyph.fg = static_cast<std::uint8_t>(DfColor::DarkGray);
  glyph.bg = static_cast<std::uint8_t>(DfColor::Black);
  return glyph;
}

// Entity/item priority: called after the terrain glyph is built for an
// in-bounds tile. It may overwrite glyph/fg/bg/flags (e.g. draw a unit or an
// item on top of the floor). The callback runs for every visible in-bounds
// cell, so keep it branch-light.
using GlyphOverlayFn = void (*)(void* user, Vec3i tile, GlyphInstance& glyph);

struct GlyphOverlay {
  GlyphOverlayFn fn = nullptr;
  void* user = nullptr;
};

// Dirty rectangle of the glyph buffer since the last publish.
struct DirtyRect {
  int x0 = 0;
  int y0 = 0;
  int x1 = -1;
  int y1 = -1;

  bool valid() const noexcept {
    return x0 <= x1 && y0 <= y1;
  }
};

// Row-major glyph grid owned by the renderer. `set()` tracks the changed
// rectangle so the GPU path can upload only what moved.
class GlyphBuffer {
public:
  void resize(int width, int height);

  int width() const noexcept {
    return width_;
  }
  int height() const noexcept {
    return height_;
  }
  std::size_t size() const noexcept {
    return cells_.size();
  }

  GlyphInstance& at(int x, int y) noexcept {
    return cells_[index_of(x, y)];
  }
  const GlyphInstance& at(int x, int y) const noexcept {
    return cells_[index_of(x, y)];
  }

  const std::vector<GlyphInstance>& cells() const noexcept {
    return cells_;
  }

  // Writes only if the value changed; returns true when the cell was dirty.
  bool set(int x, int y, const GlyphInstance& glyph) noexcept;

  void clear_dirty() noexcept {
    dirty_ = DirtyRect{};
  }
  DirtyRect dirty_rect() const noexcept {
    return dirty_;
  }
  bool dirty() const noexcept {
    return dirty_.valid();
  }

private:
  std::size_t index_of(int x, int y) const noexcept {
    return static_cast<std::size_t>(y) * static_cast<std::size_t>(width_) +
           static_cast<std::size_t>(x);
  }
  void mark_dirty_cell(int x, int y) noexcept;

  int width_ = 0;
  int height_ = 0;
  std::vector<GlyphInstance> cells_;
  DirtyRect dirty_{};
};

// Counters of the most recent render/update call. They are cheap and let a
// test assert that an update touched only the dirty chunk instead of the
// whole screen.
struct RenderStats {
  std::size_t tiles_visited = 0;  // cells whose glyph was (re)computed
  std::size_t glyphs_changed = 0; // cells whose value actually differs
  std::size_t chunks_updated = 0; // world chunks consumed via kChunkFlagDirty
  bool full_rebuild = false;      // true for render()/layout changes
};

// Pure ASCII renderer. Not thread-safe; one instance per WorldView.
//
// Lifecycle: render() once, then update() every frame. update() falls back to
// a full rebuild when width/height, camera (center/z/zoom) or world size
// change, and otherwise consumes the world's dirty chunk flags.
class AsciiRenderer {
public:
  AsciiRenderer() = default;

  void set_overlay(GlyphOverlay overlay) noexcept {
    overlay_ = overlay;
  }
  void set_palette_enabled(bool enabled) noexcept {
    palette_enabled_ = enabled;
  }
  bool palette_enabled() const noexcept {
    return palette_enabled_;
  }

  // Queues a single tile for the next update() even when its chunk is not
  // flagged dirty. Useful for item/entity-driven glyph changes.
  void mark_dirty(Vec3i tile);

  // Full rebuild of the visible slice. Always publishes.
  void render(const World& world, const Camera& camera, int width, int height, RenderSnapshot& out);

  // Incremental rebuild. Returns true (and publishes) only when at least one
  // glyph changed; returns false and leaves `out` untouched otherwise.
  bool update(World& world, const Camera& camera, int width, int height, RenderSnapshot& out);

  const GlyphBuffer& buffer() const noexcept {
    return buffer_;
  }
  const RenderStats& stats() const noexcept {
    return stats_;
  }
  std::uint32_t version() const noexcept {
    return version_;
  }

  // Top-left visible tile of the current buffer (snapshot row 0, column 0).
  Vec3i origin() const noexcept {
    return origin_;
  }
  int width() const noexcept {
    return buffer_.width();
  }
  int height() const noexcept {
    return buffer_.height();
  }

private:
  GlyphInstance base_glyph(const Tile& tile) const;
  GlyphInstance cell_glyph(const World& world, int tile_x, int tile_y, int tile_z) const;

  bool layout_matches(const Camera& camera, int width, int height, Vec3i world_size) const;

  // Recomputes one screen cell from tile coordinates and records the diff.
  void write_cell(const World& world, int screen_x, int screen_y, int tile_x, int tile_y,
                  int tile_z);

  void publish(const Camera& camera, RenderSnapshot& out);

  GlyphBuffer buffer_;
  RenderStats stats_{};
  std::vector<Vec3i> pending_dirty_;

  Camera last_camera_{};
  Vec3i last_world_size_{};
  Vec3i origin_{};
  int last_width_ = 0;
  int last_height_ = 0;
  bool has_last_ = false;
  bool palette_enabled_ = true;
  GlyphOverlay overlay_{};
  std::uint32_t version_ = 0;
};

} // namespace nd
