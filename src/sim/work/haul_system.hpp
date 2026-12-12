#pragma once

// ---------------------------------------------------------------------------
// src/sim/work/haul_system.hpp — переноска предметов (M4-WORK-01).
//
// Зона: src/sim/work/**. Контракты: include/contracts/sim.hpp,
// include/contracts/industry.hpp (Machine/HaulRequest).
//
// HaulSystem превращает «доставь N предмета со склада на склад/станок» в Job
// вида Haul и обслуживает его рабочими:
//   * рабочий сначала идёт к источнику ровно по тайлам;
//   * берёт ОДИН предмет (запас/ход = 1), затем идёт к цели;
//   * кладёт предмет в склад (Stockpile::add) или в Machine::input;
//   * предмет списывается из источника в момент взятия и добавляется в цель в
//     момент доставки, поэтому дублирования нет: суммарное количество
//     сохраняется.
//
// Заявки станка приходят из industry через Machine::pending_inputs()
// (contracts/industry.hpp). sim не создаёт заявки сам — только работы.
//
// Владение: HaulSystem заимствует World, JobBoard, Stockpile и Machine;
// владелец обязан пережить систему. Записи HaulJob — внутри Impl.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>

#include "contracts/core.hpp"
#include "contracts/data.hpp"
#include "contracts/industry.hpp"
#include "contracts/sim.hpp"
#include "contracts/world.hpp"
#include "work_types.hpp"

namespace nd {
namespace work {

class Stockpile;

struct HaulJob {
  enum class Phase : std::uint8_t {
    ToSource = 0,
    ToDest = 1,
    Done = 2,
    Cancelled = 3,
  };

  JobId job = 0;
  EntityId assignee = kNoEntity;
  Stockpile* source = nullptr;     // borrowed
  Stockpile* dest_store = nullptr; // borrowed; взаимоисключим с dest_machine
  Machine* dest_machine = nullptr; // borrowed
  Vec3i from{};
  Vec3i to{};
  DefId item = 0;
  std::uint16_t requested = 0;
  std::uint16_t delivered = 0;
  ItemStack carried{};
  Phase phase = Phase::ToSource;
};

class HaulSystem {
public:
  HaulSystem(World& world, JobBoard& board);
  ~HaulSystem();

  HaulSystem(const HaulSystem&) = delete;
  HaulSystem& operator=(const HaulSystem&) = delete;
  HaulSystem(HaulSystem&& other) noexcept;
  HaulSystem& operator=(HaulSystem&& other) noexcept;

  // Склад -> склад. 0 — запрос не создан (count == 0, нет предмета в
  // источнике, item == 0, нет рабочих мест/доски).
  JobId queue(Stockpile& source, Stockpile& dest, DefId item, std::uint16_t count,
              std::uint8_t priority = 3);

  // Склад -> станок. `target` — тайл станка (куда идёт рабочий).
  JobId queue_to_machine(Stockpile& source, Machine& machine, Vec3i target, DefId item,
                         std::uint16_t count, std::uint8_t priority = 3);

  // Разворачивает Machine::pending_inputs() в Haul-работы. Возвращает число
  // созданных работ. `source` — склад, откуда брать предметы.
  std::size_t queue_machine_demands(const Machine& machine, Stockpile& source,
                                    std::uint8_t priority = 3);

  bool cancel(JobId id);
  const HaulJob* job(JobId id) const;
  std::size_t job_count() const noexcept;

  bool add_worker(EntityId id, Vec3i pos);
  bool remove_worker(EntityId id);
  const WorkerState* worker(EntityId id) const;
  std::size_t worker_count() const noexcept;

  void tick();
  std::size_t completed_count() const noexcept;

private:
  struct Impl;
  Impl* impl_ = nullptr;
};

} // namespace work
} // namespace nd
