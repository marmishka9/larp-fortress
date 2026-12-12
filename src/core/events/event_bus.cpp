#include "contracts/core.hpp"

namespace nd {

// T0.9 stub, переписан под контракт v0.1 (per-thread arena + barrier dispatch).
// Реальная арена появится в M1-EVENTS-01.
struct EventBus::Impl {};

EventBus::~EventBus() {
  delete impl;
}

EventBus::EventBus(EventBus&& other) noexcept : impl(other.impl) {
  other.impl = nullptr;
}

EventBus& EventBus::operator=(EventBus&& other) noexcept {
  if (this != &other) {
    delete impl;
    impl = other.impl;
    other.impl = nullptr;
  }
  return *this;
}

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

void EventBus::dispatch() {}

} // namespace nd
