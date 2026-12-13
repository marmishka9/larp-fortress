#pragma once

// ---------------------------------------------------------------------------
// src/industry/power/power_system.hpp — система энергосети (M6-POWER-01).
//
// Зона: src/industry/power/** (AGENTS.md §2).
//
// PowerSystem владеет состоянием PowerGrid::Impl, ведёт потребителей (станки и
// вставки), вызывает пересчёт 4 Гц и собирает отчёт по сети. Контракт
// include/contracts/industry.hpp не меняется: наружу отдаётся заимствованный
// handle PowerGrid.
//
// Потребление:
//   * станок — значение Machine::power_draw_w из компонента сущности,
//     перечитывается на каждом шаге (рецепт может смениться);
//   * вставка — kInserterPowerW (SPEC §10.3: вставки требуют энергию, но
//     конкретное число не фиксировано; упрощённая модель).
//
// Отключение по дефициту: если станок не получил полную мощность, ему
// выставляется Machine::state = 2 (blocked). Когда питание возвращается,
// состояние снимается только если его выставила эта система (чужую причину
// blocked не затираем).
// ---------------------------------------------------------------------------

#include <cstdint>
#include <vector>

#include "contracts/industry.hpp"
#include "power_grid.hpp"

namespace nd {

// Вставка: 20 Вт в упрощённой модели (SPEC §10.3 требует энергию, но не
// задаёт ватты; значение вынесено в константу, чтобы его менял баланс).
inline constexpr float kInserterPowerW = 20.0f;

// Сводный отчёт по всем сетям после последнего шага 4 Гц.
struct PowerSystemReport {
  std::uint32_t networks = 0;
  std::uint32_t nodes = 0;
  std::uint32_t consumers = 0;
  std::uint32_t brownouts = 0;
  float generation_w = 0.0f;
  float demand_w = 0.0f;
  float served_w = 0.0f;
  float unserved_w = 0.0f;
  float charge_w = 0.0f;
  float discharge_w = 0.0f;
  float battery_charge_j = 0.0f;
  float battery_capacity_j = 0.0f;
};

class PowerSystem {
public:
  explicit PowerSystem(entt::registry& registry);

  // Заимствованный handle для контрактного API.
  PowerGrid grid() noexcept {
    return PowerGrid(&impl_);
  }
  const PowerGrid::Impl& impl() const noexcept {
    return impl_;
  }
  PowerGrid::Impl& impl() noexcept {
    return impl_;
  }

  void add_machine(EntityId machine, Vec3i pos, std::uint8_t priority = 3);
  void remove_machine(EntityId machine);
  void add_inserter(EntityId inserter, Vec3i pos, std::uint8_t priority = 4);
  void remove_inserter(EntityId inserter);

  // Суточный профиль генерации (M6-POWER-02), контракт не меняется.
  // set_time_of_day — часы [0,24); влияет только на Solar/Wind-генераторы.
  // set_generator_profile — пометить генератор; по умолчанию Constant, поэтому
  // старые сценарии (M6-POWER-01) ведут себя как раньше.
  void set_time_of_day(float hours) noexcept;
  float time_of_day() const noexcept {
    return impl_.time_of_day();
  }
  void set_generator_profile(EntityId generator, GeneratorProfile profile);

  // Накопительный тик: выполняет 4 Гц шаги, пока не исчерпан dt. Возвращает
  // true, если хотя бы один шаг выполнен.
  bool tick(float dt_seconds);
  // Один шаг 4 Гц немедленно (нормально вызывается планировщиком Hz4).
  void step();

  const PowerSystemReport& report() const noexcept {
    return report_;
  }

private:
  struct Binding {
    EntityId entity = kNoEntity;
    Vec3i pos{};
    std::uint8_t priority = 3;
    bool machine = false;
    bool blocked_by_power = false;
  };

  void remove_binding(EntityId e);
  void refresh_demand();
  void apply_machine_states();
  void rebuild_report();

  entt::registry* registry_ = nullptr;
  PowerGrid::Impl impl_;
  std::vector<Binding> bindings_;
  float accumulator_ = 0.0f;
  PowerSystemReport report_{};
};

} // namespace nd
