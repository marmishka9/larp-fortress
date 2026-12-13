// tests/ui_bridge/test_sim_api.cpp — тесты зоны ui_bridge (M10-UI-BRIDGE-01).
//
// Зона: tests/ui_bridge/** (AGENTS.md §2). Проверяем godot-независимый
// ConcreteSimApi без Godot:
//   * команды копятся и применяются на tick-барьере (FIFO), не раньше;
//   * ошибки — значения CommandCode (NotReady/Invalid/Denied), без исключений;
//   * query отдаёт снимок и не мутирует состояние/очередь/RNG;
//   * UiSink получает TickDone каждый тик и Alert на отклонённую команду;
//   * одинаковый seed + поток команд дают одинаковый результат (детерминизм);
//   * set_speed/pause/save/load ведут себя предсказуемо.
//
// Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии,
// иначе встроенный mini-раннер.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

#include "contracts/ui_bridge.hpp"
#include "ui_bridge.hpp"

namespace {

// Sink, запоминающий все сигналы и payload'ы для проверок.
struct RecordingSink final : nd::UiSink {
  struct Entry {
    nd::UiSignal signal;
    nd::UiResult payload;
  };

  std::vector<Entry> entries;

  void on_ui_signal(nd::UiSignal signal, const nd::UiResult& payload) override {
    entries.push_back(Entry{signal, payload});
  }

  std::size_t count(nd::UiSignal signal) const {
    std::size_t total = 0;
    for (const Entry& entry : entries) {
      if (entry.signal == signal) {
        ++total;
      }
    }
    return total;
  }

  const nd::UiResult* first(nd::UiSignal signal) const {
    for (const Entry& entry : entries) {
      if (entry.signal == signal) {
        return &entry.payload;
      }
    }
    return nullptr;
  }
};

nd::ConcreteSimApi make_game(std::uint64_t seed = 1, std::int32_t units = 0,
                             std::int32_t credits = 100) {
  nd::ConcreteSimApi api;
  nd::UiArgs params;
  params.i32 = {units, credits};
  api.start_new_game(seed, params);
  return api;
}

nd::UiArgs i32_args(std::initializer_list<std::int32_t> values) {
  nd::UiArgs args;
  args.i32.assign(values.begin(), values.end());
  return args;
}

std::int32_t query_i32(nd::ConcreteSimApi& api, std::string_view what, std::size_t index) {
  const nd::UiResult result = api.query(what, nd::UiArgs{});
  return result.i32.at(index);
}

} // namespace

TEST_CASE("ui_bridge: commands queue and apply at the tick barrier", "[ui_bridge][queue]") {
  nd::ConcreteSimApi api = make_game(7, 0, 100);

  REQUIRE(api.has_game());
  REQUIRE(api.pending_commands() == 0);

  nd::UiArgs recruit = i32_args({3});
  REQUIRE(api.issue_command("recruit", recruit).code == nd::CommandCode::Ok);

  nd::UiArgs build;
  build.text = "workshop";
  REQUIRE(api.issue_command("build", build).code == nd::CommandCode::Ok);

  // До барьера команды только в очереди: состояние симуляции не меняется.
  REQUIRE(api.pending_commands() == 2);
  REQUIRE(query_i32(api, "units", 0) == 0);
  REQUIRE(query_i32(api, "structures", 0) == 0);
  REQUIRE(query_i32(api, "credits", 0) == 100);
  REQUIRE(api.current_tick() == 0);

  api.tick();

  // Барьер применил очередь в порядке постановки.
  REQUIRE(api.pending_commands() == 0);
  REQUIRE(query_i32(api, "units", 0) == 3);
  REQUIRE(query_i32(api, "structures", 0) == 1);
  REQUIRE(query_i32(api, "credits", 0) == 90);
  REQUIRE(api.current_tick() == 1);
}

