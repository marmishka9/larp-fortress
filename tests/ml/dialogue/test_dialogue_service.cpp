// tests/ml/dialogue/test_dialogue_service.cpp — тесты задачи M10-ML-04.
//
// Зона: tests/ml/dialogue/** (AGENTS.md §2). Сеть не используется: MlClient
// подменяется фейком ниже, cpp-httplib/simdjson в тест не подключаются.
//
// Покрытие:
//   * выключенный ML всегда даёт детерминированную реплику из банка и не
//     трогает клиент; тон соответствует настроению (Mood из sim.hpp);
//   * промпт включает имя/роль/тон/настроение/событие и не содержит секретов
//     (api_key/base_url/модель);
//   * низкая уверенность модели остаётся fallback, высокая — репликой модели;
//   * LRU-кэш ограничен и не зависит от порядка вставки;
//   * cancel_stale включает resync: старый ответ не привязывается к новому
//     запросу и не попадает в кэш;
//   * fallback детерминирован на RU и EN и объясним (тон в reason).
//
// Сборка/запуск:
//   cmake --build build/tasks/M10-ML-04 --target ml_dialogue ml_dialogue_tests -j
//   ctest --test-dir build/tasks/M10-ML-04 -R ml_dialogue --output-on-failure

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>
#include <string_view>
#include <utility>

#include "dialogue_service.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

// Окно устаревания фейка совпадает с дефолтом сервиса и HttpMlClient.
constexpr nd::Tick kFakeStaleWindow = 200;

// Фейковый MlClient: повторяет FIFO-семантику контракта и окно устаревания
// HttpMlClient (200 тиков). Ответ модели тест «доставляет» вручную через
// complete(), поэтому сеть не нужна.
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
    const auto stale = [this, current_tick](nd::Tick created) {
      if (current_tick <= created) {
        return false;
      }
      return (current_tick - created) > stale_window;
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

  // Доставляет ответ для самого старого запроса (FIFO). Нарушение протокола
  // (ответ без запроса) фиксируется, чтобы тест мог это заметить.
  void complete(const std::string& json, float confidence, bool ok = true) {
    if (requests_.empty()) {
      ++protocol_violations;
      return;
    }
    const nd::Tick tick = requests_.front().created_tick;
    requests_.pop_front();

    nd::MlResult result;
    result.ok = ok;
    result.json = json;
    result.confidence = confidence;
    results_.push_back(Done{tick, std::move(result)});
  }

  std::size_t request_count() const {
    return requests_.size();
  }

  const std::deque<nd::MlRequest>& requests() const {
    return requests_;
  }

  // Окно устаревания фейка можно менять, чтобы моделировать расхождение с
  // окном сервиса (защита resync после cancel_stale).
  nd::Tick stale_window = kFakeStaleWindow;
  int protocol_violations = 0;

private:
  struct Done {
    nd::Tick tick = 0;
    nd::MlResult result;
  };

  std::deque<nd::MlRequest> requests_;
  std::deque<Done> results_;
};

nd::MlConfig enabled_config() {
  nd::MlConfig config;
  config.enabled = true;
  config.base_url = "http://127.0.0.1:9"; // фейк не делает сетевых вызовов
  config.model = "test-model";
  config.api_key = "unit-test-api-key-not-real";
  config.tasks.fill(false);
  config.tasks[nd::ml_task_index(nd::MlTask::DialogueText)] = true;
  return config;
}

nd::DialogueInput make_input(std::string name, std::string role, int mood, int stress,
                             std::string event, nd::Tick tick) {
  nd::DialogueInput input;
  input.speaker_name = std::move(name);
  input.role = std::move(role);
  input.mood.mood = static_cast<std::int16_t>(mood);
  input.mood.stress = static_cast<std::int16_t>(stress);
  input.event = std::move(event);
  input.created_tick = tick;
  return input;
}

std::string model_json(std::string_view line, float confidence) {
  std::string json = "{\"line\":\"";
  json += line;
  json += "\",\"confidence\":";
  json += std::to_string(confidence);
  json += "}";
  return json;
}

} // namespace

TEST_CASE("ml_dialogue: disabled ML always falls back and matches mood", "[ml]") {
  FakeMlClient client;
  nd::DialogueService service(client);
  service.configure(nd::MlConfig{}); // enabled == false по умолчанию

  const nd::DialogueInput stressed = make_input("Mira", "medic", 0, 90, "crisis", 10);
  const nd::DialogueLine first = service.speak(stressed);
  const nd::DialogueLine second = service.speak(stressed);

  REQUIRE(first.source == nd::DialogueSource::Fallback);
  REQUIRE(first.tone == nd::DialogueTone::Stressed);
  REQUIRE(first.text == second.text); // детерминизм
  REQUIRE_FALSE(first.text.empty());
  REQUIRE(first.reason.find("stressed") != std::string::npos);

  REQUIRE(client.request_count() == std::size_t{0});
  REQUIRE(service.pending_size() == std::size_t{0});
  REQUIRE(client.protocol_violations == 0);
}

