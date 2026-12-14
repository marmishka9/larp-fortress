// tests/render/glyph/test_palette.cpp — тесты задачи M3-RENDER-02.
//
// Зона: tests/render/glyph/** (AGENTS.md §2). Покрытие:
//   * DF-палитра побайтово совпадает со старым маппингом M3-RENDER-01, а
//     `AsciiRenderer` по-прежнему пишет те же индексы fg для типов/материалов;
//   * цветокоррекция: identity, gamma, saturation, contrast, lift, alpha;
//   * colorblind-палитра: 5 сигнальных цветов попарно различимы (CIE76);
//   * диапазоны глифов отсортированы, не пересекаются; atlas-диапазоны лежат в
//     32x32-атласе, а CP437-символы (≈ ☺ ☻ ♠ ♣) — прямые uint16-коды;
//   * разрешение палитры для 20 000 глифов укладывается в Debug-бюджет < 4 мс.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "contracts/render.hpp"
#include "contracts/world.hpp"
#include "glyph_palette.hpp"
#include "glyph_ranges.hpp"
#include "glyph_renderer.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

constexpr int kWidth = 20;
constexpr int kHeight = 10;

std::size_t cell_index(const nd::RenderSnapshot& snapshot, int width, int tile_x, int tile_y) {
  const int screen_x = tile_x - static_cast<int>(snapshot.camera_tile.x);
  const int screen_y = tile_y - static_cast<int>(snapshot.camera_tile.y);
  if (screen_x < 0 || screen_y < 0 || width <= 0) {
    return static_cast<std::size_t>(-1);
  }
  return static_cast<std::size_t>(screen_y) * static_cast<std::size_t>(width) +
         static_cast<std::size_t>(screen_x);
}

double srgb_to_linear(std::uint8_t channel) {
  const double c = static_cast<double>(channel) / 255.0;
  return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
}

struct Lab {
  double l = 0.0;
  double a = 0.0;
  double b = 0.0;
};

Lab to_lab(nd::DfRgba color) {
  const double r = srgb_to_linear(color.r);
  const double g = srgb_to_linear(color.g);
  const double b = srgb_to_linear(color.b);

  // sRGB -> XYZ (D65), then normalise by the D65 white point.
  const double x = (0.4124564 * r + 0.3575761 * g + 0.1804375 * b) / 0.95047;
  const double y = 0.2126729 * r + 0.7151522 * g + 0.0721750 * b;
  const double z = (0.0193339 * r + 0.1191920 * g + 0.9503041 * b) / 1.08883;

  const auto f = [](double t) {
    return t > 0.008856451679035631 ? std::cbrt(t) : 7.787037037037035 * t + 0.13793103448275862;
  };
  const double fx = f(x);
  const double fy = f(y);
  const double fz = f(z);
  return Lab{116.0 * fy - 16.0, 500.0 * (fx - fy), 200.0 * (fy - fz)};
}

double delta_e76(const Lab& first, const Lab& second) {
  const double dl = first.l - second.l;
  const double da = first.a - second.a;
  const double db = first.b - second.b;
  return std::sqrt(dl * dl + da * da + db * db);
}

} // namespace

TEST_CASE("render_glyph: DF palette keeps the legacy mapping", "[render_glyph]") {
  const nd::Palette palette = nd::make_palette(nd::PaletteMode::Df);
  for (std::size_t i = 0; i < nd::kDfColorCount; ++i) {
    REQUIRE(palette.colors[i] == nd::kDfPalette[i]);
  }

  // Spot checks of the classic DF values; index -> RGBA must not drift.
  REQUIRE(palette.at(static_cast<std::uint8_t>(nd::DfColor::Black)) == nd::DfRgba{0, 0, 0, 255});
  REQUIRE(palette.at(static_cast<std::uint8_t>(nd::DfColor::Red)) == nd::DfRgba{170, 0, 0, 255});
  REQUIRE(palette.at(static_cast<std::uint8_t>(nd::DfColor::Brown)) == nd::DfRgba{170, 85, 0, 255});
  REQUIRE(palette.at(static_cast<std::uint8_t>(nd::DfColor::LightCyan)) ==
          nd::DfRgba{85, 255, 255, 255});
  REQUIRE(palette.at(static_cast<std::uint8_t>(nd::DfColor::White)) ==
          nd::DfRgba{255, 255, 255, 255});

  // Out-of-range uint8 indices stay total (same modulo as src/main.cpp).
  REQUIRE(palette.at(200) == nd::kDfPalette[200 % nd::kDfColorCount]);
}

