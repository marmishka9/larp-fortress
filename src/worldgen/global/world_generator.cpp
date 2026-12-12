#include "world_generator.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <queue>
#include <utility>
#include <vector>

namespace nd {
namespace {

constexpr std::uint64_t kGoldenRatio64 = 0x9E3779B97F4A7C15ull;
constexpr std::int32_t kDx8[8] = {-1, 0, 1, -1, 1, -1, 0, 1};
constexpr std::int32_t kDy8[8] = {-1, -1, -1, 0, 0, 1, 1, 1};
constexpr std::int32_t kDx4[4] = {0, -1, 1, 0};
constexpr std::int32_t kDy4[4] = {-1, 0, 0, 1};
constexpr std::size_t kMaxRivers = 48;
constexpr std::size_t kMinRiverLength = 4;

std::uint64_t mix64(std::uint64_t value) {
  value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ull;
  value = (value ^ (value >> 27)) * 0x94D049BB133111EBull;
  return value ^ (value >> 31);
}

std::uint64_t derive_seed(std::uint64_t seed, std::uint64_t salt) {
  return mix64(seed ^ (salt * 0xD1B54A32D192ED03ull));
}

// Небольшой splitmix64: без внешних зависимостей, состояние только в объекте.
struct SplitMix64 {
  std::uint64_t state = 0;

  explicit SplitMix64(std::uint64_t seed) : state(seed) {}

  std::uint64_t next_u64() {
    state += kGoldenRatio64;
    return mix64(state);
  }

