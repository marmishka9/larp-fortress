// tests/render/glyph/test_glyph_renderer.cpp — тесты задачи M3-RENDER-01.
//
// Зона: tests/render/glyph/** (AGENTS.md §2). Покрытие:
//   * мир 32^3, экран 20x10: буфер ровно 20x10, все глифы внутри палитры,
//     z-срез берёт тайлы правильного слоя;
//   * копание тайла с `World::mark_dirty` меняет ровно один глиф, полный
//     пересбор не выполняется; повторный update без грязи ничего не публикует;
//   * `AsciiRenderer::mark_dirty` даёт тайловую гранулярность (для сущностей);
//   * вода получает синий фон, глубокая (liquid_level >= kLiquidDeepLevel) —
//     LightBlue/bold; пол и стены остаются на чёрном фоне, fg не меняется;
//   * 20 000 глифов (200x100, с водой в смеси) укладываются в бюджет < 4 мс на
//     лучшем из нескольких прогонов (docs/ARCHITECTURE.md §11);
//   * камера за границей мира и z вне мира не падают и дают '.';
//   * overlay-колбэк перекрывает глиф тайла (приоритет сущностей/предметов);
//   * флаг палитры переключает DF-цвета и монохром.

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>

#include "contracts/render.hpp"
#include "contracts/world.hpp"
#include "glyph_renderer.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

constexpr int kWidth = 20;
constexpr int kHeight = 10;

bool same_glyph(const nd::GlyphInstance& a, const nd::GlyphInstance& b) {
  return a.glyph == b.glyph && a.fg == b.fg && a.bg == b.bg && a.flags == b.flags;
}

// Index of tile (tile_x, tile_y) in a row-major snapshot built from
// `snapshot.camera_tile` (top-left visible tile).
std::size_t cell_index(const nd::RenderSnapshot& snapshot, int width, int tile_x, int tile_y) {
  const int screen_x = tile_x - static_cast<int>(snapshot.camera_tile.x);
  const int screen_y = tile_y - static_cast<int>(snapshot.camera_tile.y);
  if (screen_x < 0 || screen_y < 0 || width <= 0) {
    return static_cast<std::size_t>(-1);
  }
  return static_cast<std::size_t>(screen_y) * static_cast<std::size_t>(width) +
         static_cast<std::size_t>(screen_x);
}

void draw_unit_overlay(void* user, nd::Vec3i tile, nd::GlyphInstance& glyph) {
  (void)user;
  if (tile.x == 10 && tile.y == 10 && tile.z == 0) {
    glyph.glyph = '@';
    glyph.fg = static_cast<std::uint8_t>(nd::DfColor::White);
    glyph.flags = static_cast<std::uint8_t>(glyph.flags | nd::kGlyphFlagOverlay);
  }
}

} // namespace

TEST_CASE("render_glyph: 20x10 slice of a 32^3 world stays in bounds", "[render_glyph]") {
  nd::World world;
  world.size = {32, 32, 32};
  world.at({10, 10, 5}).type = nd::kTileTypeWall;
  world.at({10, 10, 6}).type = nd::kTileTypeFloor;

  nd::AsciiRenderer renderer;
  nd::Camera camera{};
  camera.center = {10.0f, 10.0f};
  camera.z = 5;
  camera.zoom = 1.0f;

  nd::RenderSnapshot snapshot;
  renderer.render(world, camera, kWidth, kHeight, snapshot);

  REQUIRE(snapshot.glyphs.size() == static_cast<std::size_t>(kWidth * kHeight));
  REQUIRE(snapshot.z == 5);
  REQUIRE(renderer.width() == kWidth);
  REQUIRE(renderer.height() == kHeight);
  REQUIRE(snapshot.camera_tile.x == 0);
  REQUIRE(snapshot.camera_tile.y == 5);

  for (const nd::GlyphInstance& glyph : snapshot.glyphs) {
    REQUIRE(glyph.fg < nd::kDfColorCount);
    REQUIRE(glyph.bg < nd::kDfColorCount);
  }

  const std::size_t wall_index = cell_index(snapshot, kWidth, 10, 10);
  REQUIRE(wall_index < snapshot.glyphs.size());
  REQUIRE(snapshot.glyphs[wall_index].glyph == nd::kGlyphWall);

  // The same (x, y) on z=6 is a floor: the z slice selects the right layer.
  camera.z = 6;
  nd::RenderSnapshot upper;
  renderer.render(world, camera, kWidth, kHeight, upper);
  REQUIRE(upper.z == 6);
  const std::size_t floor_index = cell_index(upper, kWidth, 10, 10);
  REQUIRE(floor_index < upper.glyphs.size());
  REQUIRE(upper.glyphs[floor_index].glyph == nd::kGlyphFloor);

  // z=7 has no authored tiles: empty, not a stale copy of another slice.
  camera.z = 7;
  nd::RenderSnapshot empty;
  renderer.render(world, camera, kWidth, kHeight, empty);
  const std::size_t empty_index = cell_index(empty, kWidth, 10, 10);
  REQUIRE(empty_index < empty.glyphs.size());
  REQUIRE(empty.glyphs[empty_index].glyph == nd::kGlyphEmpty);
}

