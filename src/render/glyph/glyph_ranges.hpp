#pragma once

// ---------------------------------------------------------------------------
// src/render/glyph/glyph_ranges.hpp — glyph code ranges (M3-RENDER-02).
//
// Zone: src/render/glyph/** (AGENTS.md §2).
//
// `GlyphInstance::glyph` is a uint16 (contracts/render.hpp). There are two
// kinds of codes:
//   * atlas-backed ranges (Ascii..Overlay) live in the 32x32 atlas window
//     0..1023, so the code doubles as the atlas cell index;
//   * direct CP437/Unicode ranges (Cp437) are addressed by code point and are
//     mapped one-to-one by the font, so they may sit above 0x0100 (and above
//     the atlas window) as long as they still fit the uint16 field.
// Ranges partition the space by owner: printable ASCII (terrain today) first,
// then logical blocks for entity/item/UI/overlay glyphs, then the CP437
// symbols already emitted by gameplay overlays. They are sorted, disjoint and
// the static_asserts below fail the build if a later edit breaks that.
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
  Cp437 = 6,
  Count = 7,
};

// Ranges [0, kGlyphAtlasRangeCount) are atlas cells: their codes are also
// 32x32 atlas indices and must stay below kGlyphAtlasSize. Ranges from
// kGlyphAtlasRangeCount on are direct code points (Cp437 today) and only have
// to fit GlyphInstance::glyph (uint16).
inline constexpr std::size_t kGlyphAtlasRangeCount = 6;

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
// renderer emits today is printable ASCII; the blocks above 0x0100 reserve
// room for later owners without changing GlyphInstance. The CP437 block is
// not atlas-backed: its codes are Unicode code points the font maps directly.
inline constexpr std::uint32_t kGlyphAtlasSize = 32u * 32u;

inline constexpr GlyphRange kGlyphRanges[kGlyphRangeCount] = {
    {0x0020, 0x007E}, // Ascii: printable ASCII ('.', '#', '=', ...)
    {0x0100, 0x017F}, // Terrain: atlas cells 256..383
    {0x0180, 0x01FF}, // Entities: units, animals, corpses
    {0x0200, 0x027F}, // Items: ground items, belt cargo
    {0x0280, 0x02FF}, // Ui: frames, cursors, minimap markers
    {0x0300, 0x037F}, // Overlay: jobs/paths/heat/gas overlays
    {0x2190, 0x26FF}, // Cp437: direct symbols (≈ ☺ ☻ ♠ ♣), not atlas cells
};

// CP437/Unicode symbols used by the renderer and gameplay overlays. They are
// direct code points (the font maps them one-to-one), not atlas indices, but
// they still fit GlyphInstance::glyph (uint16).
inline constexpr std::uint16_t kGlyphCp437Approx = 0x2248;      // ≈
inline constexpr std::uint16_t kGlyphCp437Smile = 0x263A;       // ☺
inline constexpr std::uint16_t kGlyphCp437SmileFilled = 0x263B; // ☻
inline constexpr std::uint16_t kGlyphCp437Spade = 0x2660;       // ♠
inline constexpr std::uint16_t kGlyphCp437Club = 0x2663;        // ♣

constexpr const GlyphRange& glyph_range(GlyphRangeId id) noexcept {
  return kGlyphRanges[static_cast<std::size_t>(id)];
}

constexpr bool glyph_in_range(std::uint16_t glyph, GlyphRangeId id) noexcept {
  return static_cast<std::size_t>(id) < kGlyphRangeCount && glyph_range(id).contains(glyph);
}

// True for atlas-backed ranges whose codes are also atlas cell indices.
constexpr bool glyph_range_is_atlas(GlyphRangeId id) noexcept {
  return static_cast<std::size_t>(id) < kGlyphAtlasRangeCount;
}

// True when every range is non-empty, sorted and disjoint; atlas-backed ranges
// additionally stay inside the 32x32 atlas, direct code-point ranges only have
// to fit the uint16 field (guaranteed by the type).
constexpr bool glyph_ranges_valid() noexcept {
  for (std::size_t i = 0; i < kGlyphRangeCount; ++i) {
    const GlyphRange range = kGlyphRanges[i];
    if (!range.valid()) {
      return false;
    }
    if (i < kGlyphAtlasRangeCount && static_cast<std::uint32_t>(range.last) >= kGlyphAtlasSize) {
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

static_assert(kGlyphRangeCount == 7, "glyph range table and GlyphRangeId drifted apart");
static_assert(kGlyphAtlasRangeCount == static_cast<std::size_t>(GlyphRangeId::Cp437),
              "atlas-backed ranges must precede the direct code-point ranges");
static_assert(glyph_ranges_valid(),
              "glyph ranges must be sorted, disjoint and valid for atlas/uint16");
static_assert(glyph_range(GlyphRangeId::Ascii).first == 0x0020,
              "ASCII range must start at the first printable glyph");
static_assert(glyph_range(GlyphRangeId::Cp437).first > glyph_range(GlyphRangeId::Overlay).last,
              "CP437 block must stay above the atlas-backed ranges");
static_assert(glyph_in_range(kGlyphCp437Approx, GlyphRangeId::Cp437) &&
                  glyph_in_range(kGlyphCp437Smile, GlyphRangeId::Cp437) &&
                  glyph_in_range(kGlyphCp437SmileFilled, GlyphRangeId::Cp437) &&
                  glyph_in_range(kGlyphCp437Spade, GlyphRangeId::Cp437) &&
                  glyph_in_range(kGlyphCp437Club, GlyphRangeId::Cp437),
              "CP437 symbols must stay inside the CP437 range");

} // namespace nd
