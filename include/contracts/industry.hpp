#pragma once

// ---------------------------------------------------------------------------
// contracts/industry.hpp
// Stability: PROVISIONAL (docs/CONTRACTS.md §1.1).
//
// Machines, recipes, belts, inserters, power, pipes and logic. industry does
// not know about ui_bridge; sim talks to it through HaulRequest/Job and events.
// ---------------------------------------------------------------------------

#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

#include "contracts/core.hpp"
#include "contracts/data.hpp"

namespace nd {

struct PowerNode {
  PowerNodeKind kind = PowerNodeKind::Generator;
  Vec3i pos{};
  float capacity_w = 0.0f;  // max output for generators, capacity for batteries
  float charge_j = 0.0f;    // batteries only
  std::uint8_t priority = 3;  // 1 (highest) .. 5 (lowest)
};

struct PowerGrid {
  void add_node(EntityId e);
  void remove_node(EntityId e);
  void rebuild_links();
  void update(float dt_seconds);        // called at 4 Hz
  float available_at(Vec3i pos) const;  // watts available for a new consumer
};

// A belt segment: `length` tiles, 4 slots per tile. ItemStack keeps quality,
// durability and the history record. Slots are stored densely; the segment
// shifts items instead of simulating each item physically.
struct BeltSegment {
  static constexpr int MAX_LEN = 32;
  static constexpr int SLOTS_PER_TILE = 4;

  Vec3i start{};
  std::uint8_t length = 0;     // 1..MAX_LEN
  std::uint8_t direction = 0;  // 0..3 (one of the four horizontal directions)
  std::array<ItemStack, MAX_LEN * 4> slots{};

  void update(float dt_seconds);
};
static_assert(BeltSegment::SLOTS_PER_TILE == 4, "Belt layout is part of the contract");
static_assert(BeltSegment::MAX_LEN * 4 == 128, "Belt segment holds 128 stacks");

struct Inserter {
  Vec3i pos{};
  std::uint8_t direction = 0;
  DefId filter_item = 0;     // 0 = no item filter
  std::uint64_t tag_mask = 0;  // tag filter mask
  float cooldown = 0.0f;     // seconds until the next transfer
};

// A request from industry to sim logistics: "deliver `count` of `item` to
// `machine`/`target`". sim turns it into a Job; industry never creates jobs.
struct HaulRequest {
  DefId item = 0;
  std::uint16_t count = 0;
  EntityId machine = kNoEntity;
  Vec3i target{};
  std::uint8_t priority = 3;  // 1 (highest) .. 5 (lowest)
};

// Machine state byte values: 0 idle, 1 working, 2 blocked (missing input/
// power), 3 broken. `progress` is 0..1 of the current recipe.
struct Machine {
  DefId def = 0;
  DefId recipe = 0;
  float progress = 0.0f;
  float power_draw_w = 0.0f;
  float heat_w = 0.0f;
  std::uint8_t state = 0;
  std::vector<ItemStack> input;
  std::vector<ItemStack> output;

  // Hybrid logistics: industry declares demand, sim creates the Haul jobs.
  // Returned vector is owned by the caller (allocated per call, not per tick
  // unless state changed — see industry implementation notes).
  std::vector<HaulRequest> pending_inputs() const;
  // Consumes exactly `stack.count` units of a matching stack. Returns false
  // (and changes nothing) if the input is unavailable.
  bool consume(const ItemStack& stack);
};

struct PipeNetwork {
  void add_pipe(Vec3i p);
  void update(float dt_seconds);  // called at 10 Hz (pressure/flow)
};

// Signal values are int32. String names are interned only at load/UI
// boundaries; hot logic uses SignalId.
struct SignalNetwork {
  SignalId intern(std::string_view name);
  void set_signal(SignalId id, std::int32_t value);
  std::int32_t get_signal(SignalId id) const;
  void update(float dt_seconds);  // called at 4 Hz
};

}  // namespace nd
