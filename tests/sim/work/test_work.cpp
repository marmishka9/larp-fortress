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
//   * remove (снос) очищает тайл и возвращает материалы в склад;
//   * очередь завершений: material/item сняты до очистки тайла, FIFO,
//     ограничение kMaxCompletions, без дублей.

#include <cstdint>
#include <vector>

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

TEST_CASE("sim_work: dig completion carries the tile material captured before clearing",
          "[sim_work]") {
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
  REQUIRE(system.completion_count() == 0);

  run_ticks(system, board, id, 8);
  REQUIRE(system.completion_count() == 1);

  nd::work::WorkCompletion completion;
  REQUIRE(system.take_completion(completion));
  REQUIRE(completion.job == id);
  REQUIRE(completion.kind == nd::work::DesignationKind::Dig);
  REQUIRE(completion.target.x == target.x);
  REQUIRE(completion.target.y == target.y);
  REQUIRE(completion.target.z == target.z);
  REQUIRE(completion.material == 5); // снят до обнуления тайла
  REQUIRE(completion.item == nd::kInvalidDef);

  // Запись забрана ровно один раз — дублей нет.
  REQUIRE(system.completion_count() == 0);
  REQUIRE_FALSE(system.take_completion(completion));
}

TEST_CASE("sim_work: chop completion reports the configured wood item", "[sim_work]") {
  nd::World world;
  make_world(world, 8, 8, 4);
  const Vec3i target = tile(2, 3, 0);
  world.at(target).type = nd::work::kTileTypeFloor;
  world.at(target).material = 9;

  nd::JobBoard board;
  nd::work::WorkSystem system(world, board);
  REQUIRE(system.chop_item() == nd::kInvalidDef);
  system.set_chop_item(42);
  REQUIRE(system.chop_item() == 42);
  REQUIRE(system.add_worker(worker(1), tile(1, 3, 0)));

  const JobId id = system.add_chop(target, 3, 1);
  REQUIRE(id != 0);

  run_ticks(system, board, id, 8);
  REQUIRE(system.completion_count() == 1);

  nd::work::WorkCompletion completion;
  REQUIRE(system.take_completion(completion));
  REQUIRE(completion.job == id);
  REQUIRE(completion.kind == nd::work::DesignationKind::Chop);
  REQUIRE(completion.target.x == target.x);
  REQUIRE(completion.target.y == target.y);
  REQUIRE(completion.material == 9);
  REQUIRE(completion.item == 42); // wood item, заданный вызывающим
}

TEST_CASE("sim_work: completions are FIFO", "[sim_work]") {
  nd::World world;
  make_world(world, 8, 8, 4);
  nd::JobBoard board;
  nd::work::WorkSystem system(world, board);

  std::vector<JobId> ids;
  for (int i = 0; i < 3; ++i) {
    const Vec3i target = tile(2 + i, 2, 0);
    world.at(target).type = nd::work::kTileTypeFloor;
    world.at(target).material = static_cast<std::uint16_t>(10 + i);
    REQUIRE(system.add_worker(worker(static_cast<std::uint32_t>(i + 1)), tile(1 + i, 2, 0)));
    const JobId id = system.add_dig(target, 3, 1);
    REQUIRE(id != 0);
    ids.push_back(id);
  }

  for (int i = 0; i < 8 && system.completion_count() < ids.size(); ++i) {
    system.tick();
  }
  REQUIRE(system.completion_count() == ids.size());

  for (JobId expected : ids) {
    nd::work::WorkCompletion completion;
    REQUIRE(system.take_completion(completion));
    REQUIRE(completion.job == expected);
  }
  REQUIRE(system.completion_count() == 0);
}

