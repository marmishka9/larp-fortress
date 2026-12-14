// tests/sim/work/test_stuck.cpp — M46-WORK-01: repath/timeout и отмена.
//
// Зона: tests/sim/work/**. Покрытие:
//   * рабочий, отрезанный стеной от цели, за stuck-timeout отпускает работу:
//     назначение уходит в Blocked/Unreachable, работа остаётся на доске, но
//     не перераздаётся сама;
//   * retry() возвращает назначение в очередь, если путь открыли, и работа
//     действительно завершается;
//   * длинный, но открытый маршрут не считается «застреванием»;
//   * stuck_timeout == 0 выключает проверку (старое поведение);
//   * cancel() активной работы освобождает рабочего сразу и не оставляет
//     «висящего» маршрута.

#include <cstdint>

#include "work_system.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

using nd::EntityId;
using nd::JobId;
using nd::Vec3i;

Vec3i tile(int x, int y = 0, int z = 0) {
  return Vec3i{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
               static_cast<std::int16_t>(z)};
}

EntityId worker(std::uint32_t id) {
  return static_cast<EntityId>(id);
}

void make_world(nd::World& world, int x, int y, int z) {
  world.size = tile(x, y, z);
  world.at(tile(0, 0, 0)).type = nd::work::kTileTypeEmpty; // форсирует аллокацию
}

void make_wall(nd::World& world, Vec3i pos) {
  world.at(pos).type = nd::work::kTileTypeWall;
  world.at(pos).flags = nd::work::kTileFlagBlocking;
}

// Перегородка x = 3 на y = 0..2 полностью отрезает цель (5,1) от рабочего (1,1):
// step_towards упирается в стену и не может обойти её ни по одной оси.
void make_barrier(nd::World& world) {
  for (int y = 0; y <= 2; ++y) {
    make_wall(world, tile(3, y, 0));
  }
}

bool same_pos(Vec3i a, Vec3i b) {
  return nd::work::same_tile(a, b);
}

} // namespace

TEST_CASE("sim_work: unreachable job is released after the stuck timeout and retry restores it",
          "[sim_work]") {
  nd::World world;
  make_world(world, 8, 8, 4);
  const Vec3i target = tile(5, 1, 0);
  world.at(target).type = nd::work::kTileTypeFloor;
  make_barrier(world);

  nd::JobBoard board;
  nd::work::WorkSystem system(world, board);
  system.set_stuck_timeout(4);
  REQUIRE(system.stuck_timeout() == 4);
  REQUIRE(system.add_worker(worker(1), tile(1, 1, 0)));

  const JobId id = system.add_dig(target, 3, 8);
  REQUIRE(id != 0);

  for (int i = 0; i < 12; ++i) {
    system.tick();
    const nd::work::Designation* designation = system.designation(id);
    if (designation != nullptr && designation->state == nd::work::DesignationState::Blocked) {
      break;
    }
  }

  const nd::work::Designation* blocked = system.designation(id);
  REQUIRE(blocked != nullptr);
  REQUIRE(blocked->state == nd::work::DesignationState::Blocked);
  REQUIRE(blocked->blocked == nd::work::BlockReason::Unreachable);
  REQUIRE(blocked->assignee == nd::kNoEntity);
  // Рабочий освобождён и стоит там, где упёрся в стену.
  REQUIRE(system.worker(worker(1))->job == 0);
  REQUIRE(system.worker(worker(1))->pos.x == 2);
  // Работа остаётся на доске (assignee снят), чтобы retry() мог её вернуть.
  REQUIRE(board.get(id) != nullptr);
  REQUIRE(board.get(id)->assignee == nd::kNoEntity);

  // Без retry() недостижимое назначение не перераздаётся само.
  system.tick();
  REQUIRE(system.worker(worker(1))->job == 0);
  REQUIRE(system.designation(id)->state == nd::work::DesignationState::Blocked);
  REQUIRE(system.designation(id)->blocked == nd::work::BlockReason::Unreachable);

  // Открываем проход и возвращаем работу в очередь — она завершается.
  world.at(tile(3, 1, 0)).type = nd::work::kTileTypeFloor;
  world.at(tile(3, 1, 0)).flags = 0;
  REQUIRE(system.retry(id));
  REQUIRE(system.designation(id)->state == nd::work::DesignationState::Queued);
  REQUIRE(system.designation(id)->blocked == nd::work::BlockReason::None);

  for (int i = 0; i < 16 && board.get(id) != nullptr; ++i) {
    system.tick();
  }
  REQUIRE(board.get(id) == nullptr);
  REQUIRE(world.at(target).type == nd::work::kTileTypeEmpty);
  REQUIRE(system.completed_count() == 1);
}

