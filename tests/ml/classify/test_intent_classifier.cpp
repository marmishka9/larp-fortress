// tests/ml/classify/test_intent_classifier.cpp — тесты задачи M10-ML-02.
//
// Зона: tests/ml/classify/** (AGENTS.md §2). Сеть не используется: MlClient
// подменяется фейком ниже, cpp-httplib/simdjson в тест не подключаются.
//
// Покрытие:
//   * выключенный ML всегда даёт детерминированный fallback и не трогает клиент;
//   * локальный ML работает без API-ключа;
//   * низкая уверенность модели остаётся fallback, высокая — результатом модели;
//   * LRU-кэш ограничен, вытесняет давно неиспользованную запись и не зависит от
//     порядка вставки;
//   * не больше одного запроса в полёте и дедуп одинакового текста;
//   * cancel_stale включает resync: старый ответ не отравляет кэш нового запроса;
//   * cache=false не кэширует;
//   * stale_window_ticks == 0 трактует «tick < current» как устаревший;
//   * fallback детерминирован и объясним (keyword-правила).
//
// Сборка/запуск:
//   cmake --build build/tasks/M10-ML-02 --target ml_classify ml_classify_tests -j
//   ctest --test-dir build/tasks/M10-ML-02 -R ml_classify --output-on-failure

#include <algorithm>
#include <cstddef>
#include <deque>
#include <string>
#include <utility>

#include "intent_classifier.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

// Окно устаревания фейка совпадает с дефолтом классификатора и HttpMlClient.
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

  // Окно устаревания фейка можно менять, чтобы моделировать расхождение с
  // окном классификатора (защита resync после cancel_stale).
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

TEST_CASE("ml_classify: disabled ML always falls back", "[ml]") {
  FakeMlClient client;
  nd::IntentClassifier classifier(client);
  classifier.configure(nd::MlConfig{}); // enabled == false по умолчанию

  const nd::IntentClassification result = classifier.classify({"dig a tunnel", 10});
  REQUIRE(result.source == nd::ClassificationSource::Fallback);
  REQUIRE(result.intent == nd::Intent::Dig);
  REQUIRE(result.confidence > 0.0f);
  REQUIRE_FALSE(result.reason.empty());

  REQUIRE(client.request_count() == std::size_t{0});
  REQUIRE(classifier.pending_size() == std::size_t{0});
}

TEST_CASE("ml_classify: local ML works without API key", "[ml]") {
  FakeMlClient client;
  nd::IntentClassifier classifier(client);
  nd::MlConfig config = enabled_config();
  config.api_key.clear(); // ключ не требуется для локальной модели
  classifier.configure(config);

  const nd::IntentClassification immediate = classifier.classify({"haul ore", 100});
  REQUIRE(immediate.source == nd::ClassificationSource::Fallback);
  REQUIRE(client.request_count() == std::size_t{1});

  client.complete(model_json(nd::Intent::Haul, 0.9f), 0.9f);
  nd::IntentClassification out;
  REQUIRE(classifier.poll(100, out));
  REQUIRE(out.intent == nd::Intent::Haul);
  REQUIRE(out.source == nd::ClassificationSource::Model);
  REQUIRE(out.confidence > 0.85f);
  REQUIRE(client.protocol_violations == 0);
}

TEST_CASE("ml_classify: low confidence keeps fallback", "[ml]") {
  FakeMlClient client;
  nd::IntentClassifier classifier(client);
  classifier.configure(enabled_config());

  classifier.classify({"attack now", 5});
  client.complete(model_json(nd::Intent::Attack, 0.2f), 0.2f);

  nd::IntentClassification out;
  REQUIRE_FALSE(classifier.poll(5, out));

  // Низкоуверенный ответ закэширован, но второй classify остаётся fallback и
  // не порождает новый запрос.
  const nd::IntentClassification again = classifier.classify({"attack now", 5});
  REQUIRE(again.source == nd::ClassificationSource::Fallback);
  REQUIRE(again.intent == nd::Intent::Attack);
  REQUIRE(client.request_count() == std::size_t{0});
}

TEST_CASE("ml_classify: high confidence returns model result", "[ml]") {
  FakeMlClient client;
  nd::IntentClassifier classifier(client);
  classifier.configure(enabled_config());

  const nd::IntentClassification immediate = classifier.classify({"attack now", 5});
  REQUIRE(immediate.source == nd::ClassificationSource::Fallback);

  client.complete(model_json(nd::Intent::Attack, 0.85f), 0.85f);
  nd::IntentClassification out;
  REQUIRE(classifier.poll(5, out));
  REQUIRE(out.intent == nd::Intent::Attack);
  REQUIRE(out.source == nd::ClassificationSource::Model);
  REQUIRE(out.confidence > 0.8f);
}

