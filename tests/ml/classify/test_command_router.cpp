// tests/ml/classify/test_command_router.cpp — тесты задачи M10-ML-03.
//
// Зона: tests/ml/classify/** (AGENTS.md §2). Сеть не используется:
//   * чистый путь nd::route_command() вообще не требует MlClient;
//   * ML-путь подменяет MlClient фейком ниже (как в test_intent_classifier.cpp),
//     ответ модели «доставляется» вручную через complete().
//
// Покрытие:
//   * шесть команд (dig/build/haul/trade/attack/idle) распознаются по тексту;
//   * координаты и числа извлекаются: целые — в i32 (x,y,z), дробные — в f32;
//   * отрицательные числа, лимит аргументов, цифры внутри слов не считаются;
//   * неизвестная фраза и низкая уверенность дают fallback с reason;
//   * CommandSpec -> UiArgs -> CommandSpec без потери i32/f32/text;
//   * детерминизм и отсутствие сети (клиент не трогается при выключенном ML);
//   * ответ модели уточняет имя команды на тех же аргументах, низкая
//     уверенность модели и cancel_stale оставляют fallback.
//
// Сборка/запуск:
//   cmake --build build/tasks/M10-ML-03 --target ml_classify ml_classify_tests -j
//   ctest --test-dir build/tasks/M10-ML-03 -R ml_classify --output-on-failure

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <utility>
#include <vector>

#include "command_router.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

// Окно устаревания фейка совпадает с дефолтом классификатора и HttpMlClient.
constexpr nd::Tick kFakeStaleWindow = 200;

// Фейковый MlClient: FIFO-семантика контракта, окно устаревания как у
// HttpMlClient. Ответ модели тест доставляет вручную через complete().
class FakeMlClient final : public nd::MlClient {
public:
  void configure(const nd::MlConfig& config) override {
    if (!config.enabled) {
      requests_.clear();
      results_.clear();
    }
  }

  void enqueue(nd::MlRequest request) override {
    requests_.push_back(std::move(request));
  }

  bool poll(nd::MlResult& out) override {
    if (results_.empty()) {
      return false;
    }
    out = std::move(results_.front().result);
    results_.pop_front();
    return true;
  }

  void cancel_stale(nd::Tick current_tick) override {
    const auto stale = [current_tick](nd::Tick created) {
      if (current_tick <= created) {
        return false;
      }
      return (current_tick - created) > kFakeStaleWindow;
    };
    requests_.erase(std::remove_if(requests_.begin(), requests_.end(),
                                   [&stale](const nd::MlRequest& request) {
                                     return stale(request.created_tick);
                                   }),
                    requests_.end());
    results_.erase(std::remove_if(results_.begin(), results_.end(),
                                  [&stale](const Done& done) { return stale(done.tick); }),
                   results_.end());
  }

  // Отвечает на самый старый запрос (FIFO). Ответ без запроса фиксируется.
  void complete(const std::string& json, float confidence) {
    if (requests_.empty()) {
      ++protocol_violations;
      return;
    }
    const nd::Tick tick = requests_.front().created_tick;
    requests_.pop_front();

    nd::MlResult result;
    result.ok = true;
    result.json = json;
    result.confidence = confidence;
    result.error.clear();
    results_.push_back(Done{tick, std::move(result)});
  }

  std::size_t request_count() const {
    return requests_.size();
  }

  int protocol_violations = 0;

private:
  struct Done {
    nd::Tick tick = 0;
    nd::MlResult result;
  };

  std::deque<nd::MlRequest> requests_;
  std::deque<Done> results_;
};

nd::MlConfig enabled_config(std::string model = "test-model") {
  nd::MlConfig config;
  config.enabled = true;
  config.base_url = "http://127.0.0.1:9"; // фейк не делает сетевых вызовов
  config.model = std::move(model);
  config.tasks.fill(false);
  config.tasks[nd::ml_task_index(nd::MlTask::ActionForecast)] = true;
  return config;
}

std::string model_json(nd::Intent intent, float confidence) {
  std::string json = "{\"intent\":\"";
  json += nd::intent_name(intent);
  json += "\",\"confidence\":";
  json += std::to_string(confidence);
  json += "}";
  return json;
}

} // namespace

TEST_CASE("ml_classify: router understands six intents", "[ml]") {
  const auto check = [](const char* text, const char* expected_name) {
    const nd::CommandSpec spec = nd::route_command(text);
    REQUIRE_FALSE(spec.fallback);
    REQUIRE(spec.name == expected_name);
    REQUIRE(spec.confidence >= 0.3f);
    REQUIRE(spec.text == text);
    REQUIRE_FALSE(spec.reason.empty());
  };

  check("dig a tunnel", "dig");
  check("build a wall", "build");
  check("haul the ore crates", "haul");
  check("trade with the trader", "trade");
  check("attack the raiders", "attack");
  check("wait here", "idle");
}

