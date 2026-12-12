#include "contracts/core.hpp"

namespace nd {

// --- EventBus --------------------------------------------------------------
// TODO(events): тиковая арена событий и подписки появятся в M1.

void EventBus::publish(EventId id, const void* payload, std::size_t size) {
  (void)id;
  (void)payload;
  (void)size;
}

void EventBus::subscribe(EventId id, void* owner, Handler fn) {
  (void)id;
  (void)owner;
  (void)fn;
}

void EventBus::unsubscribe(EventId id, void* owner) {
  (void)id;
  (void)owner;
}

} // namespace nd
