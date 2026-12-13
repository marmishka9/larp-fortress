#pragma once

// Godot-независимый мост UI↔sim (M10-UI-BRIDGE-01).
//
// Здесь два SimApi:
//   * StubSimApi — не падающая заглушка (T0.9): любая команда -> NotReady;
//   * ConcreteSimApi — рабочая реализация без godot-cpp: копит команды и
//     применяет их на tick-барьере (tick()), отдаёт query-снимки и уведомляет
//     UiSink о TickDone/Alert. Godot-адаптер SimServer (godot/ui/**) будет
//     звать tick() раз в кадр и переводить Dictionary/Packed*Array в
//     UiArgs/UiResult.
//
// Зона: src/ui_bridge/** (AGENTS.md §2).

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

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

// Конкретная godot-независимая реализация SimApi.
//
// Модель тика:
//   * issue_command() проверяет команду и, если она допустима, кладёт её в
//     очередь; состояние симуляции не меняется;
//   * tick() — tick-барьер: применяет очередь в порядке постановки, затем
//     (если не пауза) продвигает тик и детерминированный симулятор, после чего
//     шлёт sink-у TickDone. Отклонённые на барьере команды (например, ресурс
//     кончился между постановкой и применением) дают Alert с CommandCode в
//     payload и попадают в last_tick_results();
//   * query() отдаёт снимок и никогда не мутирует состояние и очередь.
//
// Распознаваемые команды (имена — localization-independent идентификаторы):
//   * "noop"    — ничего не делает;
//   * "move"    — i32[0..2] = x, y, z; меньше трёх аргументов -> Invalid;
//                 выход за ±4096 -> Denied;
//   * "recruit" — i32[0] = количество (по умолчанию 1); < 1 -> Invalid;
//                 превышение лимита юнитов -> Denied;
//   * "build"   — text = ключ постройки (не пустой); пусто -> Invalid;
//                 не хватает кредитов -> Denied.
//
// Запросы:
//   * "state"   — i32 = [tick_low, units, credits, structures, cycles,
//                       speed, paused] (7 значений);
//   * "tick", "units", "credits", "structures", "cycles", "queue",
//     "cursor" (i32 = [x, y, z]), "speed", "paused".
// Неизвестный запрос отдаёт пустой UiResult. query() не трогает RNG и queue.
//
// Сохранения: до подключения save-модуля мост держит снимки в памяти по
// строковому слоту (path). Реальный файловый сейв появится в save-зоне.
class ConcreteSimApi final : public SimApi {
public:
  ConcreteSimApi();
  ~ConcreteSimApi() override;

  ConcreteSimApi(const ConcreteSimApi&) = delete;
  ConcreteSimApi& operator=(const ConcreteSimApi&) = delete;
  ConcreteSimApi(ConcreteSimApi&&) noexcept;
  ConcreteSimApi& operator=(ConcreteSimApi&&) noexcept;

  void start_new_game(std::uint64_t seed, const UiArgs& params) override;
  CommandResult load_game(std::string_view path) override;
  CommandResult save_game(std::string_view path) override;
  void set_speed(std::int32_t speed) override;
  void pause(bool paused) override;
  CommandResult issue_command(std::string_view command, const UiArgs& args) override;
  UiResult query(std::string_view what, const UiArgs& args) override;
  void set_sink(UiSink* sink) override;

  // Tick-барьер (не входит в SimApi). Применяет очередь команд, продвигает
  // симуляцию на один тик вне паузы, шлёт sink-у Alert/TickDone. Пока игра не
  // загружена — ничего не делает и сигналов не шлёт.
  void tick();

  // Состояние для драйвера и тестов зоны.
  bool has_game() const noexcept;
  Tick current_tick() const noexcept;
  std::size_t pending_commands() const noexcept;
  // Результаты применения очереди на последнем tick(): по одному на команду,
  // в порядке постановки (Ok/Denied). Очищается в начале каждого tick().
  const std::vector<CommandResult>& last_tick_results() const noexcept;

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace nd
