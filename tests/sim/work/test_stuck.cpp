// tests/sim/work/test_stuck.cpp — M46-WORK-01: repath/timeout и отмена.
//
// Зона: tests/sim/work/**. Покрытие:
//   * рабочий, отрезанный стеной от цели, за stuck-timeout отпускает работу:
//     назначение уходит в Blocked/Unreachable, работа остаётся на доске, но
//     не перераздаётся сама;
//   * retry() возвращает назначение в очередь, если путь открыли, и работа
//     действительно завершается;
//   * Blocked/Unreachable сам возвращается в очередь по backoff-таймеру:
//     прокопанный соседним жителем проход подхватывается без ручного retry();
//   * retry() при Blocked/Materials не списывает уже зарезервированные
//     материалы второй раз;
//   * M47-WORK-FOLLOWUP: retry() возвращает false, если работу сняли с доски
//     в обход WorkSystem (board.cancel(id)), и точная граница backoff
//     Blocked/Unreachable (64 тика до возврата в очередь);
//   * длинный, но открытый маршрут не считается «застреванием»;
//   * stuck_timeout == 0 выключает проверку (старое поведение);
//   * cancel() активной работы освобождает рабочего сразу и не оставляет
//     «висящего» маршрута.

#include <cstdint>

#include "construction.hpp"
#include "stockpile.hpp"
#include "work_system.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

using nd::DefId;
using nd::EntityId;
using nd::JobId;
using nd::Vec3i;

nd::ItemStack item(DefId def, DefId material, std::uint8_t count) {
  nd::ItemStack stack;
  stack.def = def;
  stack.material = material;
  stack.count = count;
  return stack;
}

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

