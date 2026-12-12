#pragma once

// ---------------------------------------------------------------------------
// src/ml/client/http_ml_client.hpp — необязательный OpenAI-совместимый клиент.
//
// Реализация nd::MlClient (include/contracts/ml.hpp, docs/ML.md): запросы
// уходят в `/chat/completions` из отдельного IO-потока, `poll()` никогда не
// блокирует тик, а вызывающий код всегда имеет детерминированный fallback.
//
// Зона: src/ml/client/** (AGENTS.md §2). Публичный API — только контракт
// include/contracts/ml.hpp; этот заголовок — приватный интерфейс зоны для
// тестов и интеграции.
// ---------------------------------------------------------------------------

#include <memory>

#include "contracts/ml.hpp"

namespace nd {

// Асинхронный HTTP-клиент OpenAI-совместимого API.
//
// Владение: конструктор поднимает IO-поток, деструктор останавливает и
// джойнит его. Все публичные методы вызываются из потока симуляции/UI и
// кратко берут внутренний mutex; сеть выполняется только в IO-потоке.
class HttpMlClient final : public MlClient {
public:
  HttpMlClient();
  explicit HttpMlClient(const MlConfig& cfg);
  ~HttpMlClient() override;

  HttpMlClient(const HttpMlClient&) = delete;
  HttpMlClient& operator=(const HttpMlClient&) = delete;
  HttpMlClient(HttpMlClient&&) = delete;
  HttpMlClient& operator=(HttpMlClient&&) = delete;

  void configure(const MlConfig& cfg) override;
  void enqueue(MlRequest req) override;
  bool poll(MlResult& out) override;
  void cancel_stale(Tick current_tick) override;

  // true, когда есть запрос в полёте или в очереди и `show_indicator`
  // включён. Используется UI-индикатором (docs/ML.md §2); контракт этого
  // состояния не несёт, поэтому метод есть только у конкретной реализации.
  bool indicator_visible();

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace nd
