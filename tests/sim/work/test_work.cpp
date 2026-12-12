// tests/sim/work/test_work.cpp — тесты работ/назначений/стройки (M4-WORK-01).
//
// Зона: tests/sim/work/**. Покрытие:
//   * dig: тайл пустеет, работа завершается, повторная команда — no-op;
//   * dig двигает рабочего по тайлам (без телепортации) и начинает работу
//     только вплотную к цели;
//   * build: стена появляется при наличии материалов, материалы списываются;
//   * build без материалов — Blocked, тайл не меняется; материалы появились —
//     работа разблокируется и завершается;
//   * cancel возвращает зарезервированные материалы;
//   * remove (снос) очищает тайл и возвращает материалы в склад.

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

nd::ItemStack item(DefId def, DefId material, std::uint8_t count) {
  nd::ItemStack stack;
  stack.def = def;
  stack.material = material;
  stack.count = count;
  return stack;
}

void run_ticks(nd::work::WorkSystem& system, nd::JobBoard& board, JobId id, int ticks) {
  for (int i = 0; i < ticks && board.get(id) != nullptr; ++i) {
    system.tick();
  }
}

} // namespace

TEST_CASE("sim_work: dig empties the tile, completes the job and repeats as no-op", "[sim_work]") {
  nd::World world;
  make_world(world, 8, 8, 4);
  const Vec3i target = tile(2, 2, 0);
  world.at(target).type = nd::work::kTileTypeFloor;
  world.at(target).material = 5;

  nd::JobBoard board;
  nd::work::WorkSystem system(world, board);
  REQUIRE(system.add_worker(worker(1), tile(1, 2, 0)));

  const JobId id = system.add_dig(target, 3, 1);
  REQUIRE(id != 0);
  REQUIRE(board.get(id) != nullptr);
  REQUIRE(system.designation(id) != nullptr);

  run_ticks(system, board, id, 8);

  REQUIRE(board.get(id) == nullptr);
  REQUIRE(system.designation(id) == nullptr);
  REQUIRE(world.at(target).type == nd::work::kTileTypeEmpty);
  REQUIRE(system.completed_count() == 1);

  // Повторное копание пустого тайла — no-op: ни работы, ни назначения.
  REQUIRE(system.add_dig(target) == 0);
  REQUIRE(system.job_count() == 0);
}

TEST_CASE("sim_work: worker walks to the target one tile per tick", "[sim_work]") {
  nd::World world;
  make_world(world, 8, 8, 4);
  const Vec3i target = tile(5, 2, 0);
  world.at(target).type = nd::work::kTileTypeFloor;

  nd::JobBoard board;
  nd::work::WorkSystem system(world, board);
  REQUIRE(system.add_worker(worker(1), tile(1, 2, 0)));

  const JobId id = system.add_dig(target, 3, 1);
  REQUIRE(id != 0);

  system.tick(); // назначение
  const nd::work::WorkerState* w = system.worker(worker(1));
  REQUIRE(w != nullptr);
  REQUIRE(w->job == id);
  REQUIRE(w->pos.x == 1); // ещё не сдвинулся: на первом тике только claim

  system.tick();
  REQUIRE(system.worker(worker(1))->pos.x == 2);
  system.tick();
  REQUIRE(system.worker(worker(1))->pos.x == 3);

  // За 8 тиков дойдёт и завершит.
  for (int i = 0; i < 8 && board.get(id) != nullptr; ++i) {
    system.tick();
  }
  REQUIRE(board.get(id) == nullptr);
  REQUIRE(world.at(target).type == nd::work::kTileTypeEmpty);
}

