// tests/sim/memorial/test_memorial_queries.cpp — тесты задачи M30-MEM-02
// (зона tests/sim/memorial/**).
//
// Покрытие:
//   * find_grave: первое (минимальный GraveId) вхождение, kNoGrave для
//     отсутствующего/kNoEntity, пустой могильник;
//   * graves_sorted_by_year/name: порядок (year, id) и (name, id), out
//     очищается, graves() не переупорядочивается;
//   * count_by_cause: 6 слотов, сумма == size(), мусорная причина -> Unknown;
//   * summary: size/capacity/oldest/newest для пустого и непустого могильника;
//   * перф: сводка по 65535 могилам укладывается в 2 мс Debug
//     (test_memorial_queries_perf.cpp).

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "memorial.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

nd::EntityId entity(std::uint32_t raw) {
  return static_cast<nd::EntityId>(raw);
}

nd::Grave make_grave(nd::EntityId deceased, const std::string& name, std::uint32_t year,
                     nd::GraveCause cause) {
  nd::Grave grave;
  grave.deceased = deceased;
  grave.name = name;
  grave.year = year;
  grave.cause = cause;
  return grave;
}

nd::Grave make_grave(std::uint32_t deceased, const std::string& name, std::uint32_t year,
                     nd::GraveCause cause) {
  return make_grave(entity(deceased), name, year, cause);
}

} // namespace

TEST_CASE("sim_memorial: find_grave returns the earliest grave of a deceased", "[sim_memorial]") {
  nd::MemorialSystem memorial(4);

  // Пустой могильник: поиск безопасен.
  REQUIRE(nd::find_grave(memorial, entity(1)) == nd::kNoGrave);

  REQUIRE(memorial.add_grave(make_grave(10, "B", 5, nd::GraveCause::Illness)) == 0);
  REQUIRE(memorial.add_grave(make_grave(11, "A", 3, nd::GraveCause::Violence)) == 1);
  REQUIRE(memorial.add_grave(make_grave(10, "B", 9, nd::GraveCause::OldAge)) == 2);
  REQUIRE(memorial.add_grave(make_grave(nd::kNoEntity, "", 1, nd::GraveCause::Unknown)) == 3);

  // Порядок захоронения: находится ПЕРВАЯ (минимальный GraveId) запись,
  // повторное захоронение того же deceased её не перетирает.
  REQUIRE(nd::find_grave(memorial, entity(10)) == 0);
  REQUIRE(nd::find_grave(memorial, entity(11)) == 1);
  REQUIRE(nd::find_grave(memorial, entity(12)) == nd::kNoGrave);

  // Безымянная могила не адресуется сущностью.
  REQUIRE(nd::find_grave(memorial, nd::kNoEntity) == nd::kNoGrave);

  // Поиск не мутирует могильник.
  REQUIRE(memorial.size() == 4);
  REQUIRE(memorial.get(0)->name == "B");
  REQUIRE(memorial.get(2)->name == "B");

  memorial.clear();
  REQUIRE(nd::find_grave(memorial, entity(10)) == nd::kNoGrave);
}

TEST_CASE("sim_memorial: graves_sorted_by_year is stable by (year, id)", "[sim_memorial]") {
  nd::MemorialSystem memorial(6);
  // Годы нарочно не монотонны по порядку захоронения.
  memorial.add_grave(make_grave(1, "c", 30, nd::GraveCause::Illness));    // id 0
  memorial.add_grave(make_grave(2, "a", 10, nd::GraveCause::Violence));   // id 1
  memorial.add_grave(make_grave(3, "b", 30, nd::GraveCause::OldAge));     // id 2
  memorial.add_grave(make_grave(4, "d", 10, nd::GraveCause::Accident));   // id 3
  memorial.add_grave(make_grave(5, "e", 20, nd::GraveCause::Starvation)); // id 4

  std::vector<nd::GraveId> order{7, 8, 9}; // «грязный» out обязан очиститься
  nd::graves_sorted_by_year(memorial, order);

  REQUIRE(order.size() == 5);
  // (year, id): 10/1, 10/3, 20/4, 30/0, 30/2.
  REQUIRE(order[0] == 1);
  REQUIRE(order[1] == 3);
  REQUIRE(order[2] == 4);
  REQUIRE(order[3] == 0);
  REQUIRE(order[4] == 2);

  // graves() не переупорядочен: срез — отдельный список id.
  REQUIRE(memorial.get(0)->name == "c");
  REQUIRE(memorial.get(1)->name == "a");
  REQUIRE(memorial.get(4)->name == "e");

  // Повторный вызов детерминирован.
  std::vector<nd::GraveId> again;
  nd::graves_sorted_by_year(memorial, again);
  REQUIRE(again == order);

  // Пустой могильник даёт пустой out.
  nd::MemorialSystem empty(2);
  nd::graves_sorted_by_year(empty, order);
  REQUIRE(order.empty());
}

