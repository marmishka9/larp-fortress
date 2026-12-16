// tests/sim/work/test_farm.cpp — M46-WORK-01: приоритеты, дубликаты назначений
// и O(1)-индекс (kind, target) -> JobId.
//
// Зона: tests/sim/work/**. Покрытие:
//   * приоритет решает, кому из свободных рабочих достанется работа, и
//     меняется у уже созданной работы; значения зажимаются в 1..5;
//   * на пару (kind, target) создаётся ровно одна работа, повторный add_*
//     возвращает JobId существующего назначения; разные виды работ на том же
//     тайле сосуществуют;
//   * designation_at(kind, target) находит существующее назначение и 0 для
//     отсутствующего; отмена освобождает пару;
//   * повторный add_build по уже размеченному тайлу возвращает тот же JobId и
//     не списывает материалы второй раз.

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

} // namespace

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
  REQUIRE(system.designation_at(nd::work::DesignationKind::Dig, target) == dig);
  REQUIRE(system.designation_at(nd::work::DesignationKind::Chop, target) == 0);
  // Повторный приказ по тому же тайлу не создаёт вторую работу: он возвращает
  // JobId уже существующего назначения (не молчаливый 0).
  REQUIRE(system.add_dig(target) == dig);
  REQUIRE(system.job_count() == 1);

  // Другой вид работы на том же тайле допустим.
  const JobId chop = system.add_chop(target);
  REQUIRE(chop != 0);
  REQUIRE(chop != dig);
  REQUIRE(system.job_count() == 2);
  REQUIRE(system.designation_at(nd::work::DesignationKind::Chop, target) == chop);

  // Отмена снимает запись — после неё тот же тайл снова назначается новым id.
  REQUIRE(system.cancel(dig));
  REQUIRE(system.designation_at(nd::work::DesignationKind::Dig, target) == 0);
  const JobId again = system.add_dig(target);
  REQUIRE(again != 0);
  REQUIRE(again != dig);
  REQUIRE(system.job_count() == 2);
}

TEST_CASE("sim_work: repeated build designation returns the same job and does not double charge",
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

  nd::work::BuildSpec spec;
  spec.tile_type = nd::work::kTileTypeWall;
  spec.material = 9;
  spec.item = 7;
  spec.item_count = 3;

  const JobId first = system.add_build(target, spec);
  REQUIRE(first != 0);
  REQUIRE(store.count_of(7) == 2); // списано один раз

  // Повторная разметка того же тайла: тот же JobId, склад не тронут.
  REQUIRE(system.add_build(target, spec) == first);
  REQUIRE(system.designation_at(nd::work::DesignationKind::Build, target) == first);
  REQUIRE(system.job_count() == 1);
  REQUIRE(store.count_of(7) == 2);
}
