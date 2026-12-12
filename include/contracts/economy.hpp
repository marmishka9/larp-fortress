#pragma once

// ---------------------------------------------------------------------------
// contracts/economy.hpp
// Stability: PROVISIONAL (docs/CONTRACTS.md §1.1).
//
// Prices, caravans and contracts. Market prices are dimensionless "value per
// unit"; supply/demand are abstract quantities.
// ---------------------------------------------------------------------------

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "contracts/core.hpp"
#include "contracts/data.hpp"

namespace nd {

// Trade-good category slots. The def registry maps ItemDefs to these slots;
// ~40 are used in v1, the array is rounded up to keep indexing simple.
inline constexpr std::size_t kGoodCount = 64;

struct Market {
  std::array<float, kGoodCount> price{};
  std::array<float, kGoodCount> supply{};
  std::array<float, kGoodCount> demand{};

  void update_daily();
};

struct Caravan {
  FactionId faction = 0;
  Vec3i world_pos{};  // global-map cell coordinates
  std::vector<ItemStack> cargo;
  std::uint32_t eta_tick = 0;  // arrival tick, 0 = already here
};

struct Contract {
  ContractKind kind = ContractKind::Delivery;
  FactionId faction = 0;
  ItemStack reward{};
  std::uint32_t deadline = 0;  // tick
  std::uint32_t progress = 0;  // abstract progress units
};

}  // namespace nd
