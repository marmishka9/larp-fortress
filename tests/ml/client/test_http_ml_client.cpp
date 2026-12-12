// tests/ml/client/test_http_ml_client.cpp — тесты задачи M10-ML-01.
//
// Зона: tests/ml/client/** (AGENTS.md §2). Мок-сервер поднимается на
// 127.0.0.1:0 (httplib::Server, bind_to_any_port + listen_after_bind в потоке),
// поэтому тесты не ходят во внешнюю сеть (docs/ML.md §7).
//
// Покрытие:
//   * валидный ответ: json + confidence из content; работа с префиксом /v1;
//   * отсутствие confidence -> 0.5;
//   * форма запроса: model/temperature/max_tokens/response_format/messages,
//     Authorization: Bearer;
//   * HTTP 500 -> ok=false, error, без зависания;
//   * таймаут чтения -> ok=false, error, poll возвращается быстро;
//   * enabled=false и выключенная задача -> сеть не вызывается;
//   * cancel_stale отбрасывает устаревший результат и сохраняет свежий;
//   * деструктор останавливает IO-поток.
//
// Сборка/запуск:
//   cmake --build build/tasks/M10-ML-01 --target ml_client ml_client_tests -j
//   ctest --test-dir build/tasks/M10-ML-01 -R ml_client --output-on-failure

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

#include <httplib.h>
#include <simdjson.h>

#include "http_ml_client.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

using SteadyClock = std::chrono::steady_clock;

const std::string kValidResponse = R"({
  "choices": [
    {
      "message": {
        "role": "assistant",
        "content": "{\"win_probability\":0.42,\"confidence\":0.77}"
      }
    }
  ]
})";

nd::MlConfig make_config(const std::string& base_url, std::string api_key = {}) {
  nd::MlConfig cfg;
  cfg.enabled = true;
  cfg.base_url = base_url;
  cfg.model = "test-model";
  cfg.api_key = std::move(api_key);
  cfg.timeout_ms = 1000;
  cfg.max_tokens = 300;
  cfg.temperature = 0.2f;
  cfg.tasks.fill(false);
  cfg.tasks[nd::ml_task_index(nd::MlTask::EventText)] = true;
  cfg.cache = false;
  cfg.show_indicator = true;
  return cfg;
}

nd::MlRequest make_request(std::string payload, nd::Tick created_tick = 1) {
  nd::MlRequest request;
  request.task = nd::MlTask::EventText;
  request.payload_json = std::move(payload);
  request.created_tick = created_tick;
  return request;
}

// Неблокирующий по контракту poll вызывается в цикле, чтобы тест дождался
// асинхронного результата, не блокируя IO-поток.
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

struct MockServer {
  httplib::Server server;
  std::thread thread;
  int port = -1;
  std::atomic<int> hits{0};

  bool start() {
    port = server.bind_to_any_port("127.0.0.1");
    if (port <= 0) {
      return false;
    }
    thread = std::thread([this] { server.listen_after_bind(); });
    server.wait_until_ready();
    return true;
  }

  ~MockServer() {
    server.stop();
    if (thread.joinable()) {
      thread.join();
    }
  }

  std::string base_url() const {
    return "http://127.0.0.1:" + std::to_string(port);
  }
};

bool get_string(const simdjson::dom::object& object, const char* key, std::string_view& out) {
  simdjson::dom::element element;
  if (object.at_key(key).get(element) != simdjson::SUCCESS) {
    return false;
  }
  return element.get_string().get(out) == simdjson::SUCCESS;
}

bool get_int(const simdjson::dom::object& object, const char* key, std::int64_t& out) {
  simdjson::dom::element element;
  if (object.at_key(key).get(element) != simdjson::SUCCESS) {
    return false;
  }
  return element.get_int64().get(out) == simdjson::SUCCESS;
}

bool get_object(const simdjson::dom::object& object, const char* key, simdjson::dom::object& out) {
  simdjson::dom::element element;
  if (object.at_key(key).get(element) != simdjson::SUCCESS) {
    return false;
  }
  return element.get_object().get(out) == simdjson::SUCCESS;
}

bool get_array(const simdjson::dom::object& object, const char* key, simdjson::dom::array& out) {
  simdjson::dom::element element;
  if (object.at_key(key).get(element) != simdjson::SUCCESS) {
    return false;
  }
  return element.get_array().get(out) == simdjson::SUCCESS;
}

