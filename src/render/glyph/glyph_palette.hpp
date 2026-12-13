#pragma once

// ---------------------------------------------------------------------------
// src/render/glyph/glyph_palette.hpp — colour palettes and resolution
// (M3-RENDER-02).
//
// Zone: src/render/glyph/** (AGENTS.md §2).
//
// `GlyphInstance` keeps storing palette *indices* in `fg`/`bg` (the ABI is
// frozen in contracts/render.hpp). This header owns the index -> RGBA8
// resolution used by the GPU/UI side:
//   * DF: the classic 16-colour table, byte-for-byte identical to M3-RENDER-01;
//   * Corrected: DF plus a deterministic gamma/saturation/contrast/lift pass;
//   * Colorblind: DF roles remapped to a colourblind-safe palette, with a
//     separate 5-colour signal table for gameplay overlays.
//
// Resolution is a plain table lookup; `resolve_glyphs()` resolves a whole
// snapshot buffer and stays well inside the 4 ms / 20k glyph CPU budget even
// in a Debug build.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>

#include "contracts/render.hpp"

namespace nd {

// DF 16-colour palette. GlyphInstance stores the index in fg/bg; the RGBA
// table below is what the GPU side (or a screenshot test) resolves it to.
enum class DfColor : std::uint8_t {
  Black = 0,
  Blue = 1,
  Green = 2,
  Cyan = 3,
  Red = 4,
  Magenta = 5,
  Brown = 6,
  Gray = 7,
  DarkGray = 8,
  LightBlue = 9,
  LightGreen = 10,
  LightCyan = 11,
  LightRed = 12,
  LightMagenta = 13,
  Yellow = 14,
  White = 15,
};

inline constexpr std::uint8_t kDfColorCount = 16;

struct DfRgba {
  std::uint8_t r = 0;
  std::uint8_t g = 0;
  std::uint8_t b = 0;
  std::uint8_t a = 255;

  constexpr bool operator==(const DfRgba&) const = default;
};

// Classic DF palette, index == DfColor. Keep in sync with the old mapping:
// fg/bg indices written by AsciiRenderer resolve through this table.
inline constexpr DfRgba kDfPalette[kDfColorCount] = {
    {0, 0, 0, 255},     {0, 0, 170, 255},    {0, 170, 0, 255},    {0, 170, 170, 255},
    {170, 0, 0, 255},   {170, 0, 170, 255},  {170, 85, 0, 255},   {170, 170, 170, 255},
    {85, 85, 85, 255},  {85, 85, 255, 255},  {85, 255, 85, 255},  {85, 255, 255, 255},
    {255, 85, 85, 255}, {255, 85, 255, 255}, {255, 255, 85, 255}, {255, 255, 255, 255},
};

// Deterministic colour correction applied per channel, in this order:
// gamma -> saturation (Rec. 709 luma) -> contrast around 0.5 -> additive lift.
// `gamma` is the exponent (>1 darkens midtones, <1 brightens). Defaults are an
// identity transform.
struct ColorCorrection {
  float gamma = 1.0f;
  float saturation = 1.0f;
  float contrast = 1.0f;
  int lift = 0;

  constexpr bool operator==(const ColorCorrection&) const = default;
};

// Mild correction used by PaletteMode::Corrected: lifts midtones and warms
// saturated colours without changing the DF index mapping.
inline constexpr ColorCorrection kDefaultColorCorrection{0.9f, 1.10f, 1.05f, 0};

// Colourblind-safe DF table (*not* a colour correction): red/green families
// move to the Okabe-Ito hues, neutral shades stay neutral.
inline constexpr DfRgba kColorblindPalette[kDfColorCount] = {
    {0, 0, 0, 255},       // Black
    {0, 114, 178, 255},   // Blue    -> #0072B2
    {0, 158, 115, 255},   // Green   -> #009E73
    {86, 180, 233, 255},  // Cyan    -> #56B4E9
    {213, 94, 0, 255},    // Red     -> #D55E00
    {204, 121, 167, 255}, // Magenta -> #CC79A7
    {230, 159, 0, 255},   // Brown   -> #E69F00
    {187, 187, 187, 255}, // Gray
    {85, 85, 85, 255},    // DarkGray
    {146, 210, 242, 255}, // LightBlue
    {108, 217, 184, 255}, // LightGreen
    {191, 232, 250, 255}, // LightCyan
    {240, 144, 64, 255},  // LightRed
    {232, 184, 208, 255}, // LightMagenta
    {240, 228, 66, 255},  // Yellow  -> #F0E442
    {255, 255, 255, 255}, // White
};

// Five categorical colours for gameplay signals (danger/safe/info/warning/
// magic). The subset is chosen from Okabe-Ito so every pair stays
// distinguishable for the common colour-vision deficiencies.
enum class SignalColor : std::uint8_t {
  Danger = 0,
  Safe = 1,
  Info = 2,
  Warning = 3,
  Magic = 4,
};

inline constexpr std::size_t kSignalColorCount = 5;
inline constexpr DfRgba kSignalPalette[kSignalColorCount] = {
    {213, 94, 0, 255},   // Danger
    {0, 158, 115, 255},  // Safe
    {0, 114, 178, 255},  // Info
    {240, 228, 66, 255}, // Warning
    {204, 121, 167, 255} // Magic
};

enum class PaletteMode : std::uint8_t {
  Df = 0,
  Corrected = 1,
  Colorblind = 2,
};

inline constexpr std::size_t kPaletteModeCount = 3;

// 16-entry lookup table produced by one of the make_*_palette factories.
struct Palette {
  DfRgba colors[kDfColorCount]{};

  // Indices are normally 0..15; modulo keeps a corrupt uint8 index total and
  // matches the old `palette_index % kDfColorCount` behaviour in src/main.cpp.
  constexpr DfRgba at(std::uint8_t index) const noexcept {
    return colors[index % kDfColorCount];
  }
};

// Applies `correction` to one colour. Identity correction returns the input
// unchanged (including alpha).
DfRgba correct_color(DfRgba color, const ColorCorrection& correction) noexcept;

Palette make_df_palette() noexcept;
Palette make_corrected_palette(const ColorCorrection& correction) noexcept;
Palette make_colorblind_palette() noexcept;

// Convenience dispatch: DF, DF + kDefaultColorCorrection, colourblind table.
Palette make_palette(PaletteMode mode) noexcept;

// Resolves one glyph's fg/bg indices into RGBA8. No allocation, no branching
// on the glyph code; safe for the per-frame GPU upload path.
void resolve_glyph(const Palette& palette, const GlyphInstance& glyph, DfRgba& fg,
                   DfRgba& bg) noexcept;

// Bulk resolution used by the renderer/GPU bridge: `count` glyphs in,
// `count` fg and bg colours out. `fg`/`bg` must hold `count` entries.
void resolve_glyphs(const Palette& palette, const GlyphInstance* glyphs, std::size_t count,
                    DfRgba* fg, DfRgba* bg) noexcept;

} // namespace nd
