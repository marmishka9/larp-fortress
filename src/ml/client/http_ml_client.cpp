#include "http_ml_client.hpp"

#include <algorithm>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <exception>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <utility>

#include <simdjson.h>

#include <httplib.h>

#include "ml_config.hpp"

namespace nd {

namespace {

// Окно устаревания результатов (docs/ML.md §5): результат с
// `current_tick - created_tick > kStaleWindowTicks` отбрасывается.
inline constexpr Tick kStaleWindowTicks = 200;

// Ограничение сессионного кэша, чтобы долгая игра не росла бесконечно.
inline constexpr std::size_t kCacheLimit = 64;

constexpr const char* kSystemPrompt =
    "You are a simulation assistant. Return JSON only, matching the schema.";

constexpr const char* kEmptyBaseUrlError = "ml: base_url is empty";
constexpr const char* kInvalidConfigError = "ml: invalid config";

MlResult error_result(std::string message) {
  MlResult result;
  result.ok = false;
  result.confidence = 0.0f;
  result.error = std::move(message);
  return result;
}

// Экранирует строку в JSON-литерал (включая управляющие символы).
void append_json_string(std::string& out, std::string_view value) {
  out.push_back('"');
  for (const char raw : value) {
    const auto symbol = static_cast<unsigned char>(raw);
    switch (raw) {
    case '"':
      out += "\\\"";
      break;
    case '\\':
      out += "\\\\";
      break;
    case '\b':
      out += "\\b";
      break;
    case '\f':
      out += "\\f";
      break;
    case '\n':
      out += "\\n";
      break;
    case '\r':
      out += "\\r";
      break;
    case '\t':
      out += "\\t";
      break;
    default:
      if (symbol < 0x20) {
        char escaped[7];
        std::snprintf(escaped, sizeof(escaped), "\\u%04x", symbol);
        out += escaped;
      } else {
        out.push_back(raw);
      }
      break;
    }
  }
  out.push_back('"');
}

std::string build_request_body(const MlConfig& cfg, const MlRequest& req) {
  std::string body;
  body.reserve(cfg.model.size() + req.payload_json.size() + 256);
  body += "{\"model\":";
  append_json_string(body, cfg.model);
  body += ",\"temperature\":";
  body += std::to_string(cfg.temperature);
  body += ",\"max_tokens\":";
  body += std::to_string(cfg.max_tokens);
  body += ",\"response_format\":{\"type\":\"json_object\"},\"messages\":[";
  body += "{\"role\":\"system\",\"content\":";
  append_json_string(body, kSystemPrompt);
  body += "},{\"role\":\"user\",\"content\":";
  // user content — payload_json как JSON-строка (требование OpenAI API).
  append_json_string(body, req.payload_json);
  body += "}]}";
  return body;
}

// Разделяет base_url на origin (для httplib::Client) и префикс пути.
// httplib::Client теряет путь из URL, поэтому "/v1" добавляем к endpoint сами.
bool split_base_url(std::string_view base_url, std::string& origin, std::string& endpoint) {
  while (!base_url.empty() && base_url.back() == '/') {
    base_url.remove_suffix(1);
  }
  if (base_url.empty()) {
    return false;
  }

  const auto scheme = base_url.find("://");
  const auto host_start = scheme == std::string_view::npos ? 0 : scheme + 3;
  const auto slash = base_url.find('/', host_start);
  if (slash == std::string_view::npos) {
    origin = std::string(base_url);
    endpoint = "/chat/completions";
    return true;
  }

  origin = std::string(base_url.substr(0, slash));
  std::string_view prefix = base_url.substr(slash);
  while (!prefix.empty() && prefix.back() == '/') {
    prefix.remove_suffix(1);
  }
  endpoint.reserve(prefix.size() + 17);
  endpoint.append(prefix);
  endpoint += "/chat/completions";
  return true;
}

// Разбирает JSON-текст модели и достаёт `confidence` (0..1, иначе 0.5).
bool parse_json_text(const std::string& text, std::string& json_out, float& confidence_out) {
  simdjson::dom::parser parser;
  simdjson::dom::element document;
  if (parser.parse(text).get(document) != simdjson::SUCCESS) {
    return false;
  }

  simdjson::dom::object object;
  if (document.get_object().get(object) != simdjson::SUCCESS) {
    return false;
  }

  float confidence = 0.5f;
  simdjson::dom::element confidence_element;
  if (object.at_key("confidence").get(confidence_element) == simdjson::SUCCESS) {
    double as_double = 0.0;
    std::int64_t as_int = 0;
    if (confidence_element.get_double().get(as_double) == simdjson::SUCCESS) {
      confidence = static_cast<float>(as_double);
    } else if (confidence_element.get_int64().get(as_int) == simdjson::SUCCESS) {
      confidence = static_cast<float>(as_int);
    }
    if (confidence < 0.0f) {
      confidence = 0.0f;
    }
    if (confidence > 1.0f) {
      confidence = 1.0f;
    }
  }

  json_out = text;
  confidence_out = confidence;
  return true;
}

// Проверяет, что content — валидный JSON-объект; при необходимости вырезает
// первый `{...}` (docs/ML.md §3: провайдер мог вернуть текст вокруг JSON).
bool parse_model_content(const std::string& content, std::string& json_out, float& confidence_out) {
  if (content.empty()) {
    return false;
  }
  if (parse_json_text(content, json_out, confidence_out)) {
    return true;
  }
  const auto begin = content.find('{');
  const auto end = content.rfind('}');
  if (begin == std::string::npos || end == std::string::npos || end <= begin) {
    return false;
  }
  return parse_json_text(content.substr(begin, end - begin + 1), json_out, confidence_out);
}

MlResult parse_response_body(const std::string& body) {
  simdjson::dom::parser parser;
  simdjson::dom::element document;
  const auto error = parser.parse(body).get(document);
  if (error != simdjson::SUCCESS) {
    return error_result(std::string("ml: invalid response JSON: ") +
                        simdjson::error_message(error));
  }

  simdjson::dom::object root;
  if (document.get_object().get(root) != simdjson::SUCCESS) {
    return error_result("ml: response root is not a JSON object");
  }

  simdjson::dom::element choices_element;
  if (root.at_key("choices").get(choices_element) != simdjson::SUCCESS) {
    return error_result("ml: response has no choices");
  }
  simdjson::dom::array choices;
  if (choices_element.get_array().get(choices) != simdjson::SUCCESS) {
    return error_result("ml: response choices is not an array");
  }

  std::string_view content;
  bool found = false;
  for (const simdjson::dom::element choice : choices) {
    simdjson::dom::object choice_object;
    if (choice.get_object().get(choice_object) != simdjson::SUCCESS) {
      continue;
    }
    simdjson::dom::element message_element;
    if (choice_object.at_key("message").get(message_element) != simdjson::SUCCESS) {
      continue;
    }
    simdjson::dom::object message_object;
    if (message_element.get_object().get(message_object) != simdjson::SUCCESS) {
      continue;
    }
    simdjson::dom::element content_element;
    if (message_object.at_key("content").get(content_element) != simdjson::SUCCESS) {
      continue;
    }
    if (content_element.get_string().get(content) != simdjson::SUCCESS) {
      continue;
    }
    found = true;
    break;
  }

  if (!found) {
    return error_result("ml: response has no choices[0].message.content");
  }

  MlResult result;
  if (!parse_model_content(std::string(content), result.json, result.confidence)) {
    return error_result("ml: model content is not valid JSON");
  }
  result.ok = true;
  return result;
}

MlResult perform_request(const MlConfig& cfg, const MlRequest& req) {
  // Защита от «битого» конфига: не создаём соединение и не пытаемся резолвить
  // адрес, если конфиг не прошёл валидацию (src/ml/ml_config.hpp).
  if (!ml_config_valid(cfg)) {
    return error_result(kInvalidConfigError);
  }

  std::string origin;
  std::string endpoint;
  if (!split_base_url(cfg.base_url, origin, endpoint)) {
    return error_result(kEmptyBaseUrlError);
  }

  const std::string body = build_request_body(cfg, req);
  httplib::Headers headers;
  if (!cfg.api_key.empty()) {
    headers.emplace("Authorization", "Bearer " + cfg.api_key);
  }

  try {
    httplib::Client client(origin);
    if (!client.is_valid()) {
      return error_result("ml: invalid base_url");
    }

    const std::int32_t timeout_ms = cfg.timeout_ms > 0 ? cfg.timeout_ms : 4000;
    const time_t timeout_seconds = static_cast<time_t>(timeout_ms / 1000);
    const time_t timeout_micros = static_cast<time_t>((timeout_ms % 1000) * 1000);
    client.set_connection_timeout(timeout_seconds, timeout_micros);
    client.set_read_timeout(timeout_seconds, timeout_micros);
    client.set_write_timeout(timeout_seconds, timeout_micros);

    const auto response = client.Post(endpoint, headers, body, "application/json");
    if (!response) {
      return error_result(std::string("ml: request failed: ") +
                          httplib::to_string(response.error()));
    }
    if (response->status < 200 || response->status >= 300) {
      return error_result("ml: HTTP status " + std::to_string(response->status));
    }
    return parse_response_body(response->body);
  } catch (const std::exception& exception) {
    return error_result(std::string("ml: ") + exception.what());
  }
}

std::string cache_key(MlTask task, const std::string& model, const std::string& payload) {
  std::string key;
  key.push_back(static_cast<char>('0' + static_cast<int>(ml_task_index(task))));
  key.push_back('\x1f');
  key += model;
  key.push_back('\x1f');
  key += payload;
  return key;
}

} // namespace

struct HttpMlClient::Impl {
  explicit Impl(const MlConfig& initial) : cfg(ml_config_normalized(initial)) {
    worker = std::thread([this] { run(); });
  }

