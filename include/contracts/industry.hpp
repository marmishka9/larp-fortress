#pragma once

// ---------------------------------------------------------------------------
// contracts/industry.hpp
// Stability: PROVISIONAL (docs/CONTRACTS.md §1.1).
//
// Machines, recipes, belts, inserters, power, pipes and logic. industry does
// not know about ui_bridge; sim talks to it through HaulRequest/Job and events.
//
// v0.1 changes:
//   * PowerNode separates stored energy (capacity_j, charge_j) from power
//     limits (max_charge_w, max_discharge_w); `capacity_w` was ambiguous and
//     wrong for batteries whose energy capacity is measured in joules;
//   * PowerGrid/PipeNetwork/SignalNetwork expose only an opaque borrowed Impl,
//     so their layout is not part of the contract.
//
// Ownership: grid/pipe/signal state is owned by the industry module (or by the
// system context that registers it). The contract stores a borrowed Impl* and
// never frees it; the owner must outlive the handle. See core.hpp conventions.
// ---------------------------------------------------------------------------

#include <array>
#include <cstdint>
#include <string_view>
#include <vector>

#include "contracts/core.hpp"
#include "contracts/data.hpp"

namespace nd {

// One node of a power grid.
//
// Semantics per kind:
//   * Generator: `max_discharge_w` is rated output; capacity_j/charge_j are 0;
//   * Battery:   `capacity_j` is max stored energy, `charge_j` is current
//                stored energy (0..capacity_j), `max_charge_w` /
//                `max_discharge_w` are input/output limits;
//   * Substation: `max_discharge_w` is throughput limit; storage fields are 0.
// `charge_j` is not meaningful for non-battery nodes and must be 0.
struct PowerNode {
  PowerNodeKind kind = PowerNodeKind::Generator;
  Vec3i pos{};
  float capacity_j = 0.0f;      // battery energy capacity; 0 otherwise
  float max_charge_w = 0.0f;    // battery input limit; 0 otherwise
  float max_discharge_w = 0.0f; // generator/battery/substation output limit
  float charge_j = 0.0f;        // battery current energy; 0 otherwise
  std::uint8_t priority = 3;    // 1 (highest) .. 5 (lowest)
};

// Power network. State is opaque and owned by the industry module; the handle
// is borrowed and may be copied (both copies see the same state).
class PowerGrid {
public:
  struct Impl; // opaque, defined and owned by the industry module

  PowerGrid() noexcept = default;
  explicit PowerGrid(Impl* impl) noexcept : impl_(impl) {}

  void add_node(EntityId e);
  void remove_node(EntityId e);
  void rebuild_links();
  void update(float dt_seconds);       // called at 4 Hz
  float available_at(Vec3i pos) const; // watts available for a new consumer

private:
  Impl* impl_ = nullptr; // borrowed; owned by the industry module
};

// A belt segment: `length` tiles, 4 slots per tile. ItemStack keeps quality,
// durability and the history record. Slots are stored densely; the segment
// shifts items instead of simulating each item physically.
struct BeltSegment {
  static constexpr int MAX_LEN = 32;
  static constexpr int SLOTS_PER_TILE = 4;

  Vec3i start{};
  std::uint8_t length = 0;    // 1..MAX_LEN
  std::uint8_t direction = 0; // 0..3 (one of the four horizontal directions)
  std::array<ItemStack, MAX_LEN * 4> slots{};

  void update(float dt_seconds);
};
static_assert(BeltSegment::SLOTS_PER_TILE == 4, "Belt layout is part of the contract");
static_assert(BeltSegment::MAX_LEN * 4 == 128, "Belt segment holds 128 stacks");

struct Inserter {
  Vec3i pos{};
  std::uint8_t direction = 0;
  DefId filter_item = 0;      // 0 = no item filter
  std::uint64_t tag_mask = 0; // tag filter mask
  float cooldown = 0.0f;      // seconds until the next transfer
};

// A request from industry to sim logistics: "deliver `count` of `item` to
// `machine`/`target`". sim turns it into a Job; industry never creates jobs.
struct HaulRequest {
  DefId item = 0;
  std::uint16_t count = 0;
  EntityId machine = kNoEntity;
  Vec3i target{};
  std::uint8_t priority = 3; // 1 (highest) .. 5 (lowest)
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

// Pipe network. State is opaque and owned by the industry module; the handle is
// borrowed. `update()` is called at 10 Hz (pressure/flow).
class PipeNetwork {
public:
  struct Impl; // opaque, defined and owned by the industry module

  PipeNetwork() noexcept = default;
  explicit PipeNetwork(Impl* impl) noexcept : impl_(impl) {}

  void add_pipe(Vec3i p);
  void update(float dt_seconds);

private:
  Impl* impl_ = nullptr; // borrowed; owned by the industry module
};

// Signal values are int32. String names are interned only at load/UI
// boundaries; hot logic uses SignalId. State is opaque and owned by the
// industry module; the handle is borrowed.
class SignalNetwork {
public:
  struct Impl; // opaque, defined and owned by the industry module

  SignalNetwork() noexcept = default;
  explicit SignalNetwork(Impl* impl) noexcept : impl_(impl) {}

  SignalId intern(std::string_view name);
  void set_signal(SignalId id, std::int32_t value);
  std::int32_t get_signal(SignalId id) const;
  void update(float dt_seconds); // called at 4 Hz

private:
  Impl* impl_ = nullptr; // borrowed; owned by the industry module
};

} // namespace nd
