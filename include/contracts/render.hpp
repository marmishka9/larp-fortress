#pragma once

// ---------------------------------------------------------------------------
// contracts/render.hpp
// Stability: PROVISIONAL (docs/CONTRACTS.md §1.1).
//
// Render receives an immutable COPY of the visible slice; it never reads or
// mutates World directly (docs/ARCHITECTURE.md §11, ADR-0004).
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <vector>

#include "contracts/core.hpp"

namespace nd {

// One glyph of the 32x32 atlas. `fg`/`bg` are palette indices, `flags` render
// bits (bold, blink, overlay).
//
// ABI: the 5-byte logical payload is followed by one byte of tail padding, so
// the object is 6 bytes with 2-byte alignment. This layout is part of the
// render snapshot contract (buffer strides, GPU upload); the asserts below fail
// the build if the ABI or a field order changes.
struct GlyphInstance {
  std::uint16_t glyph = 0;
  std::uint8_t fg = 0;
  std::uint8_t bg = 0;
  std::uint8_t flags = 0;
};
static_assert(sizeof(GlyphInstance) == 6, "GlyphInstance ABI is 6 bytes (5 payload + padding)");
static_assert(alignof(GlyphInstance) == 2, "GlyphInstance alignment is part of the ABI");
static_assert(offsetof(GlyphInstance, glyph) == 0, "GlyphInstance field order is fixed");
static_assert(offsetof(GlyphInstance, fg) == 2, "GlyphInstance field order is fixed");
static_assert(offsetof(GlyphInstance, bg) == 3, "GlyphInstance field order is fixed");
static_assert(offsetof(GlyphInstance, flags) == 4, "GlyphInstance field order is fixed");
static_assert(std::is_trivially_copyable_v<GlyphInstance>,
              "GlyphInstance is uploaded as raw bytes");

struct RenderSnapshot {
  Vec3i camera_tile{};
  std::int16_t z = 0;
  std::vector<GlyphInstance> glyphs; // owned by the snapshot writer
  std::uint32_t version = 0;         // bumped on every published snapshot
};

// Camera works in tile units; `zoom` is pixels per tile (render-side).
struct Camera {
  Vec2f center{};
  std::int16_t z = 0;
  float zoom = 1.0f;
};

} // namespace nd
