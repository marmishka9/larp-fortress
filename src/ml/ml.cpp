#include "ml.hpp"

namespace nd {

void register_ml() {
  // TODO(T0.9): клиент, кэш и fallback появятся в M7 (docs/ML.md).
}

void StubMlClient::configure(const MlConfig& cfg) {
  (void)cfg;
}

void StubMlClient::enqueue(MlRequest req) {
  (void)req;
}

bool StubMlClient::poll(MlResult& out) {
  (void)out;
  return false;
}

void StubMlClient::cancel_stale(Tick current_tick) {
  (void)current_tick;
}

} // namespace nd