TEST_CASE("render_glyph: ascii renderer keeps writing legacy DF indices", "[render_glyph]") {
  nd::World world;
  world.size = {32, 32, 32};

  world.at({5, 10, 0}).type = nd::kTileTypeFloor;
  nd::Tile& wall = world.at({6, 10, 0});
  wall.type = nd::kTileTypeWall;
  wall.material = 4; // metal -> White
  world.at({7, 10, 0}).type = nd::kTileTypeRoad;
  world.at({8, 10, 0}).type = nd::kTileTypeRamp;
  world.at({9, 10, 0}).type = nd::kTileTypeDoor;
  nd::Tile& water = world.at({10, 10, 0});
  water.liquid = 1;
  water.liquid_level = 1;
  nd::Tile& lava = world.at({11, 10, 0});
  lava.liquid = 2;
  lava.liquid_level = 1;
  nd::Tile& gas = world.at({12, 10, 0});
  gas.gas = 1;
  gas.gas_conc = 1;
  world.at({13, 10, 0}).type = 200; // unknown surface -> wall

  nd::AsciiRenderer renderer;
  nd::Camera camera{};
  camera.center = {10.0f, 10.0f};
  camera.z = 0;

  nd::RenderSnapshot snapshot;
  renderer.render(world, camera, kWidth, kHeight, snapshot);

  const auto fg_at = [&](int x) {
    const std::size_t index = cell_index(snapshot, kWidth, x, 10);
    REQUIRE(index < snapshot.glyphs.size());
    return snapshot.glyphs[index].fg;
  };

  REQUIRE(snapshot.glyphs[cell_index(snapshot, kWidth, 5, 10)].glyph == nd::kGlyphFloor);
  REQUIRE(fg_at(5) == static_cast<std::uint8_t>(nd::DfColor::Brown));
  REQUIRE(snapshot.glyphs[cell_index(snapshot, kWidth, 6, 10)].glyph == nd::kGlyphWall);
  REQUIRE(fg_at(6) == static_cast<std::uint8_t>(nd::DfColor::White));
  REQUIRE(fg_at(7) == static_cast<std::uint8_t>(nd::DfColor::Yellow));
  REQUIRE(fg_at(8) == static_cast<std::uint8_t>(nd::DfColor::Gray));
  REQUIRE(fg_at(9) == static_cast<std::uint8_t>(nd::DfColor::LightCyan));
  REQUIRE(snapshot.glyphs[cell_index(snapshot, kWidth, 10, 10)].glyph == nd::kGlyphLiquid);
  REQUIRE(fg_at(10) == static_cast<std::uint8_t>(nd::DfColor::Blue));
  REQUIRE(fg_at(11) == static_cast<std::uint8_t>(nd::DfColor::LightRed));
  REQUIRE(snapshot.glyphs[cell_index(snapshot, kWidth, 12, 10)].glyph == nd::kGlyphGas);
  REQUIRE(fg_at(12) == static_cast<std::uint8_t>(nd::DfColor::DarkGray));
  REQUIRE(snapshot.glyphs[cell_index(snapshot, kWidth, 13, 10)].glyph == nd::kGlyphWall);
  REQUIRE(fg_at(13) == static_cast<std::uint8_t>(nd::DfColor::Gray));
}

