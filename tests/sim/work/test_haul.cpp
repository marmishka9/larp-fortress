// tests/sim/work/test_haul.cpp — тесты переноски (M4-WORK-01).
//
// Зона: tests/sim/work/**. Покрытие:
//   * склад -> склад: предмет доезжает, сумма сохраняется, дублирования нет;
//   * склад -> станок: предмет попадает в Machine::input ровно один раз;
//   * один рейс несёт один предмет: для count=2 нужно два рейса;
//   * отмена возвращает предмет из рук в источник;
//   * queue_machine_demands использует Machine::pending_inputs() (пустая
//     заглушка industry даёт 0 работ, но путь вызова компилируется и линкуется).

#include <cstdint>

#include "haul_system.hpp"
#include "stockpile.hpp"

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
  world.at(tile(0, 0, 0)).type = nd::work::kTileTypeEmpty;
}

nd::ItemStack item(DefId def, std::uint8_t count) {
  nd::ItemStack stack;
  stack.def = def;
  stack.count = count;
  return stack;
}

void run_ticks(nd::work::HaulSystem& system, nd::JobBoard& board, JobId id, int ticks) {
  for (int i = 0; i < ticks && board.get(id) != nullptr; ++i) {
    system.tick();
  }
}

} // namespace

TEST_CASE("sim_work: haul moves an item from stockpile to stockpile without duplicating",
          "[sim_work]") {
  nd::World world;
  make_world(world, 8, 8, 4);

  nd::work::Stockpile source(tile(1, 1, 0));
  nd::work::Stockpile dest(tile(5, 1, 0));
  REQUIRE(source.add(item(10, 3)));
  REQUIRE(source.count_of(10) == 3);

  nd::JobBoard board;
  nd::work::HaulSystem haul(world, board);
  REQUIRE(haul.add_worker(worker(1), tile(1, 1, 0)));

  const JobId id = haul.queue(source, dest, 10, 2);
  REQUIRE(id != 0);
  REQUIRE(board.get(id) != nullptr);

  run_ticks(haul, board, id, 40);

  REQUIRE(board.get(id) == nullptr);
  REQUIRE(haul.job(id) == nullptr);
  REQUIRE(dest.count_of(10) == 2);
  REQUIRE(source.count_of(10) == 1);
  REQUIRE(source.count_of(10) + dest.count_of(10) == 3); // предмет не размножился
  REQUIRE(haul.completed_count() == 1);
}

TEST_CASE("sim_work: haul delivers to a machine input exactly once", "[sim_work]") {
  nd::World world;
  make_world(world, 8, 8, 4);

  nd::work::Stockpile source(tile(1, 3, 0));
  REQUIRE(source.add(item(20, 1)));

  nd::Machine machine;
  nd::JobBoard board;
  nd::work::HaulSystem haul(world, board);
  REQUIRE(haul.add_worker(worker(1), tile(1, 3, 0)));

  const JobId id = haul.queue_to_machine(source, machine, tile(4, 3, 0), 20, 1);
  REQUIRE(id != 0);

  run_ticks(haul, board, id, 40);

  REQUIRE(board.get(id) == nullptr);
  REQUIRE(machine.input.size() == 1);
  REQUIRE(machine.input[0].def == 20);
  REQUIRE(machine.input[0].count == 1);
  REQUIRE(source.count_of(20) == 0);
}

