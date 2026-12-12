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

} // namespace nd