TEST_CASE("ml_dialogue: tone is derived from Mood", "[ml]") {
  nd::Mood cheerful;
  cheerful.mood = 60;
  cheerful.stress = 10;
  REQUIRE(nd::dialogue_tone(cheerful) == nd::DialogueTone::Cheerful);

  nd::Mood grim;
  grim.mood = -60;
  grim.stress = 10;
  REQUIRE(nd::dialogue_tone(grim) == nd::DialogueTone::Grim);

  nd::Mood stressed;
  stressed.mood = 50; // стресс важнее общего настроения
  stressed.stress = 90;
  REQUIRE(nd::dialogue_tone(stressed) == nd::DialogueTone::Stressed);

  nd::Mood neutral;
  REQUIRE(nd::dialogue_tone(neutral) == nd::DialogueTone::Neutral);
}

TEST_CASE("ml_dialogue: prompt carries identity and never secrets", "[ml]") {
  FakeMlClient client;
  nd::DialogueService service(client);
  service.configure(enabled_config());

  const nd::DialogueInput input = make_input("Mira", "medic", 10, 20, "found clean water", 100);
  const nd::DialogueLine line = service.speak(input);
  REQUIRE(line.source == nd::DialogueSource::Fallback);
  REQUIRE(client.request_count() == std::size_t{1});

  const std::string& payload = client.requests().front().payload_json;
  REQUIRE(payload.find("Mira") != std::string::npos);
  REQUIRE(payload.find("medic") != std::string::npos);
  REQUIRE(payload.find("found clean water") != std::string::npos);
  REQUIRE(payload.find("neutral") != std::string::npos);
  REQUIRE(payload.find("dialogue_text/v1") != std::string::npos);

  // Секреты и адреса не должны попасть в промпт.
  REQUIRE(payload.find("unit-test-api-key-not-real") == std::string::npos);
  REQUIRE(payload.find("127.0.0.1") == std::string::npos);
  REQUIRE(payload.find("test-model") == std::string::npos);

  REQUIRE(client.requests().front().task == nd::MlTask::DialogueText);
}

TEST_CASE("ml_dialogue: high confidence returns the model line", "[ml]") {
  FakeMlClient client;
  nd::DialogueService service(client);
  service.configure(enabled_config());

  const nd::DialogueInput input = make_input("Mira", "medic", 0, 0, "hello", 5);
  const nd::DialogueLine immediate = service.speak(input);
  REQUIRE(immediate.source == nd::DialogueSource::Fallback);
  REQUIRE(client.request_count() == std::size_t{1});

  client.complete(model_json("We will manage.", 0.9f), 0.9f);
  nd::DialogueLine out;
  REQUIRE(service.poll(5, out));
  REQUIRE(out.source == nd::DialogueSource::Model);
  REQUIRE(out.text == "We will manage.");
  REQUIRE(out.confidence > 0.85f);
  REQUIRE(out.tone == nd::DialogueTone::Neutral);
  REQUIRE(client.protocol_violations == 0);
}

TEST_CASE("ml_dialogue: low confidence keeps the fallback", "[ml]") {
  FakeMlClient client;
  nd::DialogueService service(client);
  service.configure(enabled_config());

  const nd::DialogueInput input = make_input("Mira", "medic", 0, 0, "hello", 5);
  const nd::DialogueLine fallback = service.speak(input);
  client.complete(model_json("Maybe later.", 0.2f), 0.2f);

  nd::DialogueLine out;
  REQUIRE_FALSE(service.poll(5, out));

  // Низкоуверенный ответ закэширован, но повторный speak остаётся fallback и
  // не порождает новый запрос.
  const nd::DialogueLine again = service.speak(input);
  REQUIRE(again.source == nd::DialogueSource::Fallback);
  REQUIRE(again.text == fallback.text);
  REQUIRE(client.request_count() == std::size_t{0});
}

TEST_CASE("ml_dialogue: LRU cache is bounded and order independent", "[ml]") {
  FakeMlClient client;
  nd::DialogueServiceConfig config;
  config.cache_limit = 2;
  nd::DialogueService service(client, config);
  service.configure(enabled_config());

  const auto populate = [&](const std::string& event) {
    const nd::DialogueInput input = make_input("Mira", "medic", 0, 0, event, 0);
    const nd::DialogueLine immediate = service.speak(input);
    REQUIRE(immediate.source == nd::DialogueSource::Fallback);
    client.complete(model_json("Line " + event, 0.9f), 0.9f);
    nd::DialogueLine out;
    REQUIRE(service.poll(0, out));
    REQUIRE(out.source == nd::DialogueSource::Model);
  };

  populate("a");
  populate("b");
  REQUIRE(service.cache_size() == std::size_t{2});
  REQUIRE(client.request_count() == std::size_t{0});

  // Повтор A — попадание без запроса, независимо от порядка вставки.
  const nd::DialogueLine hit_a = service.speak(make_input("Mira", "medic", 0, 0, "a", 0));
  REQUIRE(hit_a.source == nd::DialogueSource::Cache);
  REQUIRE(hit_a.text == "Line a");
  REQUIRE(client.request_count() == std::size_t{0});

  // Вставка C вытесняет именно LRU-запись B (A только что использовали).
  populate("c");
  REQUIRE(service.cache_size() == std::size_t{2});

  REQUIRE(service.speak(make_input("Mira", "medic", 0, 0, "a", 0)).source ==
          nd::DialogueSource::Cache);
  REQUIRE(service.speak(make_input("Mira", "medic", 0, 0, "c", 0)).source ==
          nd::DialogueSource::Cache);

  const nd::DialogueLine miss_b = service.speak(make_input("Mira", "medic", 0, 0, "b", 0));
  REQUIRE(miss_b.source == nd::DialogueSource::Fallback);
  REQUIRE(client.request_count() == std::size_t{1});
  REQUIRE(client.protocol_violations == 0);
}