TEST_CASE("ui_bridge: query returns a snapshot without mutating the simulation",
          "[ui_bridge][query]") {
  nd::ConcreteSimApi api = make_game(1, 2, 50);
  RecordingSink sink;
  api.set_sink(&sink);

  nd::UiArgs recruit = i32_args({4});
  REQUIRE(api.issue_command("recruit", recruit).code == nd::CommandCode::Ok);

  const nd::Tick tick_before = api.current_tick();
  const std::size_t pending_before = api.pending_commands();

  const nd::UiResult state = api.query("state", nd::UiArgs{});
  REQUIRE(state.i32.size() == 7);
  REQUIRE(state.i32[0] == static_cast<std::int32_t>(tick_before));
  REQUIRE(state.i32[1] == 2); // units не изменились
  REQUIRE(state.i32[2] == 50);

  // Запросы не трогают очередь, часы и не шлют сигналов.
  REQUIRE(api.pending_commands() == pending_before);
  REQUIRE(api.current_tick() == tick_before);
  REQUIRE(query_i32(api, "queue", 0) == 1);
  REQUIRE(sink.entries.empty());

  // Неизвестный запрос — пустой результат, тоже без мутаций.
  REQUIRE(api.query("does.not.exist", nd::UiArgs{}).i32.empty());
  REQUIRE(api.pending_commands() == pending_before);
}

TEST_CASE("ui_bridge: command errors are CommandCode values", "[ui_bridge][errors]") {
  nd::ConcreteSimApi api;
  const nd::UiArgs empty;

  // Игра не загружена -> NotReady.
  REQUIRE(api.issue_command("noop", empty).code == nd::CommandCode::NotReady);
  REQUIRE(api.load_game("missing").code == nd::CommandCode::NotReady);
  REQUIRE(api.save_game("slot").code == nd::CommandCode::NotReady);

  api.start_new_game(3, empty);

  // Неизвестное имя -> Invalid.
  REQUIRE(api.issue_command("bogus", empty).code == nd::CommandCode::Invalid);

  // Мало аргументов у move -> Invalid.
  REQUIRE(api.issue_command("move", i32_args({1, 2})).code == nd::CommandCode::Invalid);

  // Количество <= 0 у recruit -> Invalid.
  REQUIRE(api.issue_command("recruit", i32_args({0})).code == nd::CommandCode::Invalid);

  // Пустой ключ постройки -> Invalid.
  nd::UiArgs no_key;
  REQUIRE(api.issue_command("build", no_key).code == nd::CommandCode::Invalid);

  // Координаты за пределами -> Denied.
  REQUIRE(api.issue_command("move", i32_args({9999, 0, 0})).code == nd::CommandCode::Denied);

  // Не хватает кредитов -> Denied на постановке.
  nd::ConcreteSimApi poor = make_game(3, 0, 0);
  nd::UiArgs wall;
  wall.text = "wall";
  REQUIRE(poor.issue_command("build", wall).code == nd::CommandCode::Denied);

  // Ни одна ошибочная/отклонённая команда не попала в очередь.
  REQUIRE(api.pending_commands() == 0);
  REQUIRE(poor.pending_commands() == 0);
}

TEST_CASE("ui_bridge: barrier denies commands that became unaffordable and alerts",
          "[ui_bridge][barrier][sink]") {
  // 15 кредитов на две постройки по 10: обе проходят проверку на постановке,
  // но вторая становится недоступной после первой на барьере.
  nd::ConcreteSimApi api = make_game(5, 0, 15);
  RecordingSink sink;
  api.set_sink(&sink);

  nd::UiArgs wall;
  wall.text = "wall";
  REQUIRE(api.issue_command("build", wall).code == nd::CommandCode::Ok);
  REQUIRE(api.issue_command("build", wall).code == nd::CommandCode::Ok);

  api.tick();

  REQUIRE(api.last_tick_results().size() == 2);
  REQUIRE(api.last_tick_results()[0].code == nd::CommandCode::Ok);
  REQUIRE(api.last_tick_results()[1].code == nd::CommandCode::Denied);

  REQUIRE(query_i32(api, "credits", 0) == 5);
  REQUIRE(query_i32(api, "structures", 0) == 1);

  REQUIRE(sink.count(nd::UiSignal::Alert) == 1);
  REQUIRE(sink.count(nd::UiSignal::TickDone) == 1);

  const nd::UiResult* alert = sink.first(nd::UiSignal::Alert);
  REQUIRE(alert != nullptr);
  REQUIRE(alert->i32.size() == 1);
  REQUIRE(alert->i32[0] == static_cast<std::int32_t>(nd::CommandCode::Denied));
  REQUIRE(alert->text.find("build") != std::string::npos);
}

