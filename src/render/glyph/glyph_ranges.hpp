#pragma once

// ---------------------------------------------------------------------------
// src/render/glyph/glyph_ranges.hpp — glyph code ranges (M3-RENDER-02).
//
// Zone: src/render/glyph/** (AGENTS.md §2).
//
// `GlyphInstance::glyph` is a uint16 (contracts/render.hpp). The 32x32 atlas
// only has 1024 cells, so every glyph the renderer emits must fit both the
// atlas and the uint16 field. Ranges below partition that space by owner:
// printable ASCII (terrain today) first, then logical blocks for future
// entity/item/UI/overlay glyphs. They are sorted, disjoint and stay inside the
// 0..1023 atlas window; the static_asserts below fail the build if a later
// edit breaks that.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>

namespace nd {

// Half-open owner id; `Count` doubles as the array length.
enum class GlyphRangeId : std::uint8_t {
  Ascii = 0,
  Terrain = 1,
  Entities = 2,
  Items = 3,
  Ui = 4,
  Overlay = 5,
  Count = 6,
};

inline constexpr std::size_t kGlyphRangeCount = static_cast<std::size_t>(GlyphRangeId::Count);

struct GlyphRange {
  std::uint16_t first = 0;
  std::uint16_t last = 0;

  constexpr bool valid() const noexcept {
    return first <= last;
  }
  constexpr bool contains(std::uint16_t glyph) const noexcept {
    return glyph >= first && glyph <= last;
  }
  constexpr std::uint32_t size() const noexcept {
    return static_cast<std::uint32_t>(last) - static_cast<std::uint32_t>(first) + 1u;
  }
};

// 32x32 atlas: glyph codes 0..1023 are addressable cells. Everything the
// renderer emits today is printable ASCII; blocks above 0x0100 reserve room
// for later owners without changing GlyphInstance.
inline constexpr std::uint32_t kGlyphAtlasSize = 32u * 32u;

inline constexpr GlyphRange kGlyphRanges[kGlyphRangeCount] = {
    {0x0020, 0x007E}, // Ascii: printable ASCII ('.', '#', '=', ...)
    {0x0100, 0x017F}, // Terrain: atlas cells 256..383
    {0x0180, 0x01FF}, // Entities: units, animals, corpses
    {0x0200, 0x027F}, // Items: ground items, belt cargo
    {0x0280, 0x02FF}, // Ui: frames, cursors, minimap markers
    {0x0300, 0x037F}, // Overlay: jobs/paths/heat/gas overlays
};

constexpr const GlyphRange& glyph_range(GlyphRangeId id) noexcept {
  return kGlyphRanges[static_cast<std::size_t>(id)];
}

constexpr bool glyph_in_range(std::uint16_t glyph, GlyphRangeId id) noexcept {
  return static_cast<std::size_t>(id) < kGlyphRangeCount && glyph_range(id).contains(glyph);
}

// True when every range is non-empty, sorted, disjoint and fits the uint16
// field; also checks that all blocks stay inside the 32x32 atlas.
constexpr bool glyph_ranges_valid() noexcept {
  for (std::size_t i = 0; i < kGlyphRangeCount; ++i) {
    const GlyphRange range = kGlyphRanges[i];
    if (!range.valid()) {
      return false;
    }
    if (static_cast<std::uint32_t>(range.last) >= kGlyphAtlasSize) {
      return false;
    }
  }
  for (std::size_t i = 1; i < kGlyphRangeCount; ++i) {
    if (kGlyphRanges[i].first <= kGlyphRanges[i - 1].last) {
      return false;
    }
  }
  return true;
}

static_assert(kGlyphRangeCount == 6, "glyph range table and GlyphRangeId drifted apart");
static_assert(glyph_ranges_valid(),
              "glyph ranges must be sorted, disjoint and inside the 32x32 atlas/uint16");
static_assert(glyph_range(GlyphRangeId::Ascii).first == 0x0020,
              "ASCII range must start at the first printable glyph");

} // namespace nd