TEST_CASE("ml_dialogue: cancel_stale drains and does not leak stale lines", "[ml]") {
  FakeMlClient client;
  // Клиент считает ответ актуальным -> без resync он «дожил» бы до нового
  // запроса того же события (ключ кэша не включает tick).
  client.stale_window = 100000;

  nd::DialogueService service(client);
  service.configure(enabled_config());

  const nd::DialogueInput old_input = make_input("Mira", "medic", 0, 0, "same event", 0);
  service.speak(old_input);
  client.complete(model_json("Stale line", 0.99f), 0.99f);

  service.cancel_stale(5000);
  REQUIRE(service.pending_size() == std::size_t{0});

  nd::DialogueLine stale_out;
  REQUIRE_FALSE(service.poll(5000, stale_out));
  REQUIRE(service.cache_size() == std::size_t{0});

  // Новый запрос того же события получает новый ответ; старый не всплыл.
  const nd::DialogueInput fresh_input = make_input("Mira", "medic", 0, 0, "same event", 5000);
  REQUIRE(service.speak(fresh_input).source == nd::DialogueSource::Fallback);
  client.complete(model_json("Fresh line", 0.95f), 0.95f);

  nd::DialogueLine fresh_out;
  REQUIRE(service.poll(5000, fresh_out));
  REQUIRE(fresh_out.text == "Fresh line");
  REQUIRE(fresh_out.source == nd::DialogueSource::Model);

  const nd::DialogueLine cached = service.speak(fresh_input);
  REQUIRE(cached.source == nd::DialogueSource::Cache);
  REQUIRE(cached.text == "Fresh line");
}

TEST_CASE("ml_dialogue: fallback is deterministic per language and tone", "[ml]") {
  const nd::DialogueInput input = make_input("Tomas", "miner", 0, 0, "shift end", 42);
  const nd::DialogueLine ru1 = nd::dialogue_fallback(input, nd::DialogueLanguage::Ru);
  const nd::DialogueLine ru2 = nd::dialogue_fallback(input, nd::DialogueLanguage::Ru);
  const nd::DialogueLine en1 = nd::dialogue_fallback(input, nd::DialogueLanguage::En);
  const nd::DialogueLine en2 = nd::dialogue_fallback(input, nd::DialogueLanguage::En);

  REQUIRE(ru1.text == ru2.text);
  REQUIRE(en1.text == en2.text);
  REQUIRE_FALSE(ru1.text.empty());
  REQUIRE_FALSE(en1.text.empty());
  REQUIRE(ru1.text != en1.text); // разные банки локализации
  REQUIRE(ru1.tone == nd::DialogueTone::Neutral);
  REQUIRE(ru1.reason.find("neutral") != std::string::npos);

  const nd::DialogueInput cheerful = make_input("Tomas", "miner", 80, 0, "good news", 42);
  const nd::DialogueInput grim = make_input("Tomas", "miner", -80, 0, "bad news", 42);
  const nd::DialogueLine cheerful_line = nd::dialogue_fallback(cheerful, nd::DialogueLanguage::Ru);
  const nd::DialogueLine grim_line = nd::dialogue_fallback(grim, nd::DialogueLanguage::Ru);
  REQUIRE(cheerful_line.tone == nd::DialogueTone::Cheerful);
  REQUIRE(grim_line.tone == nd::DialogueTone::Grim);
  REQUIRE(cheerful_line.reason.find("cheerful") != std::string::npos);
  REQUIRE(grim_line.reason.find("grim") != std::string::npos);
  REQUIRE(cheerful_line.text != grim_line.text);
}

TEST_CASE("ml_dialogue: disabled task never enqueues", "[ml]") {
  FakeMlClient client;
  nd::DialogueService service(client);
  nd::MlConfig config = enabled_config();
  config.tasks.fill(false); // задача DialogueText выключена
  service.configure(config);

  const nd::DialogueLine line = service.speak(make_input("Mira", "medic", 0, 0, "hello", 3));
  REQUIRE(line.source == nd::DialogueSource::Fallback);
  REQUIRE(service.ml_active() == false);
  REQUIRE(client.request_count() == std::size_t{0});
}