TEST_CASE("render_glyph: digging a tile changes only the dirty glyph", "[render_glyph]") {
  nd::World world;
  world.size = {32, 32, 32};

  nd::AsciiRenderer renderer;
  nd::Camera camera{};
  camera.center = {10.0f, 10.0f};
  camera.z = 0;

  nd::RenderSnapshot before;
  renderer.render(world, camera, kWidth, kHeight, before);
  REQUIRE(before.glyphs.size() == static_cast<std::size_t>(kWidth * kHeight));
  for (const nd::GlyphInstance& glyph : before.glyphs) {
    REQUIRE(glyph.glyph == nd::kGlyphEmpty);
  }

  // Dig: a fresh tile becomes a floor and the world flags its chunk dirty.
  world.at({10, 10, 0}).type = nd::kTileTypeFloor;
  world.mark_dirty({10, 10, 0});

  nd::RenderSnapshot after;
  REQUIRE(renderer.update(world, camera, kWidth, kHeight, after));
  REQUIRE(after.version > before.version);
  REQUIRE(after.glyphs.size() == before.glyphs.size());
  REQUIRE(renderer.stats().full_rebuild == false);
  REQUIRE(renderer.stats().chunks_updated == 1);
  REQUIRE(renderer.stats().glyphs_changed == 1);

  const std::size_t dug = cell_index(after, kWidth, 10, 10);
  std::size_t changed = 0;
  for (std::size_t i = 0; i < after.glyphs.size(); ++i) {
    if (!same_glyph(before.glyphs[i], after.glyphs[i])) {
      ++changed;
      REQUIRE(i == dug);
    }
  }
  REQUIRE(changed == 1);
  REQUIRE(after.glyphs[dug].glyph == nd::kGlyphFloor);

  // Nothing was flagged since: update is a no-op and publishes nothing.
  const std::uint32_t published_version = after.version;
  nd::RenderSnapshot idle = after;
  REQUIRE_FALSE(renderer.update(world, camera, kWidth, kHeight, idle));
  REQUIRE(idle.version == published_version);

  // Entity/item updates are tile-granular through the renderer queue.
  world.at({11, 10, 0}).type = nd::kTileTypeDoor;
  renderer.mark_dirty({11, 10, 0});
  nd::RenderSnapshot door;
  REQUIRE(renderer.update(world, camera, kWidth, kHeight, door));
  REQUIRE(renderer.stats().chunks_updated == 0);
  REQUIRE(renderer.stats().tiles_visited == 1);
  REQUIRE(renderer.stats().glyphs_changed == 1);
  const std::size_t door_index = cell_index(door, kWidth, 11, 10);
  REQUIRE(door_index < door.glyphs.size());
  REQUIRE(door.glyphs[door_index].glyph == nd::kGlyphDoor);
}