TEST_CASE("sim_work: build places a wall when materials are available", "[sim_work]") {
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
  REQUIRE(store.count_of(7) == 2); // материалы списаны при постановке

  run_ticks(system, board, id, 8);

  REQUIRE(board.get(id) == nullptr);
  REQUIRE(system.designation(id) == nullptr);
  REQUIRE(world.at(target).type == nd::work::kTileTypeWall);
  REQUIRE(world.at(target).material == 9);
  REQUIRE((world.at(target).flags & nd::work::kTileFlagBlocking) != 0);
  REQUIRE(store.count_of(7) == 2);
  REQUIRE(system.completed_count() == 1);
}

TEST_CASE("sim_work: build without materials is blocked until stock arrives", "[sim_work]") {
  nd::World world;
  make_world(world, 8, 8, 4);
  const Vec3i target = tile(3, 3, 0);

  nd::work::Stockpile store(tile(0, 0, 0)); // пусто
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
  REQUIRE(system.designation(id) != nullptr);
  REQUIRE(system.designation(id)->state == nd::work::DesignationState::Blocked);

  for (int i = 0; i < 5; ++i) {
    system.tick();
  }
  REQUIRE(world.at(target).type == nd::work::kTileTypeEmpty);
  REQUIRE(board.get(id) != nullptr);
  REQUIRE(system.designation(id)->state == nd::work::DesignationState::Blocked);

  // Материалы появились — tick разблокирует и завершит постройку.
  REQUIRE(store.add(item(7, 9, 3)));
  for (int i = 0; i < 8 && board.get(id) != nullptr; ++i) {
    system.tick();
  }
  REQUIRE(board.get(id) == nullptr);
  REQUIRE(world.at(target).type == nd::work::kTileTypeWall);
  REQUIRE(store.count_of(7) == 0);
}

TEST_CASE("sim_work: cancelling a build returns reserved materials", "[sim_work]") {
  nd::World world;
  make_world(world, 8, 8, 4);
  const Vec3i target = tile(3, 3, 0);

  nd::work::Stockpile store(tile(0, 0, 0));
  REQUIRE(store.add(item(7, 9, 5)));
  nd::work::ConstructionSystem construction(&store);

  nd::JobBoard board;
  nd::work::WorkSystem system(world, board);
  system.set_construction(&construction);

  nd::work::BuildSpec spec;
  spec.tile_type = nd::work::kTileTypeWall;
  spec.material = 9;
  spec.item = 7;
  spec.item_count = 3;

  const JobId id = system.add_build(target, spec);
  REQUIRE(id != 0);
  REQUIRE(store.count_of(7) == 2);
  REQUIRE(system.job_count() == 1);

  REQUIRE(system.cancel(id));
  REQUIRE(store.count_of(7) == 5);
  REQUIRE(board.get(id) == nullptr);
  REQUIRE(system.job_count() == 0);
  REQUIRE(world.at(target).type == nd::work::kTileTypeEmpty);

  REQUIRE_FALSE(system.cancel(id)); // повторная отмена — no-op
}

TEST_CASE("sim_work: remove clears the tile and returns material", "[sim_work]") {
  nd::World world;
  make_world(world, 8, 8, 4);
  const Vec3i target = tile(4, 4, 0);
  world.at(target).type = nd::work::kTileTypeWall;
  world.at(target).flags = nd::work::kTileFlagBlocking;
  world.at(target).material = 9;

  nd::work::Stockpile store(tile(0, 0, 0));
  nd::work::ConstructionSystem construction(&store);

  nd::JobBoard board;
  nd::work::WorkSystem system(world, board);
  system.set_construction(&construction);
  REQUIRE(system.add_worker(worker(1), tile(3, 4, 0)));

  nd::work::BuildSpec spec;
  spec.material = 9;
  spec.item = 7;
  spec.item_count = 2;

  const JobId id = system.add_remove(target, spec, 3, 1);
  REQUIRE(id != 0);

  run_ticks(system, board, id, 8);

  REQUIRE(board.get(id) == nullptr);
  REQUIRE(world.at(target).type == nd::work::kTileTypeEmpty);
  REQUIRE(store.count_of(7) == 2);
}