  std::int32_t range(std::int32_t lo, std::int32_t hi) {
    if (hi <= lo) {
      return lo;
    }
    const std::uint64_t span =
        static_cast<std::uint64_t>(static_cast<std::int64_t>(hi) - static_cast<std::int64_t>(lo)) + 1u;
    return lo + static_cast<std::int32_t>(next_u64() % span);
  }
};

float lattice_value(std::int32_t x, std::int32_t y, std::uint64_t seed) {
  std::uint64_t hash = seed;
  hash ^= static_cast<std::uint64_t>(static_cast<std::uint32_t>(x)) * 0x9E3779B185EBCA87ull;
  hash ^= static_cast<std::uint64_t>(static_cast<std::uint32_t>(y)) * 0xC2B2AE3D27D4EB4Full;
  hash = mix64(hash);
  return static_cast<float>(hash >> 40u) * (1.0f / 16777216.0f);
}

float smoothstep01(float value) {
  return value * value * (3.0f - 2.0f * value);
}

float lerp01(float a, float b, float t) {
  return a + (b - a) * t;
}

float value_noise(float x, float y, std::uint64_t seed) {
  const float floor_x = std::floor(x);
  const float floor_y = std::floor(y);
  const std::int32_t ix = static_cast<std::int32_t>(floor_x);
  const std::int32_t iy = static_cast<std::int32_t>(floor_y);
  const float tx = smoothstep01(x - floor_x);
  const float ty = smoothstep01(y - floor_y);

  const float v00 = lattice_value(ix, iy, seed);
  const float v10 = lattice_value(ix + 1, iy, seed);
  const float v01 = lattice_value(ix, iy + 1, seed);
  const float v11 = lattice_value(ix + 1, iy + 1, seed);

  return lerp01(lerp01(v00, v10, tx), lerp01(v01, v11, tx), ty);
}

float fbm(float x, float y, std::uint64_t seed, std::int32_t octaves) {
  float total = 0.0f;
  float amplitude = 1.0f;
  float normalization = 0.0f;
  float frequency = 1.0f;

  for (std::int32_t octave = 0; octave < octaves; ++octave) {
    total += amplitude * value_noise(x * frequency, y * frequency,
                                     derive_seed(seed, static_cast<std::uint64_t>(octave) + 1u));
    normalization += amplitude;
    amplitude *= 0.5f;
    frequency *= 2.0f;
  }

  return normalization > 0.0f ? total / normalization : 0.0f;
}

std::int32_t abs_i32(std::int32_t value) {
  return value < 0 ? -value : value;
}

std::uint32_t index_of(std::int32_t x, std::int32_t y, std::int32_t width) {
  return static_cast<std::uint32_t>(y * width + x);
}

bool in_bounds(std::int32_t x, std::int32_t y, std::int32_t width, std::int32_t height) {
  return x >= 0 && y >= 0 && x < width && y < height;
}

bool touches_edge(std::int32_t x, std::int32_t y, std::int32_t width, std::int32_t height) {
  return x == 0 || y == 0 || x == width - 1 || y == height - 1;
}

std::uint8_t biome_value(Biome biome) {
  return static_cast<std::uint8_t>(biome);
}

std::uint8_t classify_biome(std::uint16_t elevation_m, std::uint16_t moisture,
                            std::uint16_t temperature_dk) {
  if (elevation_m == 0) {
    return biome_value(Biome::Ocean);
  }
  if (elevation_m < 18) {
    return biome_value(Biome::Beach);
  }
  if (temperature_dk < 2600) {
    return biome_value(Biome::Snow);
  }
  if (temperature_dk < 2700) {
    return biome_value(Biome::Tundra);
  }
  if (elevation_m > 1900) {
    return biome_value(Biome::Mountain);
  }
  if (temperature_dk < 2800) {
    return biome_value(moisture > 550 ? Biome::Taiga : Biome::Tundra);
  }
  if (moisture > 870 && elevation_m < 120) {
    return biome_value(Biome::Swamp);
  }
  if (moisture < 250 && temperature_dk > 2900) {
    return biome_value(Biome::Desert);
  }
  if (moisture > 820 && temperature_dk > 2980) {
    return biome_value(Biome::Rainforest);
  }
  if (moisture > 520) {
    return biome_value(Biome::Forest);
  }
  if (temperature_dk > 3000 && moisture < 450) {
    return biome_value(Biome::Savanna);
  }
  if (moisture < 350) {
    return biome_value(Biome::Shrubland);
  }
  return biome_value(Biome::Grassland);
}

struct FloodEntry {
  std::uint16_t height = 0;
  std::uint32_t cell = 0;
};

struct FloodGreater {
  bool operator()(const FloodEntry& a, const FloodEntry& b) const noexcept {
    if (a.height != b.height) {
      return a.height > b.height;
    }
    return a.cell > b.cell;
  }
};

// Priority-flood (Barnes et al.): все клетки кромки и моря — стоки. Для каждой
// внутренней клетки parent задаёт направление стока вниз по заполненной
// поверхности. Цепочка parent всегда заканчивается в стоке, поэтому реки не
// теряются в локальных ямах.
void compute_flow(const std::vector<std::uint16_t>& elevation, std::int32_t width,
                  std::int32_t height, std::vector<std::uint16_t>& filled,
                  std::vector<std::uint32_t>& parent) {
  const std::size_t cell_count = elevation.size();
  std::vector<std::uint8_t> visited(cell_count, 0);
  std::priority_queue<FloodEntry, std::vector<FloodEntry>, FloodGreater> queue;

  for (std::int32_t y = 0; y < height; ++y) {
    for (std::int32_t x = 0; x < width; ++x) {
      const std::uint32_t cell = index_of(x, y, width);
      if (elevation[cell] == 0 || touches_edge(x, y, width, height)) {
        visited[cell] = 1;
        parent[cell] = cell;
        filled[cell] = elevation[cell];
        queue.push(FloodEntry{elevation[cell], cell});
      }
    }
  }

  while (!queue.empty()) {
    const FloodEntry current = queue.top();
    queue.pop();

    const std::int32_t cx = static_cast<std::int32_t>(current.cell % static_cast<std::uint32_t>(width));
    const std::int32_t cy = static_cast<std::int32_t>(current.cell / static_cast<std::uint32_t>(width));

    for (std::int32_t direction = 0; direction < 8; ++direction) {
      const std::int32_t nx = cx + kDx8[direction];
      const std::int32_t ny = cy + kDy8[direction];
      if (!in_bounds(nx, ny, width, height)) {
        continue;
      }
      const std::uint32_t neighbour = index_of(nx, ny, width);
      if (visited[neighbour] != 0) {
        continue;
      }
      visited[neighbour] = 1;
      parent[neighbour] = current.cell;

      std::uint16_t cell_height = elevation[neighbour];
      const std::uint16_t raised = static_cast<std::uint16_t>(current.height + 1u);
      if (cell_height < raised) {
        cell_height = raised;
      }
      filled[neighbour] = cell_height;
      queue.push(FloodEntry{cell_height, neighbour});
    }
  }
}

// Аккумуляция стока: 1 единица дождя с каждой сухой клетки. Порядок — по
// убыванию заполненной высоты, чтобы ребёнок всегда обрабатывался раньше
// родителя. Считающая сортировка по uint16-высотам, O(cells).
void compute_accumulation(const std::vector<std::uint16_t>& elevation,
                          const std::vector<std::uint16_t>& filled,
                          const std::vector<std::uint32_t>& parent,
                          std::vector<std::uint32_t>& accumulation) {
  std::uint16_t max_height = 0;
  for (const std::uint16_t value : filled) {
    if (value > max_height) {
      max_height = value;
    }
  }

  std::vector<std::uint32_t> counts(static_cast<std::size_t>(max_height) + 1u, 0u);
  for (const std::uint16_t value : filled) {
    ++counts[value];
  }

  std::vector<std::uint32_t> starts(counts.size() + 1u, 0u);
  for (std::size_t height = 0; height < counts.size(); ++height) {
    starts[height + 1u] = starts[height] + counts[height];
  }

  std::vector<std::uint32_t> order(filled.size(), 0u);
  for (std::size_t cell = 0; cell < filled.size(); ++cell) {
    const std::uint16_t height = filled[cell];
    order[starts[height]++] = static_cast<std::uint32_t>(cell);
  }

  for (std::size_t cell = 0; cell < accumulation.size(); ++cell) {
    accumulation[cell] = elevation[cell] > 0 ? 1u : 0u;
  }

  for (std::size_t slot = order.size(); slot-- > 0;) {
    const std::uint32_t cell = order[slot];
    const std::uint32_t destination = parent[cell];
    if (destination != cell) {
      accumulation[destination] += accumulation[cell];
    }
  }
}

struct SiteCandidate {
  std::uint32_t cell = 0;
  std::uint32_t score = 0;
  std::uint32_t tie = 0;
};

bool better_candidate(const SiteCandidate& a, const SiteCandidate& b) {
  if (a.score != b.score) {
    return a.score > b.score;
  }
  if (a.tie != b.tie) {
    return a.tie < b.tie;
  }
  return a.cell < b.cell;
}

} // namespace

WorldGenerator::WorldGenerator(WorldGenConfig config) : config_(config) {
  if (config_.size < 16) {
    config_.size = 16;
  }
  if (config_.size > kMaxWorldSize) {
    config_.size = kMaxWorldSize;
  }
}

std::uint32_t default_site_count(std::int32_t size) noexcept {
  const std::int32_t clamped = std::max<std::int32_t>(1, size);
  const double ratio = static_cast<double>(clamped) * static_cast<double>(clamped) /
                       (static_cast<double>(kDefaultWorldSize) * static_cast<double>(kDefaultWorldSize));
  const double scaled = static_cast<double>(kDefaultSiteCount) * ratio;
  if (scaled < 1.0) {
    return 1u;
  }
  return static_cast<std::uint32_t>(scaled + 0.5);
}

const char* biome_name(std::uint8_t biome) noexcept {
  switch (static_cast<Biome>(biome)) {
  case Biome::Ocean:
    return "ocean";
  case Biome::Beach:
    return "beach";
  case Biome::Desert:
    return "desert";
  case Biome::Grassland:
    return "grassland";
  case Biome::Shrubland:
    return "shrubland";
  case Biome::Forest:
    return "forest";
  case Biome::Rainforest:
    return "rainforest";
  case Biome::Savanna:
    return "savanna";
  case Biome::Taiga:
    return "taiga";
  case Biome::Tundra:
    return "tundra";
  case Biome::Snow:
    return "snow";
  case Biome::Mountain:
    return "mountain";
  case Biome::Swamp:
    return "swamp";
  case Biome::Count:
    break;
  }
  return "unknown";
}

bool is_water(const WorldCell& cell) noexcept {
  return cell.elevation_m == 0;
}

GeneratedWorld WorldGenerator::generate() const {
  const std::int32_t width = config_.size;
  const std::int32_t height = config_.size;
  const std::size_t cell_count = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
  const std::uint64_t seed = config_.seed;

  std::vector<std::uint16_t> elevation(cell_count, 0u);
  std::vector<std::uint16_t> temperature(cell_count, 0u);
  std::vector<std::uint16_t> moisture(cell_count, 0u);
  std::vector<std::uint8_t> biome(cell_count, biome_value(Biome::Ocean));
  std::vector<std::uint8_t> river_mask(cell_count, 0u);

  const std::uint64_t seed_elevation = derive_seed(seed, 0xE1E7A710ull);
  const std::uint64_t seed_temperature = derive_seed(seed, 0x7E11A7E5ull);
  const std::uint64_t seed_moisture = derive_seed(seed, 0x6D0157A6ull);

  // 8 крупных континентальных фигур на карту независимо от размера: частота
  // нормируется на N, поэтому 128 и 256 — уменьшенные копии той же картины.
  const float base_frequency = 8.0f / static_cast<float>(width);

  for (std::int32_t y = 0; y < height; ++y) {
    const float noise_y = static_cast<float>(y) * base_frequency;
    const float latitude =
        std::fabs((static_cast<float>(y) + 0.5f) / static_cast<float>(height) - 0.5f) * 2.0f;

    for (std::int32_t x = 0; x < width; ++x) {
      const std::uint32_t cell = index_of(x, y, width);
      const float noise_x = static_cast<float>(x) * base_frequency;

      const float continent = 0.22f + 0.72f * fbm(noise_x, noise_y, seed_elevation, 6);
      const std::int32_t edge_distance =
          std::min(std::min(x, y), std::min(width - 1 - x, height - 1 - y));
      const float normalized_edge =
          static_cast<float>(edge_distance) / (0.5f * static_cast<float>(width));
      const float falloff = smoothstep01(std::clamp(normalized_edge / 0.30f, 0.0f, 1.0f));
      const float height_value = continent * falloff;

      if (height_value <= 0.32f) {
        elevation[cell] = 0u;
      } else {
        const float normalized = std::clamp((height_value - 0.32f) / 0.68f, 0.0f, 1.0f);
        const float metres =
            normalized * normalized * static_cast<float>(kMaxElevationM - 1u) + 1.0f;
        elevation[cell] = static_cast<std::uint16_t>(metres + 0.5f);
      }

      const float lapse_rate = static_cast<float>(elevation[cell]) * 0.0065f;
      const float wiggle =
          (value_noise(noise_x * 2.7f, noise_y * 2.7f, seed_temperature) - 0.5f) * 4.0f;
      const float kelvin = std::clamp(
          304.0f - 46.0f * latitude * latitude - lapse_rate + wiggle, 220.0f, 330.0f);
      temperature[cell] = static_cast<std::uint16_t>(kelvin * 10.0f + 0.5f);

      const float wet = fbm(noise_x * 1.7f, noise_y * 1.7f, seed_moisture, 5);
      const float wet_value = 70.0f + wet * 930.0f;
      moisture[cell] = static_cast<std::uint16_t>(std::clamp(wet_value, 0.0f, 1000.0f));
    }
  }

  // --- сток и реки --------------------------------------------------------
  std::vector<std::uint16_t> filled(cell_count, 0u);
  std::vector<std::uint32_t> parent(cell_count, 0u);
  compute_flow(elevation, width, height, filled, parent);

  std::vector<std::uint32_t> accumulation(cell_count, 0u);
  compute_accumulation(elevation, filled, parent, accumulation);

  std::vector<River> rivers;
  const double area_ratio = static_cast<double>(width) * static_cast<double>(height) /
                            (static_cast<double>(1024) * static_cast<double>(1024));
  const std::uint32_t river_threshold =
      static_cast<std::uint32_t>(std::max(8.0, 520.0 * area_ratio));

  struct RiverCandidate {
    std::uint32_t cell = 0;
    std::uint32_t accumulation = 0;
  };

  std::vector<RiverCandidate> candidates;
  for (std::int32_t y = 0; y < height; ++y) {
    for (std::int32_t x = 0; x < width; ++x) {
      const std::uint32_t cell = index_of(x, y, width);
      if (elevation[cell] == 0 || parent[cell] == cell) {
        continue;
      }
      const std::uint32_t value = accumulation[cell];
      if (value < river_threshold) {
        continue;
      }
      candidates.push_back(RiverCandidate{cell, value});
    }
  }

  std::sort(candidates.begin(), candidates.end(),
            [](const RiverCandidate& a, const RiverCandidate& b) {
              if (a.accumulation != b.accumulation) {
                return a.accumulation > b.accumulation;
              }
              return a.cell < b.cell;
            });

  const auto trace_path = [&parent, cell_count](std::uint32_t start,
                                                std::vector<std::uint32_t>& path) {
    path.clear();
    std::uint32_t current = start;
    for (std::size_t step = 0; step <= cell_count; ++step) {
      path.push_back(current);
      const std::uint32_t next = parent[current];
      if (next == current) {
        return true;
      }
      current = next;
    }
    return false;
  };

  const auto add_river = [&](std::vector<std::uint32_t>& path) {
    if (path.empty()) {
      return;
    }
    River river;
    river.source_cell = path.front();
    river.mouth_cell = path.back();
    river.length = static_cast<std::uint32_t>(path.size());
    river.reaches_sea = elevation[path.back()] == 0;
    const std::int32_t mouth_x =
        static_cast<std::int32_t>(path.back() % static_cast<std::uint32_t>(width));
    const std::int32_t mouth_y =
        static_cast<std::int32_t>(path.back() / static_cast<std::uint32_t>(width));
    river.reaches_edge = touches_edge(mouth_x, mouth_y, width, height);
    for (const std::uint32_t cell : path) {
      river_mask[cell] = 1u;
    }
    river.cells = std::move(path);
    rivers.push_back(std::move(river));
  };

  for (const RiverCandidate& candidate : candidates) {
    if (rivers.size() >= kMaxRivers) {
      break;
    }
    std::vector<std::uint32_t> path;
    if (!trace_path(candidate.cell, path) || path.size() < kMinRiverLength) {
      continue;
    }
    add_river(path);
  }

  if (rivers.empty()) {
    // Гарантия теста «реки есть»: берём клетку с максимальной аккумуляцией.
    std::uint32_t best_cell = 0;
    std::uint32_t best_value = 0;
    for (std::uint32_t cell = 0; cell < static_cast<std::uint32_t>(cell_count); ++cell) {
      if (elevation[cell] > 0 && parent[cell] != cell && accumulation[cell] > best_value) {
        best_value = accumulation[cell];
        best_cell = cell;
      }
    }
    if (best_value > 0u) {
      std::vector<std::uint32_t> path;
      if (trace_path(best_cell, path)) {
        add_river(path);
      }
    }
  }

  // Увлажнение у рек: русло и прибрежная полоса.
  for (const River& river : rivers) {
    for (const std::uint32_t cell : river.cells) {
      moisture[cell] = static_cast<std::uint16_t>(
          std::min(1000, static_cast<int>(moisture[cell]) + 300));
      const std::int32_t cx = static_cast<std::int32_t>(cell % static_cast<std::uint32_t>(width));
      const std::int32_t cy = static_cast<std::int32_t>(cell / static_cast<std::uint32_t>(width));
      for (std::int32_t direction = 0; direction < 8; ++direction) {
        const std::int32_t nx = cx + kDx8[direction];
        const std::int32_t ny = cy + kDy8[direction];
        if (!in_bounds(nx, ny, width, height)) {
          continue;
        }
        const std::uint32_t neighbour = index_of(nx, ny, width);
        moisture[neighbour] = static_cast<std::uint16_t>(
            std::min(1000, static_cast<int>(moisture[neighbour]) + 60));
      }
    }
  }
  for (std::size_t cell = 0; cell < cell_count; ++cell) {
    if (elevation[cell] == 0) {
      moisture[cell] = kMaxMoisture;
    }
  }

  for (std::size_t cell = 0; cell < cell_count; ++cell) {
    biome[cell] = classify_biome(elevation[cell], moisture[cell], temperature[cell]);
  }

  // --- фракции-заглушки ---------------------------------------------------
  std::vector<Faction> factions;
  factions.reserve(kFactionCount);
  SplitMix64 faction_rng(derive_seed(seed, 0xFAC7104Full));
  const std::int32_t min_separation = std::max<std::int32_t>(4, width / 10);

  for (std::uint32_t faction_index = 1; faction_index <= kFactionCount; ++faction_index) {
    bool placed = false;
    std::int32_t seat_x = width / 2;
    std::int32_t seat_y = height / 2;

    for (std::int32_t attempt = 0; attempt < 20000 && !placed; ++attempt) {
      const std::int32_t x = faction_rng.range(0, width - 1);
      const std::int32_t y = faction_rng.range(0, height - 1);
      const std::uint32_t cell = index_of(x, y, width);
      if (elevation[cell] == 0 || river_mask[cell] != 0) {
        continue;
      }

      bool far_enough = true;
      for (const Faction& existing : factions) {
        const std::int64_t dx = static_cast<std::int64_t>(x) - existing.seat_x;
        const std::int64_t dy = static_cast<std::int64_t>(y) - existing.seat_y;
        if (dx * dx + dy * dy <
            static_cast<std::int64_t>(min_separation) * min_separation) {
          far_enough = false;
          break;
        }
      }
      if (far_enough) {
        seat_x = x;
        seat_y = y;
        placed = true;
      }
    }

    if (!placed) {
      for (std::uint32_t cell = 0; cell < static_cast<std::uint32_t>(cell_count); ++cell) {
        if (elevation[cell] > 0 && river_mask[cell] == 0) {
          seat_x = static_cast<std::int32_t>(cell % static_cast<std::uint32_t>(width));
          seat_y = static_cast<std::int32_t>(cell / static_cast<std::uint32_t>(width));
          placed = true;
          break;
        }
      }
    }

    Faction faction;
    faction.id = static_cast<FactionId>(faction_index);
    faction.seat_x = seat_x;
    faction.seat_y = seat_y;
    const std::uint32_t archetype = ((faction_index - 1u) * 3u) % 20u + 1u;
    faction.archetype = static_cast<std::uint8_t>(archetype);
    factions.push_back(faction);
  }

  std::vector<std::uint16_t> cell_faction(cell_count, 0u);
  for (std::int32_t y = 0; y < height; ++y) {
    for (std::int32_t x = 0; x < width; ++x) {
      const std::uint32_t cell = index_of(x, y, width);
      if (elevation[cell] == 0) {
        continue;
      }
      std::int64_t best_distance = std::numeric_limits<std::int64_t>::max();
      FactionId best_faction = 0;
      for (const Faction& faction : factions) {
        const std::int64_t dx = static_cast<std::int64_t>(x) - faction.seat_x;
        const std::int64_t dy = static_cast<std::int64_t>(y) - faction.seat_y;
        const std::int64_t distance = dx * dx + dy * dy;
        if (distance < best_distance) {
          best_distance = distance;
          best_faction = faction.id;
        }
      }
      cell_faction[cell] = best_faction;
    }
  }

  // --- карта --------------------------------------------------------------
  GeneratedWorld result;
  result.map.width = width;
  result.map.height = height;
  result.map.cells.resize(cell_count);
  for (std::size_t cell = 0; cell < cell_count; ++cell) {
    WorldCell& world_cell = result.map.cells[cell];
    world_cell.biome = biome[cell];
    world_cell.elevation_m = elevation[cell];
    world_cell.moisture = moisture[cell];
    world_cell.temperature_dk = temperature[cell];
    world_cell.faction = cell_faction[cell];
    world_cell.site_flags = 0u;
  }
  result.rivers = std::move(rivers);
  result.factions = std::move(factions);

  // --- сайты --------------------------------------------------------------
  std::uint32_t site_target =
      config_.site_target != 0 ? config_.site_target : default_site_count(width);
  const std::uint32_t max_sites = static_cast<std::uint32_t>(cell_count);
  if (site_target > max_sites) {
    site_target = max_sites;
  }

  const float spacing = std::sqrt((static_cast<float>(width) * static_cast<float>(height)) /
                                  static_cast<float>(site_target));
  const std::int32_t min_distance = std::max<std::int32_t>(4, static_cast<std::int32_t>(spacing * 0.58f));
  const std::int32_t region_size = std::max<std::int32_t>(4, min_distance);
  const std::int32_t region_cols = (width + region_size - 1) / region_size;
  const std::int32_t region_rows = (height + region_size - 1) / region_size;
  const std::size_t region_count =
      static_cast<std::size_t>(region_cols) * static_cast<std::size_t>(region_rows);
  std::vector<SiteCandidate> regional(region_count);
  std::vector<std::uint8_t> regional_set(region_count, 0u);

  const std::uint64_t seed_sites = derive_seed(seed, 0x517E5ull);
  for (std::int32_t y = 0; y < height; ++y) {
    for (std::int32_t x = 0; x < width; ++x) {
      const std::uint32_t cell = index_of(x, y, width);
      if (elevation[cell] == 0 || river_mask[cell] != 0) {
        continue;
      }

      std::int32_t slope = 0;
      for (std::int32_t direction = 0; direction < 4; ++direction) {
        const std::int32_t nx = x + kDx4[direction];
        const std::int32_t ny = y + kDy4[direction];
        if (!in_bounds(nx, ny, width, height)) {
          continue;
        }
        const std::int32_t difference =
            abs_i32(static_cast<std::int32_t>(elevation[cell]) -
                    static_cast<std::int32_t>(elevation[index_of(nx, ny, width)]));
        if (difference > slope) {
          slope = difference;
        }
      }

      std::int32_t score = static_cast<std::int32_t>(moisture[cell]) / 2;
      switch (static_cast<Biome>(biome[cell])) {
      case Biome::Grassland:
        score += 300;
        break;
      case Biome::Forest:
        score += 260;
        break;
      case Biome::Shrubland:
        score += 210;
        break;
      case Biome::Savanna:
        score += 160;
        break;
      case Biome::Taiga:
        score += 120;
        break;
      case Biome::Rainforest:
        score += 80;
        break;
      case Biome::Swamp:
        score += 60;
        break;
      case Biome::Desert:
        score -= 180;
        break;
      case Biome::Tundra:
        score -= 220;
        break;
      case Biome::Beach:
        score -= 100;
        break;
      case Biome::Snow:
      case Biome::Mountain:
        score -= 350;
        break;
      case Biome::Ocean:
        score -= 1000;
        break;
      case Biome::Count:
        break;
      }

      const std::int32_t elevation_m = static_cast<std::int32_t>(elevation[cell]);
      if (elevation_m >= 20 && elevation_m <= 700) {
        score += 220;
      } else if (elevation_m <= 1200) {
        score += 120;
      } else if (elevation_m <= 1800) {
        score -= 40;
      } else {
        score -= 200;
      }

      const std::int32_t temperature_dk = static_cast<std::int32_t>(temperature[cell]);
      if (temperature_dk >= 2800 && temperature_dk <= 3060) {
        score += 180;
      } else if (temperature_dk < 2600 || temperature_dk > 3150) {
        score -= 220;
      }
      score -= slope * 4;
      if (score < 0) {
        score = 0;
      }

      const std::uint64_t tie_hash =
          mix64(seed_sites + static_cast<std::uint64_t>(cell) * kGoldenRatio64);
      const std::uint32_t tie = static_cast<std::uint32_t>(tie_hash >> 32u);
      score += static_cast<std::int32_t>(tie % 64u);

      const SiteCandidate candidate{cell, static_cast<std::uint32_t>(score), tie};
      const std::int32_t region_x = x / region_size;
      const std::int32_t region_y = y / region_size;
      const std::size_t region =
          static_cast<std::size_t>(region_y) * static_cast<std::size_t>(region_cols) +
          static_cast<std::size_t>(region_x);
      if (regional_set[region] == 0 || better_candidate(candidate, regional[region])) {
        regional[region] = candidate;
        regional_set[region] = 1u;
      }
    }
  }

  std::vector<SiteCandidate> regional_candidates;
  regional_candidates.reserve(region_count);
  for (std::size_t region = 0; region < region_count; ++region) {
    if (regional_set[region] != 0) {
      regional_candidates.push_back(regional[region]);
    }
  }
  std::sort(regional_candidates.begin(), regional_candidates.end(), better_candidate);

  const std::int64_t min_distance_sq =
      static_cast<std::int64_t>(min_distance) * static_cast<std::int64_t>(min_distance);
  const std::int32_t grid_dim = (width + min_distance - 1) / min_distance;
  std::vector<std::vector<std::uint32_t>> buckets(
      static_cast<std::size_t>(grid_dim) * static_cast<std::size_t>(grid_dim));
  std::vector<std::uint8_t> site_mark(cell_count, 0u);
  std::vector<SiteCandidate> accepted;
  accepted.reserve(site_target);

  for (const SiteCandidate& candidate : regional_candidates) {
    if (accepted.size() >= site_target) {
      break;
    }
    const std::int32_t x =
        static_cast<std::int32_t>(candidate.cell % static_cast<std::uint32_t>(width));
    const std::int32_t y =
        static_cast<std::int32_t>(candidate.cell / static_cast<std::uint32_t>(width));
    const std::int32_t grid_x = x / min_distance;
    const std::int32_t grid_y = y / min_distance;

    bool too_close = false;
    for (std::int32_t offset_y = -1; offset_y <= 1 && !too_close; ++offset_y) {
      const std::int32_t bucket_y = grid_y + offset_y;
      if (bucket_y < 0 || bucket_y >= grid_dim) {
        continue;
      }
      for (std::int32_t offset_x = -1; offset_x <= 1; ++offset_x) {
        const std::int32_t bucket_x = grid_x + offset_x;
        if (bucket_x < 0 || bucket_x >= grid_dim) {
          continue;
        }
        const std::size_t bucket =
            static_cast<std::size_t>(bucket_y) * static_cast<std::size_t>(grid_dim) +
            static_cast<std::size_t>(bucket_x);
        for (const std::uint32_t other : buckets[bucket]) {
          const std::int32_t dx =
              x - static_cast<std::int32_t>(other % static_cast<std::uint32_t>(width));
          const std::int32_t dy =
              y - static_cast<std::int32_t>(other / static_cast<std::uint32_t>(width));
          if (static_cast<std::int64_t>(dx) * dx + static_cast<std::int64_t>(dy) * dy <
              min_distance_sq) {
            too_close = true;
            break;
          }
        }
        if (too_close) {
          break;
        }
      }
    }
    if (too_close) {
      continue;
    }

    site_mark[candidate.cell] = 1u;
    accepted.push_back(candidate);
    const std::size_t bucket =
        static_cast<std::size_t>(grid_y) * static_cast<std::size_t>(grid_dim) +
        static_cast<std::size_t>(grid_x);
    buckets[bucket].push_back(candidate.cell);
  }

  if (accepted.size() < site_target) {
    // Аварийное добирание: карта с большим океаном может дать меньше
    // региональных кандидатов, чем цель.
    for (std::size_t cell = 0; cell < cell_count && accepted.size() < site_target; ++cell) {
      if (elevation[cell] == 0 || river_mask[cell] != 0 || site_mark[cell] != 0) {
        continue;
      }
      site_mark[cell] = 1u;
      accepted.push_back(SiteCandidate{static_cast<std::uint32_t>(cell), 0u, 0u});
    }
  }

  std::sort(accepted.begin(), accepted.end(),
            [](const SiteCandidate& a, const SiteCandidate& b) { return a.cell < b.cell; });

  for (std::size_t index = 0; index < accepted.size(); ++index) {
    const std::uint32_t cell = accepted[index].cell;
    Site site;
    site.id = static_cast<std::uint32_t>(index);
    site.x = static_cast<std::int32_t>(cell % static_cast<std::uint32_t>(width));
    site.y = static_cast<std::int32_t>(cell / static_cast<std::uint32_t>(width));
    site.faction = result.map.cells[cell].faction;
    site.elevation_m = result.map.cells[cell].elevation_m;
    site.biome = result.map.cells[cell].biome;
    site.suitability = accepted[index].score;
    result.sites.push_back(site);
    result.map.cells[cell].site_flags |= kCellFlagSettlement;
  }

  // --- дороги: MST по сайтам + линия Брезенхема --------------------------
  const std::size_t site_count = result.sites.size();
  if (site_count > 1) {
    std::vector<std::uint8_t> in_tree(site_count, 0u);
    std::vector<std::size_t> best_from(site_count, 0u);
    std::vector<std::int64_t> best_distance(site_count,
                                            std::numeric_limits<std::int64_t>::max());
    in_tree[0] = 1u;

    for (std::size_t site = 1; site < site_count; ++site) {
      const std::int64_t dx =
          static_cast<std::int64_t>(result.sites[site].x) - result.sites[0].x;
      const std::int64_t dy =
          static_cast<std::int64_t>(result.sites[site].y) - result.sites[0].y;
      best_distance[site] = dx * dx + dy * dy;
      best_from[site] = 0u;
    }

    for (std::size_t iteration = 1; iteration < site_count; ++iteration) {
      std::size_t chosen = site_count;
      for (std::size_t site = 0; site < site_count; ++site) {
        if (in_tree[site] != 0) {
          continue;
        }
        if (chosen == site_count || best_distance[site] < best_distance[chosen]) {
          chosen = site;
        }
      }
      if (chosen == site_count) {
        break;
      }
      in_tree[chosen] = 1u;

      Road road;
      road.from_site = result.sites[best_from[chosen]].id;
      road.to_site = result.sites[chosen].id;
      std::int32_t x0 = result.sites[best_from[chosen]].x;
      std::int32_t y0 = result.sites[best_from[chosen]].y;
      const std::int32_t x1 = result.sites[chosen].x;
      const std::int32_t y1 = result.sites[chosen].y;

      const std::int32_t delta_x = abs_i32(x1 - x0);
      const std::int32_t step_x = x0 < x1 ? 1 : -1;
      const std::int32_t delta_y = -abs_i32(y1 - y0);
      const std::int32_t step_y = y0 < y1 ? 1 : -1;
      std::int32_t error = delta_x + delta_y;

      while (true) {
        const std::uint32_t line_cell = index_of(x0, y0, width);
        road.cells.push_back(line_cell);
        if (result.map.cells[line_cell].elevation_m > 0) {
          result.map.cells[line_cell].site_flags |= kCellFlagRoad;
        }
        if (x0 == x1 && y0 == y1) {
          break;
        }
        const std::int32_t doubled_error = error * 2;
        if (doubled_error >= delta_y) {
          error += delta_y;
          x0 += step_x;
        }
        if (doubled_error <= delta_x) {
          error += delta_x;
          y0 += step_y;
        }
      }
      result.roads.push_back(std::move(road));

      for (std::size_t site = 0; site < site_count; ++site) {
        if (in_tree[site] != 0) {
          continue;
        }
        const std::int64_t dx =
            static_cast<std::int64_t>(result.sites[site].x) - result.sites[chosen].x;
        const std::int64_t dy =
            static_cast<std::int64_t>(result.sites[site].y) - result.sites[chosen].y;
        const std::int64_t distance = dx * dx + dy * dy;
        if (distance < best_distance[site]) {
          best_distance[site] = distance;
          best_from[site] = chosen;
        }
      }
    }
  }

  result.river_mask = std::move(river_mask);
  return result;
}

} // namespace nd