  ~Impl() {
    shutdown();
  }

  Impl(const Impl&) = delete;
  Impl& operator=(const Impl&) = delete;

  struct Pending {
    MlRequest request;
  };

  struct Done {
    Tick created_tick = 0;
    MlResult result;
  };

  void shutdown() {
    {
      std::lock_guard<std::mutex> lock(mutex);
      if (stopping) {
        return;
      }
      stopping = true;
      requests.clear();
    }
    wake.notify_all();
    if (worker.joinable()) {
      worker.join();
    }
  }

  void configure(const MlConfig& next) {
    std::lock_guard<std::mutex> lock(mutex);
    // Нормализация до сохранения: «битый» адрес/модель переводят ML в off, и
    // очередь не должна пережить такое переключение.
    cfg = ml_config_normalized(next);
    if (!cfg.enabled) {
      // Выключение не должно оставлять сетевые запросы в очереди.
      requests.clear();
      if (in_flight) {
        in_flight_cancelled = true;
      }
    }
    wake.notify_all();
  }

  void enqueue(MlRequest request) {
    std::lock_guard<std::mutex> lock(mutex);
    if (stopping) {
      return;
    }
    if (!cfg.enabled) {
      push_error(request.created_tick, "ml: disabled");
      return;
    }
    if (!cfg.tasks[ml_task_index(request.task)]) {
      push_error(request.created_tick, "ml: task disabled");
      return;
    }
    if (!ml_config_valid(cfg)) {
      // Сюда попадает только конфиг, который не прошёл нормализацию (например,
      // подменённый в тесте): сеть не трогаем, ошибка отдаётся сразу.
      push_error(request.created_tick, kInvalidConfigError);
      return;
    }
    if (cfg.cache) {
      const auto cached = cache.find(cache_key(request.task, cfg.model, request.payload_json));
      if (cached != cache.end()) {
        results.push_back(Done{request.created_tick, cached->second});
        return;
      }
    }
    requests.push_back(Pending{std::move(request)});
    wake.notify_one();
  }

