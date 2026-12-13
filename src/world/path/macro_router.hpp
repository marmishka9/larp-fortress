#pragma once

// ---------------------------------------------------------------------------
// src/world/path/macro_router.hpp — chunk-level route for hierarchical A*
// (M4-PATH-01, extended by M4-PATH-02).
//
// Zone: src/world/path/** (AGENTS.md §2).
//
// The macro tier is a 26-connected graph of 16^3 chunks. An edge exists when
// the two chunks share at least one pair of adjacent passable tiles (a
// "portal"), so a chunk route is a sound over-approximation of tile
// connectivity: if the macro graph has no route, no tile path exists either.
//
// M4-PATH-02 adds two hooks without changing the graph:
//   * `chunk_portal` is exposed so the region tier (region_router.hpp) can prove
//     region edges with the same test instead of duplicating it;
//   * `build_chunk_corridor` has an overload that confines the search to a
//     caller-supplied chunk mask, which is how a region corridor narrows the
//     chunk set before the local search runs.
//
// `build_chunk_corridor` returns the set of chunks on one macro route. The
// local A* then restricts itself to those chunks. A route is only a heuristic
// guide — intra-chunk obstacles can still make a portal unusable — so the
// local search falls back to an unrestricted pass when the restricted one
// exhausts without reaching the goal. That keeps results correct while the
// common case explores far fewer tiles.
// ---------------------------------------------------------------------------

#include <cstdint>
#include <vector>

#include "contracts/world.hpp"
#include "path_internal.hpp"
#include "tile_view.hpp"

namespace nd::path {

// Chunk extents derived from a tile extent, rounded up like TileGrid does.
ChunkDims chunk_dims(Vec3i size) noexcept;

// Upper bound on macro nodes. The documented largest world is 256x256x192
// tiles = 3072 chunks; anything beyond this is treated as "no macro tier" so a
// pathological extent cannot allocate enormous node arrays.
inline constexpr std::uint64_t kMaxMacroChunks = 1u << 20;

// True when chunk `a` and chunk `a + (dx, dy, dz)` (each component in [-1, 1])
// share at least one pair of adjacent passable tiles. Coordinates out of bounds
// are simply not a portal. Cost: up to 16*16 tile reads, one for a corner step.
bool chunk_portal(TileView& view, ChunkPos a, int dx, int dy, int dz);

// Fills `allowed` (one byte per chunk, row-major x fastest) with the chunks on
// the route from `from` to `to`, and `dims` with the chunk extents. Returns
// false when the macro tier is unavailable (empty/oversized world, no route).
bool build_chunk_corridor(World& world, Vec3i from, Vec3i to, std::vector<std::uint8_t>& allowed,
                          ChunkDims& dims);

// Same, but the route may only enter chunks whose `gate` byte is non-zero.
// `gate` is indexed exactly like the returned corridor (one byte per chunk over
// `dims`); a route that cannot be completed inside the gate reports false, and
// the caller decides whether to retry ungated.
bool build_chunk_corridor(World& world, Vec3i from, Vec3i to, std::vector<std::uint8_t>& allowed,
                          ChunkDims& dims, const std::vector<std::uint8_t>& gate);

} // namespace nd::path