TEST_CASE("ml_classify: LRU cache is bounded and order independent", "[ml]") {
  FakeMlClient client;
  nd::IntentClassifierConfig config;
  config.cache_limit = 2;
  config.cache_bucket_ticks = 0; // ключ = задача/модель/промпт
  nd::IntentClassifier classifier(client, config);
  classifier.configure(enabled_config());

  const auto populate = [&](const std::string& text, nd::Intent intent) {
    const nd::IntentClassification immediate = classifier.classify({text, 0});
    REQUIRE(immediate.source == nd::ClassificationSource::Fallback);
    client.complete(model_json(intent, 0.9f), 0.9f);
    nd::IntentClassification out;
    REQUIRE(classifier.poll(0, out));
    REQUIRE(out.source == nd::ClassificationSource::Model);
  };

  populate("dig tunnel", nd::Intent::Dig);   // A
  populate("build wall", nd::Intent::Build); // B
  REQUIRE(classifier.cache_size() == std::size_t{2});
  REQUIRE(client.request_count() == std::size_t{0});

  // Повторный A — попадание, независимо от порядка вставки, и без запроса.
  const nd::IntentClassification hit_a = classifier.classify({"dig tunnel", 0});
  REQUIRE(hit_a.source == nd::ClassificationSource::Cache);
  REQUIRE(hit_a.intent == nd::Intent::Dig);
  REQUIRE(client.request_count() == std::size_t{0});

  // Вставка C вытесняет именно LRU-запись B (A только что использовали).
  populate("trade goods", nd::Intent::Trade); // C
  REQUIRE(classifier.cache_size() == std::size_t{2});

  const nd::IntentClassification hit_a2 = classifier.classify({"dig tunnel", 0});
  REQUIRE(hit_a2.source == nd::ClassificationSource::Cache);
  const nd::IntentClassification hit_c = classifier.classify({"trade goods", 0});
  REQUIRE(hit_c.source == nd::ClassificationSource::Cache);

  const nd::IntentClassification miss_b = classifier.classify({"build wall", 0});
  REQUIRE(miss_b.source == nd::ClassificationSource::Fallback);
  REQUIRE(client.request_count() == std::size_t{1});
  REQUIRE(client.protocol_violations == 0);
}

TEST_CASE("ml_classify: cancel_stale drains and resyncs", "[ml]") {
  FakeMlClient client;
  nd::IntentClassifier classifier(client);
  classifier.configure(enabled_config());

  classifier.classify({"old event", 10});
  client.complete(model_json(nd::Intent::Idle, 0.9f), 0.9f);
  classifier.cancel_stale(1000);
  REQUIRE(classifier.pending_size() == std::size_t{0});

  // Resync выбрасывает старый ответ и только затем возвращает false.
  nd::IntentClassification out;
  REQUIRE_FALSE(classifier.poll(1000, out));

  // После resync новые запросы снова работают и атрибутируются корректно.
  const nd::IntentClassification immediate = classifier.classify({"fresh event", 1000});
  REQUIRE(immediate.source == nd::ClassificationSource::Fallback);
  REQUIRE(client.request_count() == std::size_t{1});

  client.complete(model_json(nd::Intent::Trade, 0.9f), 0.9f);
  REQUIRE(classifier.poll(1000, out));
  REQUIRE(out.intent == nd::Intent::Trade);
  REQUIRE(out.source == nd::ClassificationSource::Model);
}

TEST_CASE("ml_classify: only one request in flight", "[ml]") {
  FakeMlClient client;
  nd::IntentClassifier classifier(client);
  classifier.configure(enabled_config());

  const nd::IntentClassification first = classifier.classify({"dig", 1});
  REQUIRE(first.source == nd::ClassificationSource::Fallback);
  REQUIRE(client.request_count() == std::size_t{1});

  // Второй classify, пока первый в полёте, не делает enqueue.
  const nd::IntentClassification second = classifier.classify({"build", 1});
  REQUIRE(second.source == nd::ClassificationSource::Fallback);
  REQUIRE(client.request_count() == std::size_t{1});
  REQUIRE(classifier.pending_size() == std::size_t{1});
}

TEST_CASE("ml_classify: identical text does not duplicate the request", "[ml]") {
  FakeMlClient client;
  nd::IntentClassifier classifier(client);
  classifier.configure(enabled_config());

  classifier.classify({"dig", 1});
  classifier.classify({"dig", 1});
  classifier.classify({"dig", 1});

  REQUIRE(client.request_count() == std::size_t{1});
  REQUIRE(classifier.pending_size() == std::size_t{1});
  REQUIRE(client.protocol_violations == 0);
}