TEST_CASE("render_glyph: water background encodes depth", "[render_glyph]") {
  nd::World world;
  world.size = {32, 32, 32};
  world.at({5, 10, 0}).type = nd::kTileTypeFloor;
  world.at({6, 10, 0}).type = nd::kTileTypeWall;
  nd::Tile& shallow = world.at({7, 10, 0});
  shallow.liquid = nd::kLiquidWaterId;
  shallow.liquid_level = 1;
  nd::Tile& deep = world.at({8, 10, 0});
  deep.liquid = nd::kLiquidWaterId;
  deep.liquid_level = nd::kLiquidDeepLevel;
  nd::Tile& deep_full = world.at({9, 10, 0});
  deep_full.liquid = nd::kLiquidWaterId;
  deep_full.liquid_level = 7;
  nd::Tile& lava = world.at({10, 10, 0});
  lava.liquid = 2;
  lava.liquid_level = 7;

  nd::AsciiRenderer renderer;
  nd::Camera camera{};
  camera.center = {10.0f, 10.0f};
  camera.z = 0;

  nd::RenderSnapshot snapshot;
  renderer.render(world, camera, kWidth, kHeight, snapshot);

  const auto glyph_at = [&](int x) -> const nd::GlyphInstance& {
    const std::size_t index = cell_index(snapshot, kWidth, x, 10);
    REQUIRE(index < snapshot.glyphs.size());
    return snapshot.glyphs[index];
  };

  // Floor and wall keep the black background and the legacy fg.
  REQUIRE(glyph_at(5).glyph == nd::kGlyphFloor);
  REQUIRE(glyph_at(5).bg == static_cast<std::uint8_t>(nd::DfColor::Black));
  REQUIRE(glyph_at(5).fg == static_cast<std::uint8_t>(nd::DfColor::Brown));
  REQUIRE(glyph_at(6).glyph == nd::kGlyphWall);
  REQUIRE(glyph_at(6).bg == static_cast<std::uint8_t>(nd::DfColor::Black));
  REQUIRE(glyph_at(6).fg == static_cast<std::uint8_t>(nd::DfColor::Gray));

  // Shallow water: blue background, plain (not bold), fg untouched.
  REQUIRE(glyph_at(7).glyph == nd::kGlyphLiquid);
  REQUIRE(glyph_at(7).fg == static_cast<std::uint8_t>(nd::DfColor::Blue));
  REQUIRE(glyph_at(7).bg == static_cast<std::uint8_t>(nd::DfColor::Blue));
  REQUIRE((glyph_at(7).flags & nd::kGlyphFlagBold) == 0);

  // Deep water at and above the threshold: brighter background plus bold.
  for (const int x : {8, 9}) {
    REQUIRE(glyph_at(x).glyph == nd::kGlyphLiquid);
    REQUIRE(glyph_at(x).fg == static_cast<std::uint8_t>(nd::DfColor::Blue));
    REQUIRE(glyph_at(x).bg == static_cast<std::uint8_t>(nd::DfColor::LightBlue));
    REQUIRE((glyph_at(x).flags & nd::kGlyphFlagBold) != 0);
  }

  // Only water tints the background: other liquids stay black and keep the
  // legacy bold flag.
  REQUIRE(glyph_at(10).glyph == nd::kGlyphLiquid);
  REQUIRE(glyph_at(10).fg == static_cast<std::uint8_t>(nd::DfColor::LightRed));
  REQUIRE(glyph_at(10).bg == static_cast<std::uint8_t>(nd::DfColor::Black));
  REQUIRE((glyph_at(10).flags & nd::kGlyphFlagBold) != 0);
}

TEST_CASE("render_glyph: 20000 glyphs fit the CPU budget", "[render_glyph]") {
  nd::World world;
  world.size = {256, 128, 16};

  // Fill the visible 200x100 slice at z=0 with varied surface/material pairs
  // and a water column every 7 tiles so the water depth path is in the mix.
  for (int y = 0; y < 100; ++y) {
    for (int x = 0; x < 200; ++x) {
      nd::Tile& tile = world.at({static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                                 static_cast<std::int16_t>(0)});
      tile.type = static_cast<std::uint8_t>(1 + ((x + y) % 4));
      tile.material = static_cast<std::uint16_t>((x * 3 + y) % 8);
      if (x % 7 == 0) {
        tile.liquid = nd::kLiquidWaterId;
        tile.liquid_level = static_cast<std::uint8_t>(1 + ((x + y) % 7));
      }
    }
  }

  nd::Camera camera{};
  camera.center = {100.0f, 50.0f};
  camera.z = 0;
  camera.zoom = 1.0f;

  nd::AsciiRenderer renderer;
  nd::RenderSnapshot snapshot;
  renderer.render(world, camera, 200, 100, snapshot); // warm-up
  REQUIRE(snapshot.glyphs.size() == 20000);

  double best_ms = 1.0e9;
  for (int run = 0; run < 5; ++run) {
    const auto start = std::chrono::steady_clock::now();
    renderer.render(world, camera, 200, 100, snapshot);
    const auto end = std::chrono::steady_clock::now();
    const double elapsed_ms = std::chrono::duration<double, std::milli>(end - start).count();
    best_ms = std::min(best_ms, elapsed_ms);
  }
  // docs/ARCHITECTURE.md §11 and the M3-RENDER-02 acceptance criterion: 20k
  // glyphs under 4 ms on the CPU. Best-of-5 keeps one-off scheduling noise out;
  // the budget is the same for Debug and Release.
#if defined(ASAN_ENABLED) || defined(UBSAN_ENABLED) || defined(TSAN_ENABLED)
  constexpr double kGlyphBudgetMs = 20.0;
#else
  constexpr double kGlyphBudgetMs = 4.0;
#endif
  REQUIRE(best_ms < kGlyphBudgetMs);
}

