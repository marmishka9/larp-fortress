// tests/ml/dialogue/test_ml_config.cpp — тесты задачи M41-ML-02.
//
// Зона: tests/ml/dialogue/** (AGENTS.md §2). Сеть не используется: MlClient
// подменяется фейком, cpp-httplib/simdjson в тест не подключаются.
//
// Покрытие:
//   * normalize: пустой/пробельный base_url и пустая модель => ML off;
//   * normalize: timeout_ms/max_tokens/temperature зажимаются в границы;
//   * valid/active: задача учитывается, выключенный ML неактивен;
//   * DialogueService с off/битым конфигом всегда Fallback без enqueue;
//   * ошибка клиента (сеть недоступна) оставляет сервис в Fallback.
//
// Сборка/запуск:
//   cmake --build build/tasks/M41-ML-02 --target ml_dialogue ml_dialogue_tests
//   ctest --test-dir build/tasks/M41-ML-02 -R ml_dialogue --output-on-failure

#include <cstddef>
#include <cstdint>
#include <deque>
#include <limits>
#include <string>
#include <utility>

#include "dialogue_service.hpp"
#include "ml_config.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

// Считающий фейк: проверяет, что сервис не ставит запрос в очередь, и умеет
// доставить заранее заданный результат (например, ошибку сети) без сети.
class CountingMlClient final : public nd::MlClient {
public:
  void configure(const nd::MlConfig&) override {}

  void enqueue(nd::MlRequest) override {
    ++enqueued_;
  }

  bool poll(nd::MlResult& out) override {
    if (results_.empty()) {
      return false;
    }
    out = std::move(results_.front());
    results_.pop_front();
    return true;
  }

  void cancel_stale(nd::Tick) override {}

  void push_result(nd::MlResult result) {
    results_.push_back(std::move(result));
  }

  std::size_t enqueued() const {
    return enqueued_;
  }

private:
  std::size_t enqueued_ = 0;
  std::deque<nd::MlResult> results_;
};

nd::MlConfig enabled_config() {
  nd::MlConfig config;
  config.enabled = true;
  config.base_url = "http://127.0.0.1:9/v1"; // фейк не делает сетевых вызовов
  config.model = "test-model";
  config.tasks.fill(false);
  config.tasks[nd::ml_task_index(nd::MlTask::DialogueText)] = true;
  return config;
}

nd::DialogueInput make_input() {
  nd::DialogueInput input;
  input.speaker_name = "Mira";
  input.role = "medic";
  input.mood.mood = 0;
  input.mood.stress = 0;
  input.event = "radio silence";
  input.created_tick = 7;
  return input;
}

} // namespace

TEST_CASE("ml_config: default config is off and invalid", "[ml]") {
  const nd::MlConfig defaults;
  REQUIRE_FALSE(defaults.enabled);
  REQUIRE(nd::ml_text_blank(defaults.base_url));
  REQUIRE_FALSE(nd::ml_config_valid(defaults));
  REQUIRE_FALSE(nd::ml_config_active(defaults, nd::MlTask::DialogueText));

  const nd::MlConfig normalized = nd::ml_config_normalized(defaults);
  REQUIRE_FALSE(normalized.enabled);
  REQUIRE(normalized.timeout_ms == nd::kMlDefaultTimeoutMs);
  REQUIRE(normalized.max_tokens == nd::kMlDefaultMaxTokens);
  REQUIRE_FALSE(nd::ml_config_valid(normalized));
}

TEST_CASE("ml_config: blank base_url turns ML off", "[ml]") {
  nd::MlConfig config = enabled_config();
  config.base_url = " \t\r\n ";

  const nd::MlConfig normalized = nd::ml_config_normalized(config);
  REQUIRE(normalized.base_url.empty());
  REQUIRE_FALSE(normalized.enabled);
  REQUIRE_FALSE(nd::ml_config_valid(normalized));
  REQUIRE_FALSE(nd::ml_config_active(normalized, nd::MlTask::DialogueText));
}

TEST_CASE("ml_config: blank model turns ML off", "[ml]") {
  nd::MlConfig config = enabled_config();
  config.model = "   ";

  const nd::MlConfig normalized = nd::ml_config_normalized(config);
  REQUIRE(normalized.model.empty());
  REQUIRE_FALSE(normalized.enabled);
  REQUIRE_FALSE(nd::ml_config_valid(normalized));
}

TEST_CASE("ml_config: base_url and model are trimmed", "[ml]") {
  nd::MlConfig config = enabled_config();
  config.base_url = "  http://127.0.0.1:9/v1\t";
  config.model = "\n test-model \r";

  const nd::MlConfig normalized = nd::ml_config_normalized(config);
  REQUIRE(normalized.base_url == "http://127.0.0.1:9/v1");
  REQUIRE(normalized.model == "test-model");
  REQUIRE(normalized.enabled);
  REQUIRE(nd::ml_config_valid(normalized));
}