  bool poll(MlResult& out) {
    std::lock_guard<std::mutex> lock(mutex);
    if (results.empty()) {
      return false;
    }
    out = std::move(results.front().result);
    results.pop_front();
    return true;
  }

  void cancel_stale(Tick current_tick) {
    std::lock_guard<std::mutex> lock(mutex);
    const Tick stale_before =
        current_tick > kStaleWindowTicks ? current_tick - kStaleWindowTicks : 0;

    results.erase(std::remove_if(results.begin(), results.end(),
                                 [stale_before](const Done& done) {
                                   return done.created_tick < stale_before;
                                 }),
                  results.end());

    requests.erase(std::remove_if(requests.begin(), requests.end(),
                                  [stale_before](const Pending& pending) {
                                    return pending.request.created_tick < stale_before;
                                  }),
                   requests.end());

    if (in_flight && in_flight_tick < stale_before) {
      in_flight_cancelled = true;
    }
  }

  bool indicator_visible() {
    std::lock_guard<std::mutex> lock(mutex);
    return cfg.show_indicator && (in_flight || !requests.empty());
  }

  void push_error(Tick created_tick, const char* message) {
    results.push_back(Done{created_tick, error_result(message)});
  }

  void remember(const MlRequest& request, const MlConfig& snapshot, const MlResult& result) {
    if (!snapshot.cache || !result.ok) {
      return;
    }
    const std::string key = cache_key(request.task, snapshot.model, request.payload_json);
    if (cache.find(key) != cache.end()) {
      return;
    }
    if (cache_order.size() >= kCacheLimit) {
      cache.erase(cache_order.front());
      cache_order.pop_front();
    }
    cache.emplace(key, result);
    cache_order.push_back(key);
  }