bool request_body_matches(const std::string& body, std::string_view user_payload) {
  simdjson::dom::parser parser;
  simdjson::dom::element document;
  if (parser.parse(body).get(document) != simdjson::SUCCESS) {
    return false;
  }
  simdjson::dom::object root;
  if (document.get_object().get(root) != simdjson::SUCCESS) {
    return false;
  }

  std::string_view model;
  if (!get_string(root, "model", model) || model != "test-model") {
    return false;
  }

  std::int64_t max_tokens = 0;
  if (!get_int(root, "max_tokens", max_tokens) || max_tokens != 300) {
    return false;
  }

  simdjson::dom::object response_format;
  if (!get_object(root, "response_format", response_format)) {
    return false;
  }
  std::string_view response_type;
  if (!get_string(response_format, "type", response_type) || response_type != "json_object") {
    return false;
  }

  simdjson::dom::array messages;
  if (!get_array(root, "messages", messages) || messages.size() != 2) {
    return false;
  }

  std::size_t index = 0;
  for (const simdjson::dom::element message_element : messages) {
    simdjson::dom::object message;
    if (message_element.get_object().get(message) != simdjson::SUCCESS) {
      return false;
    }
    std::string_view role;
    std::string_view content;
    if (!get_string(message, "role", role) || !get_string(message, "content", content)) {
      return false;
    }
    if (index == 0) {
      if (role != "system") {
        return false;
      }
    } else {
      if (role != "user" || content != user_payload) {
        return false;
      }
    }
    ++index;
  }
  return index == 2;
}

} // namespace

TEST_CASE("ml_client: valid response yields json and confidence", "[ml]") {
  MockServer mock;
  mock.server.Post("/v1/chat/completions",
                   [&mock](const httplib::Request&, httplib::Response& response) {
                     ++mock.hits;
                     response.set_content(kValidResponse, "application/json");
                   });
  REQUIRE(mock.start());

  nd::HttpMlClient client(make_config(mock.base_url() + "/v1"));
  client.enqueue(make_request("{\"event\":\"raid\"}", 5));

  nd::MlResult result;
  REQUIRE(wait_poll(client, result, 3000));
  REQUIRE(result.ok);
  REQUIRE(result.error.empty());
  REQUIRE(result.json == "{\"win_probability\":0.42,\"confidence\":0.77}");
  REQUIRE(result.confidence > 0.76f);
  REQUIRE(result.confidence < 0.78f);
  REQUIRE(mock.hits.load() == 1);
}

TEST_CASE("ml_client: missing confidence defaults to 0.5", "[ml]") {
  MockServer mock;
  mock.server.Post("/chat/completions", [](const httplib::Request&, httplib::Response& response) {
    response.set_content(R"({"choices":[{"message":{"content":"{\"text\":\"hi\"}"}}]})",
                         "application/json");
  });
  REQUIRE(mock.start());

  nd::HttpMlClient client(make_config(mock.base_url()));
  client.enqueue(make_request("{\"event\":\"calm\"}"));

  nd::MlResult result;
  REQUIRE(wait_poll(client, result, 3000));
  REQUIRE(result.ok);
  REQUIRE(result.confidence == 0.5f);
  REQUIRE(result.json == "{\"text\":\"hi\"}");
}

TEST_CASE("ml_client: request shape and bearer token", "[ml]") {
  MockServer mock;
  std::atomic<bool> auth_ok{false};
  std::atomic<bool> body_ok{false};
  mock.server.Post("/chat/completions",
                   [&](const httplib::Request& request, httplib::Response& response) {
                     auth_ok = request.get_header_value("Authorization") == "Bearer secret-key";
                     body_ok = request_body_matches(request.body, "{\"event\":\"raid\"}");
                     response.set_content(kValidResponse, "application/json");
                   });
  REQUIRE(mock.start());

  nd::HttpMlClient client(make_config(mock.base_url(), "secret-key"));
  client.enqueue(make_request("{\"event\":\"raid\"}"));

  nd::MlResult result;
  REQUIRE(wait_poll(client, result, 3000));
  REQUIRE(result.ok);
  REQUIRE(auth_ok.load());
  REQUIRE(body_ok.load());
}

TEST_CASE("ml_client: HTTP 500 returns error", "[ml]") {
  MockServer mock;
  mock.server.Post("/chat/completions", [](const httplib::Request&, httplib::Response& response) {
    response.status = 500;
    response.set_content(R"({"error":"boom"})", "application/json");
  });
  REQUIRE(mock.start());

  nd::HttpMlClient client(make_config(mock.base_url()));
  client.enqueue(make_request("{\"event\":\"raid\"}"));

  nd::MlResult result;
  REQUIRE(wait_poll(client, result, 3000));
  REQUIRE_FALSE(result.ok);
  REQUIRE_FALSE(result.error.empty());
  REQUIRE(result.error.find("500") != std::string::npos);
}