TEST_CASE("ml_config: numeric fields are clamped into bounds", "[ml]") {
  nd::MlConfig low = enabled_config();
  low.timeout_ms = -5;
  low.max_tokens = 0;
  low.temperature = -3.0f;

  const nd::MlConfig low_normalized = nd::ml_config_normalized(low);
  REQUIRE(low_normalized.timeout_ms == nd::kMlDefaultTimeoutMs);
  REQUIRE(low_normalized.max_tokens == nd::kMlDefaultMaxTokens);
  REQUIRE(low_normalized.temperature == nd::kMlMinTemperature);
  REQUIRE(nd::ml_config_valid(low_normalized));

  nd::MlConfig high = enabled_config();
  high.timeout_ms = 9999999;
  high.max_tokens = 1000000;
  high.temperature = 9.0f;

  const nd::MlConfig high_normalized = nd::ml_config_normalized(high);
  REQUIRE(high_normalized.timeout_ms == nd::kMlMaxTimeoutMs);
  REQUIRE(high_normalized.max_tokens == nd::kMlMaxMaxTokens);
  REQUIRE(high_normalized.temperature == nd::kMlMaxTemperature);
  REQUIRE(nd::ml_config_valid(high_normalized));

  nd::MlConfig tiny = enabled_config();
  tiny.timeout_ms = 1;
  tiny.max_tokens = 1;
  const nd::MlConfig tiny_normalized = nd::ml_config_normalized(tiny);
  REQUIRE(tiny_normalized.timeout_ms == nd::kMlMinTimeoutMs);
  REQUIRE(tiny_normalized.max_tokens == nd::kMlMinMaxTokens);
}

TEST_CASE("ml_config: non-finite temperature becomes default", "[ml]") {
  nd::MlConfig config = enabled_config();
  config.temperature = std::numeric_limits<float>::quiet_NaN();

  const nd::MlConfig normalized = nd::ml_config_normalized(config);
  REQUIRE(normalized.temperature == nd::kMlDefaultTemperature);
  REQUIRE(nd::ml_config_valid(normalized));
}

TEST_CASE("ml_config: valid config is preserved and task-aware", "[ml]") {
  const nd::MlConfig config = enabled_config();
  const nd::MlConfig normalized = nd::ml_config_normalized(config);

  REQUIRE(normalized.enabled);
  REQUIRE(nd::ml_config_valid(normalized));
  REQUIRE(normalized.base_url == config.base_url);
  REQUIRE(normalized.model == config.model);
  REQUIRE(nd::ml_config_active(normalized, nd::MlTask::DialogueText));
  REQUIRE_FALSE(nd::ml_config_active(normalized, nd::MlTask::EventText));

  nd::MlConfig disabled = normalized;
  disabled.enabled = false;
  REQUIRE(nd::ml_config_valid(disabled)); // поля корректны — выключен не «битый»
  REQUIRE_FALSE(nd::ml_config_active(disabled, nd::MlTask::DialogueText));
}

TEST_CASE("ml_dialogue: broken config never enqueues", "[ml]") {
  CountingMlClient client;
  nd::DialogueService service(client);
  const nd::DialogueInput input = make_input();

  nd::MlConfig blank_url = enabled_config();
  blank_url.base_url = "   ";

  nd::MlConfig blank_model = enabled_config();
  blank_model.model = "\t";

  nd::MlConfig task_off = enabled_config();
  task_off.tasks.fill(false);

  const nd::MlConfig broken[] = {nd::MlConfig{}, blank_url, blank_model, task_off};
  for (const nd::MlConfig& config : broken) {
    service.configure(config);
    REQUIRE_FALSE(service.ml_active());

    const nd::DialogueLine line = service.speak(input);
    REQUIRE(line.source == nd::DialogueSource::Fallback);
    REQUIRE_FALSE(line.text.empty());
    REQUIRE(line.text == nd::dialogue_fallback(input, nd::DialogueLanguage::Ru).text);
    REQUIRE(service.pending_size() == std::size_t{0});
  }

  REQUIRE(client.enqueued() == std::size_t{0});
}

TEST_CASE("ml_dialogue: client error keeps the service in fallback", "[ml]") {
  CountingMlClient client;
  nd::DialogueService service(client);
  service.configure(enabled_config());
  REQUIRE(service.ml_active());

  const nd::DialogueInput input = make_input();
  const nd::DialogueLine immediate = service.speak(input);
  REQUIRE(immediate.source == nd::DialogueSource::Fallback);
  REQUIRE(client.enqueued() == std::size_t{1});
  REQUIRE(service.pending_size() == std::size_t{1});

  nd::MlResult failure;
  failure.ok = false;
  failure.error = "ml: request failed: connection refused";
  client.push_result(std::move(failure));

  nd::DialogueLine late;
  REQUIRE_FALSE(service.poll(7, late));
  REQUIRE(service.pending_size() == std::size_t{0});
  REQUIRE(service.cache_size() == std::size_t{0});

  const nd::DialogueLine again = service.speak(input);
  REQUIRE(again.source == nd::DialogueSource::Fallback);
  REQUIRE(again.text == immediate.text);
  REQUIRE(client.enqueued() == std::size_t{2});
}