TEST_CASE("render_glyph: camera or z outside the world renders empty", "[render_glyph]") {
  nd::World world;
  world.size = {32, 32, 32};

  nd::AsciiRenderer renderer;
  nd::Camera camera{};
  camera.center = {-1000.0f, 5000.0f};
  camera.z = 0;

  nd::RenderSnapshot outside;
  renderer.render(world, camera, kWidth, kHeight, outside);
  REQUIRE(outside.glyphs.size() == static_cast<std::size_t>(kWidth * kHeight));
  for (const nd::GlyphInstance& glyph : outside.glyphs) {
    REQUIRE(glyph.glyph == nd::kGlyphEmpty);
  }

  // In-range x/y but a z slice that does not exist.
  camera.center = {16.0f, 16.0f};
  camera.z = 100;
  nd::RenderSnapshot outside_z;
  renderer.render(world, camera, kWidth, kHeight, outside_z);
  for (const nd::GlyphInstance& glyph : outside_z.glyphs) {
    REQUIRE(glyph.glyph == nd::kGlyphEmpty);
  }

  // Partial overlap: origin is negative, in-world tiles still render.
  world.at({0, 0, 0}).type = nd::kTileTypeWall;
  camera.center = {0.0f, 0.0f};
  camera.z = 0;
  nd::RenderSnapshot edge;
  renderer.render(world, camera, kWidth, kHeight, edge);
  REQUIRE(edge.camera_tile.x == -10);
  REQUIRE(edge.camera_tile.y == -5);
  REQUIRE(edge.glyphs.size() == static_cast<std::size_t>(kWidth * kHeight));

  const std::size_t in_world = cell_index(edge, kWidth, 0, 0);
  REQUIRE(in_world < edge.glyphs.size());
  REQUIRE(edge.glyphs[in_world].glyph == nd::kGlyphWall);

  const std::size_t out_of_world = cell_index(edge, kWidth, -1, 0);
  REQUIRE(out_of_world < edge.glyphs.size());
  REQUIRE(edge.glyphs[out_of_world].glyph == nd::kGlyphEmpty);
}

TEST_CASE("render_glyph: overlay callback wins over the terrain glyph", "[render_glyph]") {
  nd::World world;
  world.size = {32, 32, 32};
  world.at({10, 10, 0}).type = nd::kTileTypeFloor;

  nd::AsciiRenderer renderer;
  renderer.set_overlay(nd::GlyphOverlay{draw_unit_overlay, nullptr});

  nd::Camera camera{};
  camera.center = {10.0f, 10.0f};
  camera.z = 0;

  nd::RenderSnapshot snapshot;
  renderer.render(world, camera, kWidth, kHeight, snapshot);
  const std::size_t unit = cell_index(snapshot, kWidth, 10, 10);
  REQUIRE(unit < snapshot.glyphs.size());
  REQUIRE(snapshot.glyphs[unit].glyph == '@');
  REQUIRE(snapshot.glyphs[unit].fg == static_cast<std::uint8_t>(nd::DfColor::White));
  REQUIRE((snapshot.glyphs[unit].flags & nd::kGlyphFlagOverlay) != 0);
}

TEST_CASE("render_glyph: palette flag switches DF colours and monochrome", "[render_glyph]") {
  nd::World world;
  world.size = {32, 32, 32};
  nd::Tile& wall = world.at({10, 10, 0});
  wall.type = nd::kTileTypeWall;
  wall.material = 4; // metal -> White in the built-in material table

  nd::AsciiRenderer renderer;
  nd::Camera camera{};
  camera.center = {10.0f, 10.0f};
  camera.z = 0;

  nd::RenderSnapshot coloured;
  renderer.render(world, camera, kWidth, kHeight, coloured);
  const std::size_t index = cell_index(coloured, kWidth, 10, 10);
  REQUIRE(index < coloured.glyphs.size());
  REQUIRE(coloured.glyphs[index].glyph == nd::kGlyphWall);
  REQUIRE(coloured.glyphs[index].fg == static_cast<std::uint8_t>(nd::DfColor::White));

  renderer.set_palette_enabled(false);
  nd::RenderSnapshot mono;
  renderer.render(world, camera, kWidth, kHeight, mono);
  REQUIRE(mono.glyphs[index].glyph == nd::kGlyphWall);
  REQUIRE(mono.glyphs[index].fg == static_cast<std::uint8_t>(nd::DfColor::Gray));
  REQUIRE(mono.glyphs[index].bg == static_cast<std::uint8_t>(nd::DfColor::Black));
}
