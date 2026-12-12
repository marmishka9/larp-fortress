#pragma once

// Заглушка модуля ui_bridge (T0.9): godot-независимый мост UI↔sim.
//
// SimApi — абстрактный контракт; StubSimApi даёт не падающую реализацию,
// которая отвечает NotReady на любую команду, пока реального моста нет.
//
// Зона: src/ui_bridge/**, godot/ui/** (AGENTS.md §2).

#include "contracts/ui_bridge.hpp"

namespace nd {

// Регистрирует модуль в умбрелле (src/registry/register_all.cpp).
void register_ui_bridge();

// Заглушка SimApi: команды возвращают CommandCode::NotReady, запросы пусты.
class StubSimApi final : public SimApi {
public:
  void start_new_game(std::uint64_t seed, const UiArgs& params) override;
  CommandResult load_game(std::string_view path) override;
  CommandResult save_game(std::string_view path) override;
  void set_speed(std::int32_t speed) override;
  void pause(bool paused) override;
  CommandResult issue_command(std::string_view command, const UiArgs& args) override;
  UiResult query(std::string_view what, const UiArgs& args) override;
  void set_sink(UiSink* sink) override;
};

} // namespace nd