TEST_CASE("sim_memorial: graves_sorted_by_name is stable by (name, id)", "[sim_memorial]") {
  nd::MemorialSystem memorial(6);
  memorial.add_grave(make_grave(1, "Vorn", 40, nd::GraveCause::Illness)); // id 0
  memorial.add_grave(make_grave(2, "Ash", 10, nd::GraveCause::Violence)); // id 1
  memorial.add_grave(make_grave(3, "Vorn", 5, nd::GraveCause::OldAge));   // id 2
  memorial.add_grave(make_grave(4, "Bex", 30, nd::GraveCause::Accident)); // id 3

  std::vector<nd::GraveId> order{5, 6};
  nd::graves_sorted_by_name(memorial, order);

  REQUIRE(order.size() == 4);
  // (name, id): Ash/1, Bex/3, Vorn/0, Vorn/2.
  REQUIRE(order[0] == 1);
  REQUIRE(order[1] == 3);
  REQUIRE(order[2] == 0);
  REQUIRE(order[3] == 2);

  // Исходный порядок могил не изменился.
  REQUIRE(memorial.get(0)->name == "Vorn");
  REQUIRE(memorial.get(1)->name == "Ash");
  REQUIRE(memorial.get(2)->year == 5);
}

TEST_CASE("sim_memorial: count_by_cause fills six slots and sums to size", "[sim_memorial]") {
  nd::MemorialSystem memorial(16);

  // Пустой могильник: все слоты нули.
  nd::MemorialCounts empty_counts = nd::count_by_cause(memorial);
  for (std::uint32_t slot : empty_counts.by_cause) {
    REQUIRE(slot == 0);
  }

  memorial.add_grave(make_grave(1, "a", 1, nd::GraveCause::Unknown));
  memorial.add_grave(make_grave(2, "b", 1, nd::GraveCause::Illness));
  memorial.add_grave(make_grave(3, "c", 1, nd::GraveCause::Illness));
  memorial.add_grave(make_grave(4, "d", 1, nd::GraveCause::OldAge));
  memorial.add_grave(make_grave(5, "e", 1, nd::GraveCause::OldAge));
  memorial.add_grave(make_grave(6, "f", 1, nd::GraveCause::OldAge));
  // Мусорная причина вне enum: учитывается как Unknown, ничего не теряется.
  nd::Grave weird = make_grave(7, "g", 1, static_cast<nd::GraveCause>(42));
  memorial.add_grave(weird);

  const nd::MemorialCounts counts = nd::count_by_cause(memorial);
  REQUIRE(counts.by_cause.size() == static_cast<std::size_t>(nd::GraveCause::Count));
  REQUIRE(counts.by_cause[static_cast<std::size_t>(nd::GraveCause::Unknown)] == 2);
  REQUIRE(counts.by_cause[static_cast<std::size_t>(nd::GraveCause::Illness)] == 2);
  REQUIRE(counts.by_cause[static_cast<std::size_t>(nd::GraveCause::Violence)] == 0);
  REQUIRE(counts.by_cause[static_cast<std::size_t>(nd::GraveCause::Starvation)] == 0);
  REQUIRE(counts.by_cause[static_cast<std::size_t>(nd::GraveCause::Accident)] == 0);
  REQUIRE(counts.by_cause[static_cast<std::size_t>(nd::GraveCause::OldAge)] == 3);

  std::uint32_t sum = 0;
  for (std::uint32_t slot : counts.by_cause) {
    sum += slot;
  }
  REQUIRE(sum == memorial.size());
}

TEST_CASE("sim_memorial: summary reports size, capacity and year range", "[sim_memorial]") {
  nd::MemorialSystem memorial(8);

  // Пустой могильник: годы нулевые, empty выставлен.
  nd::MemorialSummary empty = memorial.summary();
  REQUIRE(empty.empty);
  REQUIRE(empty.size == 0);
  REQUIRE(empty.capacity == 8);
  REQUIRE(empty.oldest_year == 0);
  REQUIRE(empty.newest_year == 0);

  memorial.add_grave(make_grave(1, "a", 40, nd::GraveCause::Illness));
  memorial.add_grave(make_grave(2, "b", 12, nd::GraveCause::Violence));
  memorial.add_grave(make_grave(3, "c", 77, nd::GraveCause::OldAge));
  memorial.add_grave(make_grave(4, "d", 12, nd::GraveCause::Accident));

  const nd::MemorialSummary summary = memorial.summary();
  REQUIRE_FALSE(summary.empty);
  REQUIRE(summary.size == 4);
  REQUIRE(summary.capacity == 8);
  REQUIRE(summary.oldest_year == 12);
  REQUIRE(summary.newest_year == 77);
  REQUIRE(summary.size == memorial.size());

  // Одна могила: oldest == newest; сводка не мутирует состояние.
  nd::MemorialSystem single(4);
  single.add_grave(make_grave(1, "a", 5, nd::GraveCause::Unknown));
  const nd::MemorialSummary one = single.summary();
  REQUIRE(one.oldest_year == 5);
  REQUIRE(one.newest_year == 5);
  REQUIRE(single.size() == 1);

  // clear() сбрасывает сводку в пустое состояние.
  single.clear();
  const nd::MemorialSummary cleared = single.summary();
  REQUIRE(cleared.empty);
  REQUIRE(cleared.oldest_year == 0);
  REQUIRE(cleared.newest_year == 0);
}
