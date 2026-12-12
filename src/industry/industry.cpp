#include "industry.hpp"

namespace nd {

void register_industry() {
  // TODO(T0.9): станки, рецепты, ленты, вставки, энергия, трубы и логика
  // появятся в M3.
}

// --- BeltSegment -----------------------------------------------------------

void BeltSegment::update(float dt_seconds) {
  (void)dt_seconds;
}

// --- Machine ---------------------------------------------------------------

std::vector<HaulRequest> Machine::pending_inputs() const {
  return {};
}

bool Machine::consume(const ItemStack& stack) {
  (void)stack;
  return false;
}

// --- SignalNetwork ---------------------------------------------------------

SignalId SignalNetwork::intern(std::string_view name) {
  (void)name;
  return 0;
}

void SignalNetwork::set_signal(SignalId id, std::int32_t value) {
  (void)id;
  (void)value;
}

std::int32_t SignalNetwork::get_signal(SignalId id) const {
  (void)id;
  return 0;
}

void SignalNetwork::update(float dt_seconds) {
  (void)dt_seconds;
}

} // namespace nd
