#pragma once

// Заглушка модуля ml (T0.9): необязательный OpenAI-совместимый клиент.
//
// StubMlClient ничего не отправляет и всегда возвращает пустой poll(), чтобы
// детерминированный fallback вызывающего кода (docs/ML.md) работал без сети.
//
// Зона: src/ml/** (AGENTS.md §2).

#include "contracts/ml.hpp"

namespace nd {

// Регистрирует модуль в умбрелле (src/registry/register_all.cpp).
void register_ml();

// Заглушка MlClient: очередь пуста, poll() всегда возвращает false.
class StubMlClient final : public MlClient {
public:
  void configure(const MlConfig& cfg) override;
  void enqueue(MlRequest req) override;
  bool poll(MlResult& out) override;
  void cancel_stale(Tick current_tick) override;
};

} // namespace nd