TEST_CASE("sim_work: unreachable dig resumes after blocker removed", "[sim_work]") {
  nd::World world;
  make_world(world, 8, 8, 4);
  const Vec3i target = tile(5, 1, 0);
  world.at(target).type = nd::work::kTileTypeFloor;
  make_barrier(world);

  nd::JobBoard board;
  nd::work::WorkSystem system(world, board);
  REQUIRE(system.add_worker(worker(1), tile(1, 1, 0)));

  const JobId id = system.add_dig(target, 3, 4);
  REQUIRE(id != 0);

  // 64 тика (дефолтный stuck-timeout): рабочий упирается в перегородку и
  // назначение уходит в Blocked/Unreachable.
  for (int i = 0; i < 100; ++i) {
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
  REQUIRE(system.worker(worker(1))->job == 0);

  // Соседний житель копает стену-перегородку (3,1) — проход открывается.
  REQUIRE(system.add_worker(worker(2), tile(2, 2, 0)));
  const JobId wall = system.add_dig(tile(3, 1, 0), 3, 1);
  REQUIRE(wall != 0);
  REQUIRE(system.assign(wall, worker(2)));
  system.tick(); // стена прокопана, проход открыт
  REQUIRE(board.get(wall) == nullptr);
  REQUIRE(world.at(tile(3, 1, 0)).type == nd::work::kTileTypeEmpty);

  // Ручного retry() нет: назначение само возвращается в очередь по backoff и
  // завершается, как только путь до цели стал проходим.
  for (int i = 0; i < 200 && board.get(id) != nullptr; ++i) {
    system.tick();
  }
  REQUIRE(board.get(id) == nullptr);
  REQUIRE(world.at(target).type == nd::work::kTileTypeEmpty);
  REQUIRE(system.completed_count() == 2);
}

TEST_CASE("sim_work: retry of a reserved build blocked by materials does not double charge",
          "[sim_work]") {
  nd::World world;
  make_world(world, 8, 8, 4);
  const Vec3i target = tile(3, 3, 0);

  nd::work::Stockpile store(tile(0, 0, 0));
  REQUIRE(store.add(item(7, 9, 5)));
  nd::work::ConstructionSystem construction(&store);

  nd::JobBoard board;
  nd::work::WorkSystem system(world, board);
  system.set_construction(&construction);
  REQUIRE(system.add_worker(worker(1), tile(2, 3, 0)));

  nd::work::BuildSpec spec;
  spec.tile_type = nd::work::kTileTypeWall;
  spec.material = 9;
  spec.item = 7;
  spec.item_count = 3;

  const JobId id = system.add_build(target, spec, 3, 1);
  REQUIRE(id != 0);
  REQUIRE(store.count_of(7) == 2); // материалы уже зарезервированы

  // Мир «сжался» под работой: place_tile вернёт false, назначение уйдёт в
  // Blocked/Materials с reserved == true и уже списанными материалами.
  world.size = tile(2, 2, 1);
  for (int i = 0; i < 8; ++i) {
    system.tick();
  }
  const nd::work::Designation* blocked = system.designation(id);
  REQUIRE(blocked != nullptr);
  REQUIRE(blocked->state == nd::work::DesignationState::Blocked);
  REQUIRE(blocked->blocked == nd::work::BlockReason::Materials);
  REQUIRE(blocked->reserved);
  REQUIRE(store.count_of(7) == 2);

  // Мир снова доступен, retry() возвращает работу и не списывает материалы
  // второй раз.
  world.size = tile(8, 8, 4);
  REQUIRE(system.retry(id));
  REQUIRE(store.count_of(7) == 2);
  REQUIRE(system.designation(id)->state == nd::work::DesignationState::Queued);

  for (int i = 0; i < 16 && board.get(id) != nullptr; ++i) {
    system.tick();
  }
  REQUIRE(board.get(id) == nullptr);
  REQUIRE(world.at(target).type == nd::work::kTileTypeWall);
  REQUIRE(store.count_of(7) == 2); // ровно одно списание за всю работу
  REQUIRE(system.completed_count() == 1);
}

TEST_CASE("sim_work: retry returns false when job removed from board", "[sim_work]") {
  nd::World world;
  make_world(world, 8, 8, 4);
  const Vec3i target = tile(5, 1, 0);
  world.at(target).type = nd::work::kTileTypeFloor;
  make_barrier(world);

  nd::JobBoard board;
  nd::work::WorkSystem system(world, board);
  system.set_stuck_timeout(4);
  REQUIRE(system.add_worker(worker(1), tile(1, 1, 0)));

  const JobId id = system.add_dig(target, 3, 8);
  REQUIRE(id != 0);

  for (int i = 0; i < 32; ++i) {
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

  // Работу снимают с доски в обход WorkSystem: retry() не должен вернуть
  // назначение в очередь, потому что JobBoard уже не знает этот JobId.
  board.cancel(id);
  REQUIRE(board.get(id) == nullptr);
  REQUIRE_FALSE(system.retry(id));
  const nd::work::Designation* after = system.designation(id);
  REQUIRE(after != nullptr);
  REQUIRE(after->state == nd::work::DesignationState::Blocked);
  REQUIRE(after->blocked == nd::work::BlockReason::Unreachable);

  // Следующий tick() подчищает осиротевшую запись (работа снята с доски).
  system.tick();
  REQUIRE(system.designation(id) == nullptr);
  REQUIRE(system.job_count() == 0);
  REQUIRE(system.completed_count() == 0);
}

TEST_CASE("sim_work: unreachable backoff returns to the queue after exactly 64 ticks",
          "[sim_work]") {
  nd::World world;
  make_world(world, 8, 8, 4);
  const Vec3i target = tile(5, 1, 0);
  world.at(target).type = nd::work::kTileTypeFloor;
  make_barrier(world);

  nd::JobBoard board;
  nd::work::WorkSystem system(world, board);
  system.set_stuck_timeout(4);
  REQUIRE(system.add_worker(worker(1), tile(1, 1, 0)));

  const JobId id = system.add_dig(target, 3, 8);
  REQUIRE(id != 0);

  for (int i = 0; i < 32; ++i) {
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
  REQUIRE(blocked->unblock_ticks == nd::work::kUnreachableRetryTicks);
  REQUIRE(nd::work::kUnreachableRetryTicks == 64);
  REQUIRE(system.worker(worker(1))->job == 0);

  // До 63-го тика включительно назначение остаётся Blocked/Unreachable,
  // таймер убывает на единицу за тик и не срабатывает раньше времени.
  for (std::uint32_t tick = 1; tick < nd::work::kUnreachableRetryTicks; ++tick) {
    system.tick();
    const nd::work::Designation* remained = system.designation(id);
    REQUIRE(remained != nullptr);
    REQUIRE(remained->state == nd::work::DesignationState::Blocked);
    REQUIRE(remained->blocked == nd::work::BlockReason::Unreachable);
    REQUIRE(remained->unblock_ticks == nd::work::kUnreachableRetryTicks - tick);
    REQUIRE(system.worker(worker(1))->job == 0);
  }

  // Ровно на 64-м тике backoff истекает: назначение возвращается в очередь и
  // сразу раздаётся свободному рабочему.
  system.tick();
  const nd::work::Designation* requeued = system.designation(id);
  REQUIRE(requeued != nullptr);
  REQUIRE(requeued->state == nd::work::DesignationState::Active);
  REQUIRE(requeued->blocked == nd::work::BlockReason::None);
  REQUIRE(requeued->unblock_ticks == 0);
  REQUIRE(requeued->assignee == worker(1));
  REQUIRE(system.worker(worker(1))->job == id);
}
