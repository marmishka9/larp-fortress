#pragma once

// ---------------------------------------------------------------------------
// contracts/render.hpp
// Stability: PROVISIONAL (docs/CONTRACTS.md §1.1).
//
// Render receives an immutable COPY of the visible slice; it never reads or
// mutates World directly (docs/ARCHITECTURE.md §11, ADR-0004).
// ---------------------------------------------------------------------------

#include <cstdint>
#include <vector>

#include "contracts/core.hpp"

namespace nd {

// One glyph of the 32x32 atlas. `fg`/`bg` are palette indices, `flags` render
// bits (bold, blink, overlay). Logical payload is 5 bytes; sizeof may be 6 due
// to alignment — do not rely on sizeof for buffer sizes.
struct GlyphInstance {
  std::uint16_t glyph = 0;
  std::uint8_t fg = 0;
  std::uint8_t bg = 0;
  std::uint8_t flags = 0;
};

struct RenderSnapshot {
  Vec3i camera_tile{};
  std::int16_t z = 0;
  std::vector<GlyphInstance> glyphs;  // owned by the snapshot writer
  std::uint32_t version = 0;          // bumped on every published snapshot
};

// Camera works in tile units; `zoom` is pixels per tile (render-side).
struct Camera {
  Vec2f center{};
  std::int16_t z = 0;
  float zoom = 1.0f;
};

}  // namespace nd
