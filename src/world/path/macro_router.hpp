#pragma once

// ---------------------------------------------------------------------------
// src/world/path/macro_router.hpp — chunk-level route for hierarchical A*
// (M4-PATH-01, docs/ARCHITECTURE.md §6/§7).
//
// Zone: src/world/path/** (AGENTS.md §2).
//
// The macro tier is a 26-connected graph of 16^3 chunks. An edge exists when
// the two chunks share at least one pair of adjacent passable tiles (a
// "portal"), so a chunk route is a sound over-approximation of tile
// connectivity: if the macro graph has no route, no tile path exists either.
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

namespace nd::path {

// Chunk extents derived from a tile extent, rounded up like TileGrid does.
ChunkDims chunk_dims(Vec3i size) noexcept;

// Upper bound on macro nodes. The documented largest world is 256x256x192
// tiles = 3072 chunks; anything beyond this is treated as "no macro tier" so a
// pathological extent cannot allocate enormous node arrays.
inline constexpr std::uint64_t kMaxMacroChunks = 1u << 20;

// Fills `allowed` (one byte per chunk, row-major x fastest) with the chunks on
// the route from `from` to `to`, and `dims` with the chunk extents. Returns
// false when the macro tier is unavailable (empty/oversized world, no route).
bool build_chunk_corridor(World& world, Vec3i from, Vec3i to,
                          std::vector<std::uint8_t>& allowed, ChunkDims& dims);

} // namespace nd::path
