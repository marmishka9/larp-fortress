// tests/sim/work/test_farm.cpp — M46-WORK-01: farm-jobs, приоритеты,
// дубликаты назначений.
//
// Зона: tests/sim/work/**. Покрытие:
//   * Farm собирает урожай: тайл остаётся возделанным полом, а не пустым;
//   * завершение Farm несёт материал грядки и настроенный item урожая;
//   * Farm отклоняет тайл без культуры (пустой, стена, уже собранный пол);
//   * приоритет решает, кому из свободных рабочих достанется работа, и
//     меняется у уже созданной работы; значения зажимаются в 1..5;
//   * на пару (kind, target) создаётся ровно одна работа, разные виды работ на
//     том же тайле сосуществуют.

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

// Грядка: возделанный пол с культурой (material != 0).
void make_crop(nd::World& world, Vec3i pos, std::uint16_t material) {
  world.at(pos).type = nd::work::kTileTypeFloor;
  world.at(pos).material = material;
}

void run_ticks(nd::work::WorkSystem& system, nd::JobBoard& board, JobId id, int ticks) {
  for (int i = 0; i < ticks && board.get(id) != nullptr; ++i) {
    system.tick();
  }
}

} // namespace

TEST_CASE("sim_work: farm harvests the crop, leaves cultivated floor and reports the produce",
          "[sim_work]") {
  nd::World world;
  make_world(world, 8, 8, 4);
  const Vec3i target = tile(3, 3, 0);
  make_crop(world, target, 21);

  nd::JobBoard board;
  nd::work::WorkSystem system(world, board);
  REQUIRE(system.farm_item() == nd::kInvalidDef);
  system.set_farm_item(77);
  REQUIRE(system.farm_item() == 77);
  REQUIRE(system.add_worker(worker(1), tile(2, 3, 0)));

  const JobId id = system.add_farm(target, 3, 1);
  REQUIRE(id != 0);
  REQUIRE(board.get(id) != nullptr);
  REQUIRE(board.get(id)->kind == nd::JobKind::Farm); // мапится на контрактный вид

  run_ticks(system, board, id, 8);

  REQUIRE(board.get(id) == nullptr);
  REQUIRE(system.designation(id) == nullptr);
  // Грядка не сносится: сбор оставляет возделанный пол.
  REQUIRE(world.at(target).type == nd::work::kTileTypeFloor);
  REQUIRE(world.at(target).material == 0);

  REQUIRE(system.completion_count() == 1);
  nd::work::WorkCompletion completion;
  REQUIRE(system.take_completion(completion));
  REQUIRE(completion.job == id);
  REQUIRE(completion.kind == nd::work::DesignationKind::Farm);
  REQUIRE(completion.material == 21); // материал снят до обнуления тайла
  REQUIRE(completion.item == 77);
  REQUIRE(system.completed_count() == 1);

  // Культуры больше нет — повторный сбор не назначается.
  REQUIRE(system.add_farm(target) == 0);
}

TEST_CASE("sim_work: farm rejects tiles without a crop", "[sim_work]") {
  nd::World world;
  make_world(world, 8, 8, 4);

  nd::JobBoard board;
  nd::work::WorkSystem system(world, board);

  // Пустой тайл.
  REQUIRE(system.add_farm(tile(1, 1, 0)) == 0);

  // Стена с material — не грядка.
  const Vec3i wall = tile(2, 2, 0);
  world.at(wall).type = nd::work::kTileTypeWall;
  world.at(wall).material = 5;
  REQUIRE(system.add_farm(wall) == 0);

  // Пол без культуры (material == 0).
  const Vec3i bare = tile(3, 3, 0);
  world.at(bare).type = nd::work::kTileTypeFloor;
  REQUIRE(system.add_farm(bare) == 0);

  // Пол с культурой — валидная работа.
  make_crop(world, tile(4, 4, 0), 5);
  REQUIRE(system.add_farm(tile(4, 4, 0)) != 0);
  REQUIRE(system.job_count() == 1);
}

TEST_CASE("sim_work: set_priority reorders assignment and clamps to 1..5", "[sim_work]") {
  nd::World world;
  make_world(world, 8, 8, 4);
  const Vec3i first_target = tile(2, 2, 0);
  const Vec3i second_target = tile(5, 2, 0);
  world.at(first_target).type = nd::work::kTileTypeFloor;
  world.at(second_target).type = nd::work::kTileTypeFloor;

  nd::JobBoard board;
  nd::work::WorkSystem system(world, board);
  REQUIRE(system.add_worker(worker(1), tile(0, 0, 0)));
  REQUIRE(system.add_worker(worker(2), tile(0, 1, 0)));

  // a создан раньше и получил бы работу первым (сортировка по priority, id).
  const JobId a = system.add_dig(first_target, 5, 4);
  const JobId b = system.add_dig(second_target, 5, 4);
  REQUIRE(a != 0);
  REQUIRE(b != 0);
  REQUIRE(a < b);

  // Приоритет меняется после создания: b становится выше a.
  REQUIRE(system.set_priority(b, 1));
  REQUIRE(board.get(b) != nullptr);
  REQUIRE(board.get(b)->priority == 1);

  system.tick();
  REQUIRE(system.worker(worker(1))->job == b);
  REQUIRE(system.worker(worker(2))->job == a);

  REQUIRE(system.cancel(a));
  REQUIRE(system.cancel(b));

  // Зажим: 0 -> 1 (высший), 9 -> 5 (низший).
  const Vec3i third_target = tile(3, 5, 0);
  const Vec3i fourth_target = tile(6, 5, 0);
  world.at(third_target).type = nd::work::kTileTypeFloor;
  world.at(fourth_target).type = nd::work::kTileTypeFloor;
  const JobId c = system.add_dig(third_target, 5, 4);
  const JobId d = system.add_dig(fourth_target, 5, 4);
  REQUIRE(c != 0);
  REQUIRE(d != 0);
  REQUIRE(system.set_priority(c, 0));
  REQUIRE(board.get(c)->priority == 1);
  REQUIRE(system.set_priority(d, 9));
  REQUIRE(board.get(d)->priority == 5);

  system.tick();
  REQUIRE(system.worker(worker(1))->job == c);
  REQUIRE(system.worker(worker(2))->job == d);

  // Несуществующая работа — false, без побочных эффектов.
  REQUIRE_FALSE(system.set_priority(999999, 1));
}

TEST_CASE("sim_work: one designation per kind and tile", "[sim_work]") {
  nd::World world;
  make_world(world, 8, 8, 4);
  const Vec3i target = tile(4, 4, 0);
  world.at(target).type = nd::work::kTileTypeFloor;

  nd::JobBoard board;
  nd::work::WorkSystem system(world, board);

  const JobId dig = system.add_dig(target);
  REQUIRE(dig != 0);
  // Повторный приказ по тому же тайлу не создаёт вторую работу: иначе два
  // рабочих завершали бы один тайл и второй completion был бы фиктивным.
  REQUIRE(system.add_dig(target) == 0);
  REQUIRE(system.job_count() == 1);

  // Другой вид работы на том же тайле допустим.
  const JobId chop = system.add_chop(target);
  REQUIRE(chop != 0);
  REQUIRE(chop != dig);
  REQUIRE(system.job_count() == 2);

  // Отмена снимает запись — после неё тот же тайл снова назначается.
  REQUIRE(system.cancel(dig));
  REQUIRE(system.add_dig(target) != 0);
  REQUIRE(system.job_count() == 2);
}
