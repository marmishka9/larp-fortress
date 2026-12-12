#pragma once

// ---------------------------------------------------------------------------
// contracts/ui_bridge.hpp
// Stability: PROVISIONAL (docs/CONTRACTS.md §1.1).
//
// Godot-agnostic boundary between the simulation and the UI. The Godot adapter
// (src/ui_bridge, a godot::Node named SimServer) implements SimApi and
// translates godot::Dictionary/Packed*Array into UiArgs/UiResult. Keeping this
// header free of godot-cpp lets it compile standalone.
//
// Threading/usage contract:
//   * every SimApi method and every UiSink callback runs on the Godot main
//     thread;
//   * at most one non-event call per frame; events (UiSignal) may arrive
//     several times per frame;
//   * commands are queued and applied at the start of the next simulation
//     tick; no simulation state is mutated from the UI thread;
//   * errors are returned as CommandCode values, never thrown.
//
// State ownership: SimApi and UiSink are pure interfaces; their implementations
// own all mutable state privately (opaque Impl in src/ui_bridge), so this
// contract has no value state to hide and remains godot-cpp-free.
// ---------------------------------------------------------------------------

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "contracts/core.hpp"

namespace nd {

enum class CommandCode : std::int32_t {
  Ok = 0,
  Invalid = 1,  // malformed command/arguments
  Denied = 2,   // legal command rejected by game rules
  NotReady = 3, // no game loaded / save in progress
};

// `detail` is a localization key or a short diagnostic; boundary only.
struct CommandResult {
  CommandCode code = CommandCode::Ok;
  std::string detail;
};

// Packed argument/result buffers. Layout mirrors what the UI already has:
// consecutive int32/float arrays plus an optional text field (paths, keys).
// The struct owns its vectors; callers may move them.
struct UiArgs {
  std::vector<std::int32_t> i32;
  std::vector<float> f32;
  std::string text;
};

struct UiResult {
  std::vector<std::int32_t> i32;
  std::vector<float> f32;
  std::string text;
};

// Signals pushed from the simulation to the UI.
enum class UiSignal : std::uint8_t {
  TickDone = 0,
  Event = 1,
  Alert = 2,
  SelectionChanged = 3,
};

// Implemented by the UI layer. The pointer passed to SimApi::set_sink is
// borrowed: the sink must outlive the SimApi instance (or be detached with
// set_sink(nullptr)).
class UiSink {
public:
  virtual ~UiSink() = default;
  virtual void on_ui_signal(UiSignal signal, const UiResult& payload) = 0;
};

// Implemented by ui_bridge. Command/query names are localization-independent
// identifiers ("move", "build", "world.slice", ...) resolved by the module.
class SimApi {
public:
  virtual ~SimApi() = default;

  virtual void start_new_game(std::uint64_t seed, const UiArgs& params) = 0;
  virtual CommandResult load_game(std::string_view path) = 0;
  virtual CommandResult save_game(std::string_view path) = 0;

  // speed: 1, 2, 4 or 8 (x1/x2/x4/x8 target tick rate); pause() is separate.
  virtual void set_speed(std::int32_t speed) = 0;
  virtual void pause(bool paused) = 0;

  virtual CommandResult issue_command(std::string_view command, const UiArgs& args) = 0;
  virtual UiResult query(std::string_view what, const UiArgs& args) = 0;

  virtual void set_sink(UiSink* sink) = 0;
};

} // namespace nd