  void run() {
    for (;;) {
      Pending pending;
      MlConfig snapshot;
      {
        std::unique_lock<std::mutex> lock(mutex);
        wake.wait(lock, [this] { return stopping || !requests.empty(); });
        if (stopping) {
          return;
        }
        pending = std::move(requests.front());
        requests.pop_front();
        snapshot = cfg;
        in_flight = true;
        in_flight_tick = pending.request.created_tick;
        in_flight_cancelled = false;
      }

      MlResult result;
      if (!snapshot.enabled) {
        result = error_result("ml: disabled");
      } else if (!snapshot.tasks[ml_task_index(pending.request.task)]) {
        result = error_result("ml: task disabled");
      } else {
        result = perform_request(snapshot, pending.request);
      }

      {
        std::lock_guard<std::mutex> lock(mutex);
        in_flight = false;
        const bool cancelled = in_flight_cancelled;
        if (!cancelled && !stopping) {
          remember(pending.request, snapshot, result);
          results.push_back(Done{pending.request.created_tick, std::move(result)});
        }
      }
    }
  }

  MlConfig cfg;
  mutable std::mutex mutex;
  std::condition_variable wake;
  std::deque<Pending> requests;
  std::deque<Done> results;
  std::unordered_map<std::string, MlResult> cache;
  std::deque<std::string> cache_order;
  std::thread worker;

  bool stopping = false;
  bool in_flight = false;
  bool in_flight_cancelled = false;
  Tick in_flight_tick = 0;
};

HttpMlClient::HttpMlClient() : impl_(std::make_unique<Impl>(MlConfig{})) {}

HttpMlClient::HttpMlClient(const MlConfig& cfg) : impl_(std::make_unique<Impl>(cfg)) {}

HttpMlClient::~HttpMlClient() = default;

void HttpMlClient::configure(const MlConfig& cfg) {
  impl_->configure(cfg);
}

void HttpMlClient::enqueue(MlRequest req) {
  impl_->enqueue(std::move(req));
}

bool HttpMlClient::poll(MlResult& out) {
  return impl_->poll(out);
}

void HttpMlClient::cancel_stale(Tick current_tick) {
  impl_->cancel_stale(current_tick);
}

bool HttpMlClient::indicator_visible() {
  return impl_->indicator_visible();
}

} // namespace nd