TEST_CASE("sim_work: completion queue is bounded and evicts the oldest", "[sim_work]") {
  constexpr std::size_t kExtra = 4;
  constexpr std::size_t kTotal = nd::work::kMaxCompletions + kExtra;

  nd::World world;
  make_world(world, 40, 40, 1);
  nd::JobBoard board;
  nd::work::WorkSystem system(world, board);

  std::vector<JobId> ids;
  ids.reserve(kTotal);
  for (std::size_t i = 0; i < kTotal; ++i) {
    const Vec3i target = tile(static_cast<int>(i % 32), static_cast<int>(i / 32), 0);
    world.at(target).type = nd::work::kTileTypeFloor;
    world.at(target).material = static_cast<std::uint16_t>(i + 1);
    REQUIRE(system.add_worker(worker(static_cast<std::uint32_t>(i + 1)), target));
    const JobId id = system.add_dig(target, 3, 1);
    REQUIRE(id != 0);
    ids.push_back(id);
  }

  // Первый tick раздаёт работы, второй — завершает их (рабочий уже на месте).
  system.tick();
  system.tick();
  REQUIRE(system.completed_count() == kTotal);
  REQUIRE(system.completion_count() == nd::work::kMaxCompletions);

  // Самые старые kExtra записей вытеснены, остальные идут по порядку.
  for (std::size_t i = kExtra; i < kTotal; ++i) {
    nd::work::WorkCompletion completion;
    REQUIRE(system.take_completion(completion));
    REQUIRE(completion.job == ids[i]);
  }
  REQUIRE(system.completion_count() == 0);
  nd::work::WorkCompletion empty;
  REQUIRE_FALSE(system.take_completion(empty));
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
  REQUIRE((world.at(target).flags & nd::work::kTileFlagPlayerBuilt) != 0);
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
  // Стена построена игроком — только за такую снос возвращает материалы.
  world.at(target).flags =
      static_cast<std::uint16_t>(nd::work::kTileFlagBlocking | nd::work::kTileFlagPlayerBuilt);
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
  REQUIRE(store.count_of(7) == 2); // refund сноса не сломан

  // Завершение сноса сообщает материал тайла до очистки и item из спецификации.
  REQUIRE(system.completion_count() == 1);
  nd::work::WorkCompletion completion;
  REQUIRE(system.take_completion(completion));
  REQUIRE(completion.job == id);
  REQUIRE(completion.kind == nd::work::DesignationKind::Remove);
  REQUIRE(completion.material == 9);
  REQUIRE(completion.item == 7);
  REQUIRE(system.completion_count() == 0);
}

TEST_CASE("sim_work: placing marks player-built and removing refunds and clears the bit",
          "[sim_work]") {
  nd::World world;
  make_world(world, 8, 8, 4);
  const Vec3i target = tile(2, 2, 0);

  nd::work::Stockpile store(tile(0, 0, 0));
  nd::work::ConstructionSystem construction(&store);

  nd::work::BuildSpec spec;
  spec.tile_type = nd::work::kTileTypeWall;
  spec.material = 9;
  spec.item = 7;
  spec.item_count = 2;

  REQUIRE(construction.place(world, target, spec));
  REQUIRE(world.at(target).type == nd::work::kTileTypeWall);
  REQUIRE((world.at(target).flags & nd::work::kTileFlagBlocking) != 0);
  REQUIRE((world.at(target).flags & nd::work::kTileFlagPlayerBuilt) != 0);

  REQUIRE(construction.remove(world, target, spec));
  REQUIRE(world.at(target).type == nd::work::kTileTypeEmpty);
  REQUIRE((world.at(target).flags & nd::work::kTileFlagPlayerBuilt) == 0);
  REQUIRE(store.count_of(7) == 2); // материалы построенного возвращены
}

TEST_CASE("sim_work: natural wall is removed without refund", "[sim_work]") {
  nd::World world;
  make_world(world, 8, 8, 4);
  const Vec3i target = tile(5, 5, 0);
  // Природная стена: blocking есть, player-built — нет.
  world.at(target).type = nd::work::kTileTypeWall;
  world.at(target).flags = nd::work::kTileFlagBlocking;
  world.at(target).material = 9;

  nd::work::Stockpile store(tile(0, 0, 0));
  nd::work::ConstructionSystem construction(&store);

  nd::work::BuildSpec spec;
  spec.material = 9;
  spec.item = 7;
  spec.item_count = 2;

  REQUIRE(construction.remove(world, target, spec));
  REQUIRE(world.at(target).type == nd::work::kTileTypeEmpty);
  REQUIRE((world.at(target).flags & nd::work::kTileFlagPlayerBuilt) == 0);
  REQUIRE(store.count_of(7) == 0); // камень из природной стены не возвращается
}