TEST_CASE("render_glyph: color correction is deterministic", "[render_glyph]") {
  const nd::ColorCorrection identity{};
  for (std::size_t i = 0; i < nd::kDfColorCount; ++i) {
    REQUIRE(nd::correct_color(nd::kDfPalette[i], identity) == nd::kDfPalette[i]);
  }

  const nd::DfRgba gray{128, 128, 128, 128};
  // gamma < 1 lifts midtones; alpha is never touched.
  const nd::DfRgba lifted = nd::correct_color(gray, nd::ColorCorrection{0.5f, 1.0f, 1.0f, 0});
  REQUIRE(lifted.r > gray.r);
  REQUIRE(lifted.r == lifted.g);
  REQUIRE(lifted.g == lifted.b);
  REQUIRE(lifted.a == gray.a);

  const nd::DfRgba desaturated =
      nd::correct_color(nd::kDfPalette[static_cast<std::size_t>(nd::DfColor::Red)],
                        nd::ColorCorrection{1.0f, 0.0f, 1.0f, 0});
  REQUIRE(desaturated.r == desaturated.g);
  REQUIRE(desaturated.g == desaturated.b);

  const nd::DfRgba low =
      nd::correct_color({64, 64, 64, 255}, nd::ColorCorrection{1.0f, 1.0f, 2.0f, 0});
  const nd::DfRgba high =
      nd::correct_color({192, 192, 192, 255}, nd::ColorCorrection{1.0f, 1.0f, 2.0f, 0});
  REQUIRE(low.r < 64);
  REQUIRE(high.r > 192);

  const nd::DfRgba lit =
      nd::correct_color({10, 10, 10, 255}, nd::ColorCorrection{1.0f, 1.0f, 1.0f, 20});
  REQUIRE(lit.r >= 29);

  const nd::Palette corrected = nd::make_palette(nd::PaletteMode::Corrected);
  bool differs = false;
  for (std::size_t i = 0; i < nd::kDfColorCount; ++i) {
    differs = differs || !(corrected.colors[i] == nd::kDfPalette[i]);
  }
  REQUIRE(differs);
}

TEST_CASE("render_glyph: colorblind signal palette has five distinguishable colours",
          "[render_glyph]") {
  REQUIRE(nd::kSignalColorCount == 5);

  // Every signal colour is a real entry of the colourblind DF table, so
  // overlays and terrain share the same safe hues.
  const nd::Palette palette = nd::make_palette(nd::PaletteMode::Colorblind);
  REQUIRE(palette.at(static_cast<std::uint8_t>(nd::DfColor::Red)) ==
          nd::kSignalPalette[static_cast<std::size_t>(nd::SignalColor::Danger)]);
  REQUIRE(palette.at(static_cast<std::uint8_t>(nd::DfColor::Green)) ==
          nd::kSignalPalette[static_cast<std::size_t>(nd::SignalColor::Safe)]);
  REQUIRE(palette.at(static_cast<std::uint8_t>(nd::DfColor::Blue)) ==
          nd::kSignalPalette[static_cast<std::size_t>(nd::SignalColor::Info)]);
  REQUIRE(palette.at(static_cast<std::uint8_t>(nd::DfColor::Yellow)) ==
          nd::kSignalPalette[static_cast<std::size_t>(nd::SignalColor::Warning)]);
  REQUIRE(palette.at(static_cast<std::uint8_t>(nd::DfColor::Magenta)) ==
          nd::kSignalPalette[static_cast<std::size_t>(nd::SignalColor::Magic)]);

  // CIE76 ΔE >= 20 for every pair: visibly different, not just unequal bytes.
  for (std::size_t first = 0; first < nd::kSignalColorCount; ++first) {
    for (std::size_t second = first + 1; second < nd::kSignalColorCount; ++second) {
      REQUIRE(delta_e76(to_lab(nd::kSignalPalette[first]), to_lab(nd::kSignalPalette[second])) >=
              20.0);
    }
  }
}

TEST_CASE("render_glyph: glyph ranges fit uint16 and the atlas", "[render_glyph]") {
  REQUIRE(nd::glyph_ranges_valid());
  REQUIRE(nd::kGlyphRangeCount == 7);
  REQUIRE(nd::kGlyphAtlasRangeCount == 6);
  REQUIRE(nd::kGlyphAtlasSize == 1024);

  for (std::size_t i = 0; i < nd::kGlyphRangeCount; ++i) {
    const nd::GlyphRange range = nd::kGlyphRanges[i];
    const auto id = static_cast<nd::GlyphRangeId>(i);
    REQUIRE(range.valid());
    REQUIRE(range.size() > 0);
    if (nd::glyph_range_is_atlas(id)) {
      REQUIRE(static_cast<std::uint32_t>(range.last) < nd::kGlyphAtlasSize);
    } else {
      // Direct code-point block: outside the atlas, still a uint16 code.
      REQUIRE(range.first > nd::kGlyphRanges[nd::kGlyphAtlasRangeCount - 1].last);
    }
    REQUIRE(nd::glyph_in_range(range.first, id));
    REQUIRE(nd::glyph_in_range(range.last, id));
    REQUIRE_FALSE(nd::glyph_in_range(static_cast<std::uint16_t>(range.first - 1), id));
    if (i > 0) {
      REQUIRE(range.first > nd::kGlyphRanges[i - 1].last);
    }
  }

  // Built-in ASCII glyphs live in the Ascii block; far-away uint16 codes are
  // outside every reserved range.
  REQUIRE(nd::glyph_in_range(nd::kGlyphEmpty, nd::GlyphRangeId::Ascii));
  REQUIRE(nd::glyph_in_range(nd::kGlyphGas, nd::GlyphRangeId::Ascii));
  REQUIRE_FALSE(nd::glyph_in_range(0xFFFF, nd::GlyphRangeId::Ascii));
  REQUIRE_FALSE(nd::glyph_in_range(0x0100, nd::GlyphRangeId::Ascii));
  REQUIRE(nd::glyph_in_range(0x0100, nd::GlyphRangeId::Terrain));
}

