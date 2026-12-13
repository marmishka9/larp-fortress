// src/render/glyph/glyph_palette.cpp — palette tables and resolution
// (M3-RENDER-02).
//
// Zone: src/render/glyph/** (AGENTS.md §2). Pure CPU: no Godot, no threads.

#include "glyph_palette.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace nd {

namespace {

std::uint8_t to_byte(float value) noexcept {
  const float clamped = std::clamp(value, 0.0f, 1.0f);
  return static_cast<std::uint8_t>(std::round(clamped * 255.0f));
}

} // namespace

DfRgba correct_color(DfRgba color, const ColorCorrection& correction) noexcept {
  float r = static_cast<float>(color.r) / 255.0f;
  float g = static_cast<float>(color.g) / 255.0f;
  float b = static_cast<float>(color.b) / 255.0f;

  if (correction.gamma != 1.0f) {
    r = std::pow(r, correction.gamma);
    g = std::pow(g, correction.gamma);
    b = std::pow(b, correction.gamma);
  }

  const float luma = 0.2126f * r + 0.7152f * g + 0.0722f * b;
  r = luma + correction.saturation * (r - luma);
  g = luma + correction.saturation * (g - luma);
  b = luma + correction.saturation * (b - luma);

  r = (r - 0.5f) * correction.contrast + 0.5f;
  g = (g - 0.5f) * correction.contrast + 0.5f;
  b = (b - 0.5f) * correction.contrast + 0.5f;

  const float lift = static_cast<float>(correction.lift) / 255.0f;
  r += lift;
  g += lift;
  b += lift;

  return DfRgba{to_byte(r), to_byte(g), to_byte(b), color.a};
}

Palette make_df_palette() noexcept {
  Palette palette{};
  for (std::size_t i = 0; i < kDfColorCount; ++i) {
    palette.colors[i] = kDfPalette[i];
  }
  return palette;
}

Palette make_corrected_palette(const ColorCorrection& correction) noexcept {
  Palette palette{};
  for (std::size_t i = 0; i < kDfColorCount; ++i) {
    palette.colors[i] = correct_color(kDfPalette[i], correction);
  }
  return palette;
}

Palette make_colorblind_palette() noexcept {
  Palette palette{};
  for (std::size_t i = 0; i < kDfColorCount; ++i) {
    palette.colors[i] = kColorblindPalette[i];
  }
  return palette;
}

Palette make_palette(PaletteMode mode) noexcept {
  switch (mode) {
  case PaletteMode::Corrected:
    return make_corrected_palette(kDefaultColorCorrection);
  case PaletteMode::Colorblind:
    return make_colorblind_palette();
  case PaletteMode::Df:
    break;
  }
  return make_df_palette();
}

void resolve_glyph(const Palette& palette, const GlyphInstance& glyph, DfRgba& fg,
                   DfRgba& bg) noexcept {
  fg = palette.at(glyph.fg);
  bg = palette.at(glyph.bg);
}

void resolve_glyphs(const Palette& palette, const GlyphInstance* glyphs, std::size_t count,
                    DfRgba* fg, DfRgba* bg) noexcept {
  for (std::size_t i = 0; i < count; ++i) {
    fg[i] = palette.at(glyphs[i].fg);
    bg[i] = palette.at(glyphs[i].bg);
  }
}

} // namespace nd