TEST_CASE("ml_classify: router extracts coordinates", "[ml]") {
  const nd::CommandSpec spec = nd::route_command("dig at 3 -4 5");
  REQUIRE_FALSE(spec.fallback);
  REQUIRE(spec.name == "dig");
  REQUIRE(spec.i32.size() == std::size_t{3});
  REQUIRE(spec.i32[0] == 3);
  REQUIRE(spec.i32[1] == -4);
  REQUIRE(spec.i32[2] == 5);
  REQUIRE(spec.f32.empty());

  const nd::CommandCoords coords = nd::command_coords(spec);
  REQUIRE(coords.x == 3);
  REQUIRE(coords.y == -4);
  REQUIRE(coords.z == 5);

  // Цифры внутри слов — не аргументы: "3d" и "x2" отбрасываются.
  const nd::CommandSpec filtered = nd::route_command("dig 3d model x2 7");
  REQUIRE(filtered.i32.size() == std::size_t{1});
  REQUIRE(filtered.i32[0] == 7);
}

TEST_CASE("ml_classify: router parses negative and fractional numbers", "[ml]") {
  const nd::CommandSpec attack = nd::route_command("attack -12 -34 -56");
  REQUIRE(attack.name == "attack");
  REQUIRE(attack.i32 == (std::vector<std::int32_t>{-12, -34, -56}));

  const nd::CommandSpec trade = nd::route_command("trade 2.5 -0.5 goods");
  REQUIRE(trade.name == "trade");
  REQUIRE(trade.i32.empty());
  REQUIRE(trade.f32.size() == std::size_t{2});
  REQUIRE(trade.f32[0] == 2.5f);
  REQUIRE(trade.f32[1] == -0.5f);

  // Лимит аргументов действует на каждый список отдельно.
  nd::CommandRouterConfig limited_config;
  limited_config.max_args = 2;
  const nd::CommandSpec limited = nd::route_command("dig 1 2 3 4 5", limited_config);
  REQUIRE(limited.i32.size() == std::size_t{2});
  REQUIRE(limited.i32[0] == 1);
  REQUIRE(limited.i32[1] == 2);
}

TEST_CASE("ml_classify: unknown command falls back with reason", "[ml]") {
  const nd::CommandSpec spec = nd::route_command("dance wildly");
  REQUIRE(spec.fallback);
  REQUIRE(spec.name == nd::kFallbackCommandName);
  REQUIRE(spec.confidence == 0.0f);
  REQUIRE(spec.reason.find("fallback") != std::string::npos);
  REQUIRE(spec.reason.find("no intent") != std::string::npos);
  REQUIRE(spec.i32.empty());
  REQUIRE(spec.f32.empty());
  REQUIRE(spec.text == "dance wildly");
}

TEST_CASE("ml_classify: low confidence falls back", "[ml]") {
  nd::CommandRouterConfig strict_config;
  strict_config.min_confidence = 0.95f;

  const nd::CommandSpec low = nd::route_command("dig at 3 4 5", strict_config);
  REQUIRE(low.fallback);
  REQUIRE(low.name == nd::kFallbackCommandName);
  REQUIRE(low.reason.find("confidence") != std::string::npos);
  REQUIRE(low.confidence < strict_config.min_confidence);
  // Аргументы fallback-команды не заполняются: её не исполняют.
  REQUIRE(low.i32.empty());
  REQUIRE(low.f32.empty());

  // Тот же текст с дефолтным порогом — распознанная команда.
  const nd::CommandSpec normal = nd::route_command("dig at 3 4 5");
  REQUIRE_FALSE(normal.fallback);
  REQUIRE(normal.i32.size() == std::size_t{3});
}

TEST_CASE("ml_classify: CommandSpec survives UiArgs round trip", "[ml]") {
  const nd::CommandSpec original = nd::route_command("build 12 -7 3 and mix 4.5");
  REQUIRE_FALSE(original.fallback);
  REQUIRE(original.name == "build");
  REQUIRE(original.i32.size() == std::size_t{3});
  REQUIRE(original.f32.size() == std::size_t{1});

  const nd::UiArgs args = nd::to_ui_args(original);
  REQUIRE(args.i32 == original.i32);
  REQUIRE(args.f32 == original.f32);
  REQUIRE(args.text == original.text);

  const nd::CommandSpec restored = nd::command_from_ui_args(original.name, args);
  REQUIRE(restored.name == original.name);
  REQUIRE(restored.i32 == original.i32);
  REQUIRE(restored.f32 == original.f32);
  REQUIRE(restored.text == original.text);
  REQUIRE_FALSE(restored.fallback);
}

