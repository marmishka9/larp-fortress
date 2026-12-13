#include "power_system.hpp"

#include <algorithm>

namespace nd {
namespace {

std::uint8_t clamp_priority(std::uint8_t priority) {
  if (priority < 1) {
    return 1;
  }
  if (priority > 5) {
    return 5;
  }
  return priority;
}

} // namespace

PowerSystem::PowerSystem(entt::registry& registry) : registry_(&registry), impl_(registry) {}

void PowerSystem::remove_binding(EntityId e) {
  const auto it = std::remove_if(bindings_.begin(), bindings_.end(),
                                 [e](const Binding& binding) { return binding.entity == e; });
  if (it == bindings_.end()) {
    return;
  }
  bindings_.erase(it, bindings_.end());
  impl_.remove_consumer(e);
}

void PowerSystem::add_machine(EntityId machine, Vec3i pos, std::uint8_t priority) {
  if (machine == kNoEntity) {
    return;
  }
  remove_binding(machine);
  Binding binding;
  binding.entity = machine;
  binding.pos = pos;
  binding.priority = clamp_priority(priority);
  binding.machine = true;
  bindings_.push_back(binding);
  impl_.add_consumer(machine, pos, 0.0f, binding.priority);
}

void PowerSystem::remove_machine(EntityId machine) {
  remove_binding(machine);
}

void PowerSystem::add_inserter(EntityId inserter, Vec3i pos, std::uint8_t priority) {
  if (inserter == kNoEntity) {
    return;
  }
  remove_binding(inserter);
  Binding binding;
  binding.entity = inserter;
  binding.pos = pos;
  binding.priority = clamp_priority(priority);
  binding.machine = false;
  bindings_.push_back(binding);
  impl_.add_consumer(inserter, pos, kInserterPowerW, binding.priority);
}

void PowerSystem::remove_inserter(EntityId inserter) {
  remove_binding(inserter);
}

void PowerSystem::set_time_of_day(float hours) noexcept {
  impl_.set_time_of_day(hours);
}

void PowerSystem::set_generator_profile(EntityId generator, GeneratorProfile profile) {
  impl_.set_generator_profile(generator, profile);
}

void PowerSystem::refresh_demand() {
  for (const Binding& binding : bindings_) {
    float demand_w = 0.0f;
    if (binding.machine) {
      if (const Machine* machine = registry_->try_get<Machine>(binding.entity);
          machine != nullptr) {
        demand_w = std::max(0.0f, machine->power_draw_w);
      }
    } else {
      demand_w = kInserterPowerW;
    }
    impl_.set_consumer_demand(binding.entity, demand_w);
  }
}

void PowerSystem::apply_machine_states() {
  for (Binding& binding : bindings_) {
    if (!binding.machine) {
      continue;
    }
    Machine* machine = registry_->try_get<Machine>(binding.entity);
    if (machine == nullptr) {
      continue;
    }
    const PowerConsumerInfo* info = impl_.consumer(binding.entity);
    const bool powered = info == nullptr || info->powered;
    if (!powered) {
      if (machine->state != 2) {
        machine->state = 2;
      }
      binding.blocked_by_power = true;
    } else if (binding.blocked_by_power) {
      if (machine->state == 2) {
        machine->state = 0;
      }
      binding.blocked_by_power = false;
    }
  }
}

void PowerSystem::rebuild_report() {
  PowerSystemReport report;
  report.networks = impl_.network_count();
  report.nodes = static_cast<std::uint32_t>(impl_.node_count());
  report.consumers = static_cast<std::uint32_t>(impl_.consumer_count());
  for (const PowerNetworkStat& stat : impl_.network_stats()) {
    report.generation_w += stat.generation_w;
    report.demand_w += stat.demand_w;
    report.served_w += stat.served_w;
    report.brownouts += stat.brownout_consumers;
    report.charge_w += stat.charge_w;
    report.discharge_w += stat.discharge_w;
    report.battery_charge_j += stat.battery_charge_j;
    report.battery_capacity_j += stat.battery_capacity_j;
  }
  report.unserved_w = std::max(0.0f, report.demand_w - report.served_w);
  report_ = report;
}

void PowerSystem::step() {
  refresh_demand();
  impl_.update(kPowerTickSeconds);
  apply_machine_states();
  rebuild_report();
}

bool PowerSystem::tick(float dt_seconds) {
  if (!(dt_seconds > 0.0f)) {
    return false;
  }
  accumulator_ += dt_seconds;
  bool ran = false;
  while (accumulator_ + 1e-6f >= kPowerTickSeconds) {
    accumulator_ -= kPowerTickSeconds;
    step();
    ran = true;
  }
  return ran;
}

} // namespace nd