TEST_CASE("sim_work: each trip carries exactly one item", "[sim_work]") {
  nd::World world;
  make_world(world, 8, 8, 4);

  nd::work::Stockpile source(tile(1, 1, 0));
  nd::work::Stockpile dest(tile(2, 1, 0));
  REQUIRE(source.add(item(10, 2)));

  nd::JobBoard board;
  nd::work::HaulSystem haul(world, board);
  REQUIRE(haul.add_worker(worker(1), tile(1, 1, 0)));

  const JobId id = haul.queue(source, dest, 10, 2);
  REQUIRE(id != 0);

  // Один рейс — один предмет. Проверяем это по дельте цели и по консервации:
  // source + dest + carried всегда равно исходному количеству. Проверять
  // «source == 1 при dest == 1» на КАЖДОМ тике нельзя: рабочий успевает взять
  // второй предмет раньше, чем тест увидит следующий тик (dest ещё 1, source
  // уже 0) — это нормальный цикл рейса, а не потеря/дублирование.
  constexpr std::uint32_t kTotal = 2;
  std::uint32_t previous_dest = 0;
  bool saw_one_delivered = false;
  for (int i = 0; i < 12 && board.get(id) != nullptr; ++i) {
    haul.tick();
    const std::uint32_t now_dest = dest.count_of(10);
    const nd::work::HaulJob* active = haul.job(id);
    const std::uint32_t carried = active == nullptr ? 0 : active->carried.count;

    // За один тик в цель попадает не больше одного предмета.
    REQUIRE(now_dest - previous_dest <= 1);
    // Ничего не потеряно и не задвоено.
    REQUIRE(source.count_of(10) + now_dest + carried == kTotal);

    if (now_dest > previous_dest) {
      saw_one_delivered = true;
    }
    previous_dest = now_dest;
  }
  REQUIRE(saw_one_delivered);
  REQUIRE(dest.count_of(10) == 2);
  REQUIRE(source.count_of(10) == 0);
}

TEST_CASE("sim_work: cancelling a haul returns a carried item to the source", "[sim_work]") {
  nd::World world;
  make_world(world, 8, 8, 4);

  nd::work::Stockpile source(tile(1, 1, 0));
  nd::work::Stockpile dest(tile(6, 1, 0));
  REQUIRE(source.add(item(10, 1)));

  nd::JobBoard board;
  nd::work::HaulSystem haul(world, board);
  REQUIRE(haul.add_worker(worker(1), tile(1, 1, 0)));

  const JobId id = haul.queue(source, dest, 10, 1);
  REQUIRE(id != 0);

  haul.tick(); // claim
  haul.tick(); // взять предмет в руки
  REQUIRE(source.count_of(10) == 0);
  REQUIRE(haul.job(id) != nullptr);
  REQUIRE(haul.job(id)->carried.count == 1);

  REQUIRE(haul.cancel(id));
  REQUIRE(source.count_of(10) == 1);
  REQUIRE(dest.count_of(10) == 0);
  REQUIRE(haul.job_count() == 0);
  REQUIRE(board.get(id) == nullptr);
}

TEST_CASE("sim_work: machine demand expansion uses pending_inputs", "[sim_work]") {
  nd::World world;
  make_world(world, 8, 8, 4);

  nd::work::Stockpile source(tile(1, 1, 0));
  REQUIRE(source.add(item(10, 1)));

  nd::Machine machine; // industry stub: pending_inputs() == {}
  nd::JobBoard board;
  nd::work::HaulSystem haul(world, board);

  REQUIRE(haul.queue_machine_demands(machine, source) == 0);
  REQUIRE(source.count_of(10) == 1);
}

TEST_CASE("sim_work: cancelling an early haul keeps later jobs indexed after swap-remove",
          "[sim_work]") {
  nd::World world;
  make_world(world, 10, 8, 4);

  nd::work::Stockpile source(tile(1, 1, 0));
  nd::work::Stockpile dest(tile(6, 1, 0));
  REQUIRE(source.add(item(10, 2)));

  nd::JobBoard board;
  nd::work::HaulSystem haul(world, board);
  REQUIRE(haul.add_worker(worker(1), tile(1, 1, 0)));

  const JobId first = haul.queue(source, dest, 10, 1);
  const JobId second = haul.queue(source, dest, 10, 1);
  REQUIRE(first != 0);
  REQUIRE(second != 0);
  REQUIRE(first != second);

  // Отмена первой записи делает swap-remove: вторая переезжает в её слот.
  // Линейный поиск это переживал, но индекс HaulSystem должен обновиться,
  // иначе работа «теряется» — job()/assign/tick её не находят.
  REQUIRE(haul.cancel(first));
  REQUIRE(haul.job(first) == nullptr);
  REQUIRE(haul.job(second) != nullptr);
  REQUIRE(board.get(first) == nullptr);
  REQUIRE(board.get(second) != nullptr);

  run_ticks(haul, board, second, 40);

  REQUIRE(board.get(second) == nullptr);
  REQUIRE(haul.job(second) == nullptr);
  REQUIRE(dest.count_of(10) == 1);
  REQUIRE(source.count_of(10) == 1); // второй предмет остался в источнике
  REQUIRE(haul.completed_count() == 1);
}
