#include "ui_bridge.hpp"

namespace nd {

namespace {

constexpr const char* kStubDetail = "stub: not implemented";

} // namespace

void register_ui_bridge() {
  // TODO(T0.9): SimServer (godot::Node) и трансляция Dictionary в UiArgs
  // появятся в M6.
}

void StubSimApi::start_new_game(std::uint64_t seed, const UiArgs& params) {
  (void)seed;
  (void)params;
}

CommandResult StubSimApi::load_game(std::string_view path) {
  (void)path;
  return {CommandCode::NotReady, kStubDetail};
}

CommandResult StubSimApi::save_game(std::string_view path) {
  (void)path;
  return {CommandCode::NotReady, kStubDetail};
}

void StubSimApi::set_speed(std::int32_t speed) {
  (void)speed;
}

void StubSimApi::pause(bool paused) {
  (void)paused;
}

CommandResult StubSimApi::issue_command(std::string_view command, const UiArgs& args) {
  (void)command;
  (void)args;
  return {CommandCode::NotReady, kStubDetail};
}

UiResult StubSimApi::query(std::string_view what, const UiArgs& args) {
  (void)what;
  (void)args;
  return {};
}

void StubSimApi::set_sink(UiSink* sink) {
  (void)sink;
}

} // namespace nd