TEST_CASE("render_glyph: CP437 symbols are direct uint16 code points", "[render_glyph]") {
  using nd::GlyphRangeId;

  const std::uint16_t cp437[] = {
      nd::kGlyphCp437Club,  nd::kGlyphCp437Spade,       nd::kGlyphCp437Approx,
      nd::kGlyphCp437Smile, nd::kGlyphCp437SmileFilled,
  };
  for (const std::uint16_t glyph : cp437) {
    REQUIRE(glyph > 0x007F); // above printable ASCII
    REQUIRE(static_cast<std::uint32_t>(glyph) >= nd::kGlyphAtlasSize);
    REQUIRE(nd::glyph_in_range(glyph, GlyphRangeId::Cp437));
    REQUIRE_FALSE(nd::glyph_in_range(glyph, GlyphRangeId::Ascii));
    for (std::size_t i = 0; i < nd::kGlyphAtlasRangeCount; ++i) {
      REQUIRE_FALSE(nd::glyph_in_range(glyph, static_cast<GlyphRangeId>(i)));
    }
  }

  // Exact code points from the CP437 set (no drift in the constants).
  REQUIRE(nd::kGlyphCp437Approx == 0x2248);
  REQUIRE(nd::kGlyphCp437Smile == 0x263A);
  REQUIRE(nd::kGlyphCp437SmileFilled == 0x263B);
  REQUIRE(nd::kGlyphCp437Spade == 0x2660);
  REQUIRE(nd::kGlyphCp437Club == 0x2663);

  const nd::GlyphRange& cp437_range = nd::glyph_range(GlyphRangeId::Cp437);
  REQUIRE(cp437_range.first > nd::glyph_range(GlyphRangeId::Overlay).last);
  REQUIRE(cp437_range.last < 0xFFFF);
  REQUIRE(nd::glyph_range_is_atlas(GlyphRangeId::Overlay));
  REQUIRE_FALSE(nd::glyph_range_is_atlas(GlyphRangeId::Cp437));
}

TEST_CASE("render_glyph: 20000 glyph palette lookups fit the Debug budget", "[render_glyph]") {
  constexpr std::size_t kGlyphCount = 20000;
  std::vector<nd::GlyphInstance> glyphs(kGlyphCount);
  for (std::size_t i = 0; i < kGlyphCount; ++i) {
    glyphs[i].glyph = static_cast<std::uint16_t>('A' + (i % 26));
    glyphs[i].fg = static_cast<std::uint8_t>((i * 7) % nd::kDfColorCount);
    glyphs[i].bg = static_cast<std::uint8_t>((i * 13) % nd::kDfColorCount);
  }

  const nd::Palette palette = nd::make_palette(nd::PaletteMode::Colorblind);
  std::vector<nd::DfRgba> fg(kGlyphCount);
  std::vector<nd::DfRgba> bg(kGlyphCount);

  nd::resolve_glyphs(palette, glyphs.data(), glyphs.size(), fg.data(), bg.data()); // warm-up
  REQUIRE(fg[17] == palette.at(glyphs[17].fg));
  REQUIRE(bg[17] == palette.at(glyphs[17].bg));

  double best_ms = 1.0e9;
  for (int run = 0; run < 5; ++run) {
    const auto start = std::chrono::steady_clock::now();
    nd::resolve_glyphs(palette, glyphs.data(), glyphs.size(), fg.data(), bg.data());
    const auto end = std::chrono::steady_clock::now();
    const double elapsed_ms = std::chrono::duration<double, std::milli>(end - start).count();
    best_ms = std::min(best_ms, elapsed_ms);
  }
  REQUIRE(best_ms < 4.0);
}