TEST_CASE("sim_work: removing a worker keeps remaining ids indexed and releases its job",
          "[sim_work]") {
  nd::World world;
  make_world(world, 8, 8, 4);
  const Vec3i target = tile(2, 2, 0);
  world.at(target).type = nd::work::kTileTypeFloor;

  nd::JobBoard board;
  nd::work::WorkSystem system(world, board);
  REQUIRE(system.add_worker(worker(1), tile(1, 1, 0)));
  REQUIRE(system.add_worker(worker(2), tile(4, 4, 0)));
  REQUIRE(system.add_worker(worker(3), tile(6, 6, 0)));

  const JobId id = system.add_dig(target, 3, 1);
  REQUIRE(id != 0);
  REQUIRE(system.assign(id, worker(2)));
  REQUIRE(system.worker(worker(2))->job == id);

  // Удаление среднего воркера — swap-remove последнего в его слот. Оба
  // оставшихся id должны находиться, а снятая работа — вернуться в пул.
  REQUIRE(system.remove_worker(worker(2)));
  REQUIRE(system.worker_count() == 2);
  REQUIRE(system.worker(worker(2)) == nullptr);
  REQUIRE(system.worker(worker(1)) != nullptr);
  REQUIRE(system.worker(worker(3)) != nullptr);
  REQUIRE(board.get(id) != nullptr);
  REQUIRE(board.get(id)->assignee == nd::kNoEntity);

  // Работа снова раздаётся свободному воркеру и завершается.
  system.tick();
  REQUIRE(system.worker(worker(1))->job == id);
  system.tick();
  REQUIRE(board.get(id) == nullptr);
  REQUIRE(system.designation(id) == nullptr);
  REQUIRE(system.completed_count() == 1);

  // Удаление последнего элемента (index == last) тоже не ломает lookup.
  REQUIRE(system.remove_worker(worker(3)));
  REQUIRE(system.worker_count() == 1);
  REQUIRE(system.worker(worker(3)) == nullptr);
  REQUIRE(system.worker(worker(1)) != nullptr);
}

TEST_CASE("sim_work: cancelling a designation keeps the swapped one indexed", "[sim_work]") {
  nd::World world;
  make_world(world, 8, 8, 4);
  const Vec3i first_target = tile(2, 2, 0);
  const Vec3i second_target = tile(5, 5, 0);
  world.at(first_target).type = nd::work::kTileTypeFloor;
  world.at(second_target).type = nd::work::kTileTypeFloor;

  nd::JobBoard board;
  nd::work::WorkSystem system(world, board);
  const JobId first = system.add_dig(first_target, 3, 1);
  const JobId second = system.add_dig(second_target, 3, 1);
  REQUIRE(first != 0);
  REQUIRE(second != 0);

  REQUIRE(system.cancel(first));
  REQUIRE(system.designation(first) == nullptr);
  REQUIRE(system.designation(second) != nullptr);
  REQUIRE(system.job_count() == 1);
  REQUIRE(board.get(first) == nullptr);
  REQUIRE(board.get(second) != nullptr);
}

TEST_CASE("sim_work: remove workflow on a natural wall gives no stone", "[sim_work]") {
  nd::World world;
  make_world(world, 8, 8, 4);
  const Vec3i target = tile(4, 5, 0);
  world.at(target).type = nd::work::kTileTypeWall;
  world.at(target).flags = nd::work::kTileFlagBlocking;
  world.at(target).material = 9;

  nd::work::Stockpile store(tile(0, 0, 0));
  nd::work::ConstructionSystem construction(&store);

  nd::JobBoard board;
  nd::work::WorkSystem system(world, board);
  system.set_construction(&construction);
  REQUIRE(system.add_worker(worker(1), tile(3, 5, 0)));

  nd::work::BuildSpec spec;
  spec.material = 9;
  spec.item = 7;
  spec.item_count = 2;

  const JobId id = system.add_remove(target, spec, 3, 1);
  REQUIRE(id != 0);
  run_ticks(system, board, id, 8);

  REQUIRE(board.get(id) == nullptr);
  REQUIRE(world.at(target).type == nd::work::kTileTypeEmpty);
  REQUIRE(store.count_of(7) == 0);
  REQUIRE(system.completed_count() == 1);
}