TEST_CASE("ml_classify: resync prevents stale answer from poisoning new cache", "[ml]") {
  FakeMlClient client;
  // Клиент считает ответ актуальным -> без resync он «дожил» бы до нового
  // запроса того же текста (ключ кэша совпадает: bucket по умолчанию 0).
  client.stale_window = 100000;

  nd::IntentClassifier classifier(client);
  classifier.configure(enabled_config());

  // Старый ответ уже готов, но классификатор его ещё не забрал.
  classifier.classify({"do the thing", 0});
  client.complete(model_json(nd::Intent::Dig, 0.99f), 0.99f);

  classifier.cancel_stale(5000);
  REQUIRE(classifier.pending_size() == std::size_t{0});

  nd::IntentClassification stale_out;
  REQUIRE_FALSE(classifier.poll(5000, stale_out));
  REQUIRE(classifier.cache_size() == std::size_t{0});

  // Новый запрос того же текста получает новый ответ; старый Dig не всплыл.
  classifier.classify({"do the thing", 5000});
  client.complete(model_json(nd::Intent::Trade, 0.95f), 0.95f);
  nd::IntentClassification fresh_out;
  REQUIRE(classifier.poll(5000, fresh_out));
  REQUIRE(fresh_out.intent == nd::Intent::Trade);

  const nd::IntentClassification cached = classifier.classify({"do the thing", 5000});
  REQUIRE(cached.source == nd::ClassificationSource::Cache);
  REQUIRE(cached.intent == nd::Intent::Trade);
}

TEST_CASE("ml_classify: MlConfig.cache=false does not cache", "[ml]") {
  FakeMlClient client;
  nd::IntentClassifier classifier(client);
  nd::MlConfig config = enabled_config();
  config.cache = false;
  classifier.configure(config);

  classifier.classify({"dig", 1});
  client.complete(model_json(nd::Intent::Dig, 0.9f), 0.9f);
  nd::IntentClassification out;
  REQUIRE(classifier.poll(1, out));
  REQUIRE(out.source == nd::ClassificationSource::Model);
  REQUIRE(classifier.cache_size() == std::size_t{0});

  // Тот же текст снова идёт в сеть: кэш не пополнялся.
  const nd::IntentClassification again = classifier.classify({"dig", 1});
  REQUIRE(again.source == nd::ClassificationSource::Fallback);
  REQUIRE(classifier.cache_size() == std::size_t{0});
  REQUIRE(client.request_count() == std::size_t{1});
}

TEST_CASE("ml_classify: stale_window_ticks=0 drops older-than-current", "[ml]") {
  {
    // Тот же tick -> ответ свежий.
    FakeMlClient client;
    nd::IntentClassifierConfig config;
    config.stale_window_ticks = 0;
    nd::IntentClassifier classifier(client, config);
    classifier.configure(enabled_config());

    classifier.classify({"dig", 5});
    client.complete(model_json(nd::Intent::Dig, 0.9f), 0.9f);
    nd::IntentClassification out;
    REQUIRE(classifier.poll(5, out));
    REQUIRE(out.source == nd::ClassificationSource::Model);
  }
  {
    // created_tick=5 < current_tick=6 -> строго устаревший.
    FakeMlClient client;
    nd::IntentClassifierConfig config;
    config.stale_window_ticks = 0;
    nd::IntentClassifier classifier(client, config);
    classifier.configure(enabled_config());

    classifier.classify({"dig", 5});
    client.complete(model_json(nd::Intent::Dig, 0.9f), 0.9f);
    nd::IntentClassification out;
    REQUIRE_FALSE(classifier.poll(6, out));
  }
}

TEST_CASE("ml_classify: fallback is deterministic and explainable", "[ml]") {
  const nd::IntentClassification first = nd::classify_fallback("dig a deep tunnel");
  const nd::IntentClassification second = nd::classify_fallback("dig a deep tunnel");
  REQUIRE(first.intent == nd::Intent::Dig);
  REQUIRE(first.source == nd::ClassificationSource::Fallback);
  REQUIRE(first.intent == second.intent);
  REQUIRE(first.confidence == second.confidence);
  REQUIRE(first.reason == second.reason);
  REQUIRE_FALSE(first.reason.empty());
  REQUIRE(first.reason.find("dig") != std::string::npos);

  const nd::IntentClassification attack = nd::classify_fallback("attack the raiders");
  REQUIRE(attack.intent == nd::Intent::Attack);
  REQUIRE_FALSE(attack.reason.empty());

  const nd::IntentClassification idle = nd::classify_fallback("unrelated words");
  REQUIRE(idle.intent == nd::Intent::Idle);
  REQUIRE(idle.confidence == 0.0f);
  REQUIRE(idle.reason.find("idle") != std::string::npos);
}