TEST_CASE("sim_work: a moving worker is not timed out on a long open path", "[sim_work]") {
  nd::World world;
  make_world(world, 12, 4, 2);
  const Vec3i target = tile(9, 1, 0);
  world.at(target).type = nd::work::kTileTypeFloor;

  nd::JobBoard board;
  nd::work::WorkSystem system(world, board);
  system.set_stuck_timeout(2); // каждый тик рабочий делает шаг, счётчик сбрасывается
  REQUIRE(system.add_worker(worker(1), tile(1, 1, 0)));

  const JobId id = system.add_dig(target, 3, 1);
  REQUIRE(id != 0);

  for (int i = 0; i < 24 && board.get(id) != nullptr; ++i) {
    system.tick();
  }
  REQUIRE(board.get(id) == nullptr);
  REQUIRE(world.at(target).type == nd::work::kTileTypeEmpty);
  REQUIRE(system.completed_count() == 1);
}

TEST_CASE("sim_work: stuck timeout 0 keeps the old behaviour and holds the job", "[sim_work]") {
  nd::World world;
  make_world(world, 8, 8, 4);
  const Vec3i target = tile(5, 1, 0);
  world.at(target).type = nd::work::kTileTypeFloor;
  make_barrier(world);

  nd::JobBoard board;
  nd::work::WorkSystem system(world, board);
  system.set_stuck_timeout(0);
  REQUIRE(system.stuck_timeout() == 0);
  REQUIRE(system.add_worker(worker(1), tile(1, 1, 0)));

  const JobId id = system.add_dig(target, 3, 8);
  REQUIRE(id != 0);

  for (int i = 0; i < 20; ++i) {
    system.tick();
  }
  REQUIRE(system.designation(id) != nullptr);
  REQUIRE(system.designation(id)->state == nd::work::DesignationState::Active);
  REQUIRE(system.worker(worker(1))->job == id);
  REQUIRE(board.get(id) != nullptr);
}

TEST_CASE("sim_work: cancelling an active job frees the worker immediately", "[sim_work]") {
  nd::World world;
  make_world(world, 12, 4, 2);
  const Vec3i target = tile(9, 1, 0);
  world.at(target).type = nd::work::kTileTypeFloor;

  nd::JobBoard board;
  nd::work::WorkSystem system(world, board);
  system.set_stuck_timeout(0);
  REQUIRE(system.add_worker(worker(1), tile(1, 1, 0)));

  const JobId id = system.add_dig(target, 3, 8);
  REQUIRE(id != 0);

  system.tick(); // назначение
  system.tick(); // первый шаг
  REQUIRE(system.worker(worker(1))->job == id);
  const Vec3i before = system.worker(worker(1))->pos;

  REQUIRE(system.cancel(id));
  REQUIRE(system.worker(worker(1))->job == 0);
  REQUIRE(board.get(id) == nullptr);
  REQUIRE(system.designation(id) == nullptr);
  REQUIRE(system.job_count() == 0);

  // Работа снята — рабочий не продолжает старый маршрут.
  system.tick();
  REQUIRE(same_pos(system.worker(worker(1))->pos, before));
}