TEST_CASE("ui_bridge: sink receives TickDone with a snapshot every tick", "[ui_bridge][sink]") {
  nd::ConcreteSimApi api = make_game(9, 1, 20);
  RecordingSink sink;
  api.set_sink(&sink);

  api.tick();
  api.tick();

  REQUIRE(sink.count(nd::UiSignal::TickDone) == 2);
  REQUIRE(sink.count(nd::UiSignal::Alert) == 0);
  REQUIRE(api.current_tick() == 2);

  // Последний TickDone совпадает со снимком состояния.
  REQUIRE(!sink.entries.empty());
  const nd::UiResult& last = sink.entries.back().payload;
  REQUIRE(last.i32.size() == 7);
  REQUIRE(last.i32[0] == 2); // tick low
  REQUIRE(last.i32[1] == 1); // units

  // Отсоединение sink'а прекращает колбэки.
  api.set_sink(nullptr);
  api.tick();
  REQUIRE(sink.count(nd::UiSignal::TickDone) == 2);
}

TEST_CASE("ui_bridge: tick before a game is loaded is inert", "[ui_bridge][barrier]") {
  nd::ConcreteSimApi api;
  RecordingSink sink;
  api.set_sink(&sink);

  REQUIRE_FALSE(api.has_game());
  api.tick();

  REQUIRE(api.current_tick() == 0);
  REQUIRE(api.pending_commands() == 0);
  REQUIRE(sink.entries.empty());
}

TEST_CASE("ui_bridge: same seed and command stream are deterministic", "[ui_bridge][determinism]") {
  nd::ConcreteSimApi first = make_game(20261213, 0, 100);
  nd::ConcreteSimApi second = make_game(20261213, 0, 100);

  for (std::int32_t i = 0; i < 25; ++i) {
    nd::UiArgs recruit = i32_args({(i % 3) + 1});
    REQUIRE(first.issue_command("recruit", recruit).code == nd::CommandCode::Ok);
    REQUIRE(second.issue_command("recruit", recruit).code == nd::CommandCode::Ok);

    nd::UiArgs move = i32_args({i, -i, 0});
    REQUIRE(first.issue_command("move", move).code == nd::CommandCode::Ok);
    REQUIRE(second.issue_command("move", move).code == nd::CommandCode::Ok);

    first.tick();
    second.tick();
  }

  const nd::UiResult a = first.query("state", nd::UiArgs{});
  const nd::UiResult b = second.query("state", nd::UiArgs{});
  REQUIRE(a.i32.size() == b.i32.size());
  for (std::size_t i = 0; i < a.i32.size(); ++i) {
    REQUIRE(a.i32[i] == b.i32[i]);
  }
  REQUIRE(first.current_tick() == second.current_tick());
}

TEST_CASE("ui_bridge: set_speed validates and pause stops the clock", "[ui_bridge][speed][pause]") {
  nd::ConcreteSimApi api = make_game(1, 0, 10);

  REQUIRE(query_i32(api, "speed", 0) == 1);
  api.set_speed(8);
  REQUIRE(query_i32(api, "speed", 0) == 8);
  api.set_speed(3); // невалидно — скорость не меняется
  REQUIRE(query_i32(api, "speed", 0) == 8);

  api.tick();
  REQUIRE(api.current_tick() == 1);

  api.pause(true);
  REQUIRE(query_i32(api, "paused", 0) == 1);
  api.tick();
  api.tick();
  REQUIRE(api.current_tick() == 1); // часы стоят на паузе

  api.pause(false);
  api.tick();
  REQUIRE(api.current_tick() == 2);
}

TEST_CASE("ui_bridge: save and load restore the bridge snapshot", "[ui_bridge][save]") {
  nd::ConcreteSimApi api = make_game(1, 0, 100);

  nd::UiArgs recruit = i32_args({5});
  REQUIRE(api.issue_command("recruit", recruit).code == nd::CommandCode::Ok);
  api.tick();
  REQUIRE(query_i32(api, "units", 0) == 5);

  REQUIRE(api.save_game("slot-a").code == nd::CommandCode::Ok);
  const nd::Tick saved_tick = api.current_tick();

  // Меняем состояние после сохранения.
  nd::UiArgs recruit_more = i32_args({5});
  REQUIRE(api.issue_command("recruit", recruit_more).code == nd::CommandCode::Ok);
  api.tick();
  REQUIRE(query_i32(api, "units", 0) == 10);

  REQUIRE(api.load_game("slot-a").code == nd::CommandCode::Ok);
  REQUIRE(query_i32(api, "units", 0) == 5);
  REQUIRE(api.current_tick() == saved_tick);
  REQUIRE(api.pending_commands() == 0);

  // Пустой слот и пустой путь — ошибки по значению, без исключений.
  REQUIRE(api.load_game("empty-slot").code == nd::CommandCode::NotReady);
  REQUIRE(api.save_game("").code == nd::CommandCode::Invalid);
}