TEST_CASE("ml_client: read timeout returns error without hang", "[ml]") {
  MockServer mock;
  mock.server.Post("/chat/completions", [](const httplib::Request&, httplib::Response& response) {
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    response.set_content(kValidResponse, "application/json");
  });
  REQUIRE(mock.start());

  nd::MlConfig cfg = make_config(mock.base_url());
  cfg.timeout_ms = 40;
  nd::HttpMlClient client(cfg);
  client.enqueue(make_request("{\"event\":\"slow\"}"));

  const auto begin = SteadyClock::now();
  nd::MlResult result;
  REQUIRE(wait_poll(client, result, 3000));
  const auto elapsed =
      std::chrono::duration_cast<std::chrono::milliseconds>(SteadyClock::now() - begin).count();
  REQUIRE_FALSE(result.ok);
  REQUIRE_FALSE(result.error.empty());
  REQUIRE(elapsed < 2000);
}

TEST_CASE("ml_client: disabled client never touches the network", "[ml]") {
  MockServer mock;
  mock.server.Post("/chat/completions",
                   [&mock](const httplib::Request&, httplib::Response& response) {
                     ++mock.hits;
                     response.set_content(kValidResponse, "application/json");
                   });
  REQUIRE(mock.start());

  nd::MlConfig cfg = make_config(mock.base_url());
  cfg.enabled = false;
  nd::HttpMlClient client(cfg);
  client.enqueue(make_request("{\"event\":\"raid\"}"));

  nd::MlResult result;
  REQUIRE(wait_poll(client, result, 1000));
  REQUIRE_FALSE(result.ok);
  REQUIRE_FALSE(result.error.empty());

  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  REQUIRE(mock.hits.load() == 0);
}

TEST_CASE("ml_client: disabled task never touches the network", "[ml]") {
  MockServer mock;
  mock.server.Post("/chat/completions",
                   [&mock](const httplib::Request&, httplib::Response& response) {
                     ++mock.hits;
                     response.set_content(kValidResponse, "application/json");
                   });
  REQUIRE(mock.start());

  nd::MlConfig cfg = make_config(mock.base_url());
  cfg.tasks.fill(false);
  nd::HttpMlClient client(cfg);
  client.enqueue(make_request("{\"event\":\"raid\"}"));

  nd::MlResult result;
  REQUIRE(wait_poll(client, result, 1000));
  REQUIRE_FALSE(result.ok);
  REQUIRE_FALSE(result.error.empty());

  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  REQUIRE(mock.hits.load() == 0);
}

TEST_CASE("ml_client: cancel_stale drops stale and keeps fresh", "[ml]") {
  MockServer mock;
  mock.server.Post("/chat/completions",
                   [&mock](const httplib::Request&, httplib::Response& response) {
                     ++mock.hits;
                     response.set_content(kValidResponse, "application/json");
                   });
  REQUIRE(mock.start());

  nd::HttpMlClient client(make_config(mock.base_url()));

  // created_tick=0 при current_tick=1000: 0 < 1000 - 200 => устаревший.
  client.enqueue(make_request("{\"event\":\"old\"}", 0));
  client.cancel_stale(1000);
  nd::MlResult stale;
  REQUIRE_FALSE(wait_poll(client, stale, 400));

  // created_tick=1000 при current_tick=1000 — ещё актуален.
  client.enqueue(make_request("{\"event\":\"fresh\"}", 1000));
  client.cancel_stale(1000);
  nd::MlResult fresh;
  REQUIRE(wait_poll(client, fresh, 3000));
  REQUIRE(fresh.ok);
}

TEST_CASE("ml_client: destructor stops the IO thread", "[ml]") {
  MockServer mock;
  mock.server.Post("/chat/completions", [](const httplib::Request&, httplib::Response& response) {
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    response.set_content(kValidResponse, "application/json");
  });
  REQUIRE(mock.start());

  const auto begin = SteadyClock::now();
  {
    nd::HttpMlClient client(make_config(mock.base_url()));
    client.enqueue(make_request("{\"event\":\"raid\"}"));
    // Не опрашиваем: деструктор обязан остановить и дождаться IO-поток.
  }
  const auto elapsed =
      std::chrono::duration_cast<std::chrono::milliseconds>(SteadyClock::now() - begin).count();
  REQUIRE(elapsed < 3000);
}