TEST_CASE("ml_classify: router is deterministic and offline", "[ml]") {
  const nd::CommandSpec first = nd::route_command("копать -1 2 -3");
  const nd::CommandSpec second = nd::route_command("копать -1 2 -3");
  REQUIRE(first.name == "dig");
  REQUIRE(first.name == second.name);
  REQUIRE(first.i32 == second.i32);
  REQUIRE(first.f32 == second.f32);
  REQUIRE(first.text == second.text);
  REQUIRE(first.confidence == second.confidence);
  REQUIRE(first.reason == second.reason);
  REQUIRE(first.fallback == second.fallback);
  REQUIRE(first.i32 == (std::vector<std::int32_t>{-1, 2, -3}));

  // Выключенный ML: локальный результат и ни одного обращения к клиенту.
  FakeMlClient client;
  nd::CommandRouter router(client);
  router.configure(nd::MlConfig{}); // enabled == false по умолчанию
  REQUIRE_FALSE(router.ml_active());

  const nd::CommandSpec offline = router.route({"dig 1 2 3", 0});
  REQUIRE_FALSE(offline.fallback);
  REQUIRE(offline.name == "dig");
  REQUIRE(router.pending_size() == std::size_t{0});
  REQUIRE(client.request_count() == std::size_t{0});

  nd::CommandSpec out;
  REQUIRE_FALSE(router.poll(0, out));
  REQUIRE(client.request_count() == std::size_t{0});
}

TEST_CASE("ml_classify: model intent refines the same arguments", "[ml]") {
  FakeMlClient client;
  nd::CommandRouter router(client);
  router.configure(enabled_config());
  REQUIRE(router.ml_active());

  const nd::CommandSpec immediate = router.route({"dig 1 2 3", 10});
  REQUIRE_FALSE(immediate.fallback);
  REQUIRE(immediate.name == "dig");
  REQUIRE(immediate.i32.size() == std::size_t{3});
  REQUIRE(client.request_count() == std::size_t{1});
  REQUIRE(router.pending_size() == std::size_t{1});

  client.complete(model_json(nd::Intent::Build, 0.9f), 0.9f);
  nd::CommandSpec out;
  REQUIRE(router.poll(10, out));
  REQUIRE(out.name == "build");
  REQUIRE(out.text == "dig 1 2 3");
  REQUIRE(out.i32 == immediate.i32);
  const nd::CommandCoords coords = nd::command_coords(out);
  REQUIRE(coords.x == 1);
  REQUIRE(coords.y == 2);
  REQUIRE(coords.z == 3);
  REQUIRE(out.confidence > 0.85f);
  REQUIRE(out.reason.find("model") != std::string::npos);
  REQUIRE_FALSE(out.fallback);
  REQUIRE(router.pending_size() == std::size_t{0});
  REQUIRE(client.protocol_violations == 0);
}

TEST_CASE("ml_classify: weak model answer keeps fallback", "[ml]") {
  FakeMlClient client;
  nd::CommandRouter router(client);
  router.configure(enabled_config());

  const nd::CommandSpec immediate = router.route({"attack now", 5});
  REQUIRE_FALSE(immediate.fallback);
  REQUIRE(immediate.name == "attack");

  client.complete(model_json(nd::Intent::Attack, 0.2f), 0.2f);
  nd::CommandSpec out;
  REQUIRE_FALSE(router.poll(5, out));
  // Ожидание снято: слабый ответ не висит и не привяжется к новой команде.
  REQUIRE(router.pending_size() == std::size_t{0});
}

TEST_CASE("ml_classify: cancel_stale drops the pending text", "[ml]") {
  FakeMlClient client;
  nd::CommandRouter router(client);
  router.configure(enabled_config());

  router.route({"dig 4 5 6", 10});
  REQUIRE(router.pending_size() == std::size_t{1});
  client.complete(model_json(nd::Intent::Haul, 0.95f), 0.95f);

  router.cancel_stale(500);
  REQUIRE(router.pending_size() == std::size_t{0});

  nd::CommandSpec out;
  REQUIRE_FALSE(router.poll(500, out)); // resync-дренаж клиента

  // После resync маршрутизация снова работает и не наследует старый ответ.
  router.route({"build 7 8 9", 500});
  REQUIRE(router.pending_size() == std::size_t{1});
  client.complete(model_json(nd::Intent::Build, 0.95f), 0.95f);
  REQUIRE(router.poll(500, out));
  REQUIRE(out.name == "build");
  REQUIRE(out.text == "build 7 8 9");
  const nd::CommandCoords coords = nd::command_coords(out);
  REQUIRE(coords.x == 7);
  REQUIRE(coords.y == 8);
  REQUIRE(coords.z == 9);
}
