// tests/ml/client/test_offline_fallback.cpp — тесты задачи M41-ML-02.
//
// Зона: tests/ml/client/** (AGENTS.md §2). Сеть не используется: «недоступный»
// endpoint — это заведомо закрытый локальный порт, который мы получаем у
// httplib::Server и сразу закрываем.
//
// Покрытие:
//   * HttpMlClient на закрытом localhost-порту возвращает ошибку быстро и не
//     блокирует дольше таймаута;
//   * пустой/пробельный base_url => ошибка сразу, без соединения;
//   * DialogueService поверх такого клиента остаётся в Fallback и не отдаёт
//     Model/Cache.
//
// Сборка/запуск:
//   cmake --build build/tasks/M41-ML-02 --target ml_client ml_client_tests -j
//   ctest --test-dir build/tasks/M41-ML-02 -R ml_client --output-on-failure

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <thread>
#include <utility>

#include <httplib.h>

#include "dialogue_service.hpp"
#include "http_ml_client.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

using SteadyClock = std::chrono::steady_clock;

// Занимает любой свободный порт и сразу закрывает слушающий сокет: соединение
// на этот порт получает отказ (ECONNREFUSED) без участия внешней сети. Если
// bind почему-то не удался, берём порт 1 — он привилегированный и закрыт.
int closed_tcp_port() {
  httplib::Server probe;
  const int port = probe.bind_to_any_port("127.0.0.1");
  probe.stop();
  return port > 0 ? port : 1;
}

nd::MlConfig offline_config(const std::string& base_url) {
  nd::MlConfig config;
  config.enabled = true;
  config.base_url = base_url;
  config.model = "test-model";
  config.timeout_ms = 500;
  config.max_tokens = 64;
  config.temperature = 0.2f;
  config.tasks.fill(false);
  config.tasks[nd::ml_task_index(nd::MlTask::DialogueText)] = true;
  config.cache = false;
  return config;
}

nd::MlRequest make_request() {
  nd::MlRequest request;
  request.task = nd::MlTask::DialogueText;
  request.payload_json = R"({"schema":"dialogue_text/v1"})";
  request.created_tick = 1;
  return request;
}

// Неблокирующий poll вызывается в цикле, чтобы дождаться асинхронного
// результата, не блокируя IO-поток клиента.
bool wait_poll(nd::HttpMlClient& client, nd::MlResult& out, int timeout_ms) {
  const auto deadline = SteadyClock::now() + std::chrono::milliseconds(timeout_ms);
  while (SteadyClock::now() < deadline) {
    if (client.poll(out)) {
      return true;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  return client.poll(out);
}

std::int64_t elapsed_ms(SteadyClock::time_point begin) {
  return std::chrono::duration_cast<std::chrono::milliseconds>(SteadyClock::now() - begin).count();
}

} // namespace

TEST_CASE("ml_client: closed localhost port fails fast", "[ml]") {
  const std::string base_url = "http://127.0.0.1:" + std::to_string(closed_tcp_port());
  nd::HttpMlClient client(offline_config(base_url));

  const auto begin = SteadyClock::now();
  client.enqueue(make_request());

  nd::MlResult result;
  REQUIRE(wait_poll(client, result, 2000));
  REQUIRE_FALSE(result.ok);
  REQUIRE_FALSE(result.error.empty());
  REQUIRE(elapsed_ms(begin) < 1000);
}

TEST_CASE("ml_client: empty base_url fails fast without a connection", "[ml]") {
  nd::HttpMlClient client(offline_config(""));

  const auto begin = SteadyClock::now();
  client.enqueue(make_request());

  nd::MlResult result;
  REQUIRE(wait_poll(client, result, 1000));
  REQUIRE_FALSE(result.ok);
  REQUIRE_FALSE(result.error.empty());
  REQUIRE(elapsed_ms(begin) < 500);

  // Пробельный адрес нормализуется в пустой и тоже не доходит до сети.
  nd::HttpMlClient blank(offline_config("   \t\n"));
  const auto blank_begin = SteadyClock::now();
  blank.enqueue(make_request());
  nd::MlResult blank_result;
  REQUIRE(wait_poll(blank, blank_result, 1000));
  REQUIRE_FALSE(blank_result.ok);
  REQUIRE_FALSE(blank_result.error.empty());
  REQUIRE(elapsed_ms(blank_begin) < 500);
}

TEST_CASE("ml_dialogue: unreachable endpoint stays in fallback", "[ml]") {
  const std::string base_url = "http://127.0.0.1:" + std::to_string(closed_tcp_port());
  const nd::MlConfig config = offline_config(base_url);

  nd::HttpMlClient client(config);
  nd::DialogueService service(client);
  service.configure(config);
  REQUIRE(service.ml_active());

  nd::DialogueInput input;
  input.speaker_name = "Mira";
  input.role = "medic";
  input.mood.mood = 0;
  input.mood.stress = 0;
  input.event = "radio silence";
  input.created_tick = 7;

  const auto begin = SteadyClock::now();
  const nd::DialogueLine immediate = service.speak(input);
  REQUIRE(immediate.source == nd::DialogueSource::Fallback);
  REQUIRE_FALSE(immediate.text.empty());
  REQUIRE(service.pending_size() == std::size_t{1});

  // Клиент обязан вернуть ошибку, а не зависнуть: дренируем сервис до пустого
  // pending и проверяем, что это уложилось в таймаут клиента (500 мс).
  nd::DialogueLine late;
  while (service.pending_size() > 0 && elapsed_ms(begin) < 1500) {
    REQUIRE_FALSE(service.poll(7, late));
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }

  REQUIRE(service.pending_size() == std::size_t{0});
  REQUIRE(elapsed_ms(begin) < 1000);
  REQUIRE(service.cache_size() == std::size_t{0});

  const nd::DialogueLine again = service.speak(input);
  REQUIRE(again.source == nd::DialogueSource::Fallback);
  REQUIRE(again.text == immediate.text);
}
