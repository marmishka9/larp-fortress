#pragma once

// ---------------------------------------------------------------------------
// src/world/path/region_router.hpp — region tier of the hierarchical search
// (M4-PATH-02).
//
// Zone: src/world/path/** (AGENTS.md §2).
//
// The M4-PATH-01 macro tier routes over 16^3 chunks. That is already much
// cheaper than tile A*, but the node count still grows with world volume
// (256x256x192 tiles = 3072 chunks), and every macro edge costs a portal scan
// of a chunk face (up to 256 tile reads). On top of it this header adds one
// coarser tier:
//
//   region (64^3 tiles)  ->  chunk (16^3 tiles)  ->  tile
//
// A region edge exists when any pair of adjacent chunks across the two regions
// shares a portal. The region graph is therefore an over-approximation of the
// chunk graph: a chunk route always maps onto a region walk, so "no region
// route" proves "no tile path". The chunk search is then confined to the chunks
// of the corridor regions, which cuts the macro node set by up to
// kRegionChunks^3 per axis.
//
// Correctness does not depend on either corridor: PathSearch still falls back
// to an unrestricted local pass when the confined search exhausts
// (path_search.cpp), so a corridor that is too narrow costs time, never a path.
// ---------------------------------------------------------------------------

#include <cstdint>
#include <vector>

#include "contracts/world.hpp"
#include "path_internal.hpp"

namespace nd::path {

// Chunks per region axis. 4 -> 64 tiles, 262144 tiles per region.
inline constexpr int kRegionChunks = 4;

// Below this many regions the coarse tier cannot pay for its own search: the
// chunk graph is already tiny.
inline constexpr std::uint64_t kMinRegionCount = 4;

// Region extents derived from chunk extents (rounded up).
RegionDims region_dims(ChunkDims chunks) noexcept;

// Region route from `from` to `to`. Fills `allowed` with one byte per region
// (row-major, x fastest) and `dims` with the region extents. Returns false when
// the tier is unavailable (empty/oversized world, degenerate extents, fewer
// than kMinRegionCount regions) or when the region graph has no route between
// the endpoints.
bool build_region_corridor(World& world, Vec3i from, Vec3i to, std::vector<std::uint8_t>& allowed,
                           RegionDims& dims);

// Composes both tiers: region route -> chunk route confined to its regions.
// Falls back to the flat chunk tier when the region tier is unavailable or the
// confined chunk search finds no route, so the corridor is never narrower than
// the M4-PATH-01 result and a corridor always exists whenever tile A* would find
// one. `used_regions` reports which tier produced `allowed`.
bool build_hierarchical_corridor(World& world, Vec3i from, Vec3i to,
                                 std::vector<std::uint8_t>& allowed, ChunkDims& dims,
                                 bool hierarchy, bool& used_regions);

} // namespace nd::path
