// tests/industry/belts/test_underground.cpp — тесты задачи M6-BELT-03.
//
// Зона: tests/industry/belts/** (AGENTS.md §2).
//
// Покрытие:
//   * геометрия подземной ленты: ось направления, 1..4 тайла, один z;
//   * транзит: предмет едет, а не телепортируется; вход занят, пока едет;
//   * полный выход: груз ждёт (пробка), не теряется и не дублируется;
//   * BeltSystem::add_underground валидирует геометрию сегментов;
//   * перенос «лента -> подземная лента -> лента» сохраняет мультимножество;
//   * слияние двух подземных потоков в один сегмент без потерь и дублей;
//   * 20k стеков на лентах с подземными связями в бюджете тика
//     (5 мс Release / 10 мс Debug).
//
// Бюджеты — docs/PERFORMANCE.md §2 (предметы, ленты, станки: 5 мс на 20k).

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "belts.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace belts = nd::belts;

namespace {

using Clock = std::chrono::steady_clock;

nd::BeltSegment make_segment(int length, int x = 0, int y = 0, std::uint8_t direction = 0) {
  nd::BeltSegment segment;
  segment.length = static_cast<std::uint8_t>(length);
  segment.direction = direction;
  segment.start = nd::Vec3i{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y), 0};
  return segment;
}

nd::ItemStack item(nd::DefId def, std::uint8_t count = 1) {
  return belts::make_stack(def, 1, count);
}

std::uint32_t stack_key(const nd::ItemStack& stack) {
  return (static_cast<std::uint32_t>(stack.def) << 16) | static_cast<std::uint32_t>(stack.count);
}

void collect_segment(const nd::BeltSegment& segment, std::vector<std::uint32_t>& out) {
  const int slots = belts::segment_slots(segment);
  for (int i = 0; i < slots; ++i) {
    const nd::ItemStack& stack = segment.slots[static_cast<std::size_t>(i)];
    if (belts::occupied(stack)) {
      out.push_back(stack_key(stack));
    }
  }
}

// Мультимножество по всем сегментам и грузу в пути подземных лент: прямое
// доказательство «ни потерь, ни дублей».
std::vector<std::uint32_t> fingerprint_all(const belts::BeltSystem& system) {
  std::vector<std::uint32_t> keys;
  for (std::uint32_t s = 0; s < system.segment_count(); ++s) {
    collect_segment(*system.segment(s), keys);
  }
  for (std::size_t i = 0; i < system.underground_count(); ++i) {
    const belts::UndergroundBelt* belt = system.underground(i);
    if (belt != nullptr && belt->carrying && belts::occupied(belt->cargo)) {
      keys.push_back(stack_key(belt->cargo));
    }
  }
  std::sort(keys.begin(), keys.end());
  return keys;
}

double millis(Clock::duration duration) {
  return std::chrono::duration<double, std::milli>(duration).count();
}

} // namespace

TEST_CASE("industry_belts: underground geometry is axis aligned within 4 tiles",
          "[industry_belts]") {
  belts::UndergroundBelt belt;
  belt.direction = 0; // +x
  belt.entrance = nd::Vec3i{2, 5, 0};
  belt.exit = nd::Vec3i{3, 5, 0};
  REQUIRE(belts::underground_distance(belt) == 1);
  REQUIRE(belts::underground_valid(belt));

  belt.exit = nd::Vec3i{6, 5, 0};
  REQUIRE(belts::underground_distance(belt) == 4); // предел

  belt.exit = nd::Vec3i{7, 5, 0};
  REQUIRE(belts::underground_distance(belt) == -1); // 5 > 4
  REQUIRE_FALSE(belts::underground_valid(belt));

  belt.exit = nd::Vec3i{4, 6, 0};
  REQUIRE_FALSE(belts::underground_valid(belt)); // не по оси +x

  belt.exit = nd::Vec3i{4, 5, 1};
  REQUIRE_FALSE(belts::underground_valid(belt)); // другой z

  belt.exit = nd::Vec3i{1, 5, 0};
  REQUIRE_FALSE(belts::underground_valid(belt)); // назад нельзя

  // Направление 3 (-y).
  belt.direction = 3;
  belt.entrance = nd::Vec3i{0, 10, 0};
  belt.exit = nd::Vec3i{0, 7, 0};
  REQUIRE(belts::underground_distance(belt) == 3);

  // Направление вне 0..3 не двигает тайл и не считается валидным.
  belt.direction = 4;
  REQUIRE_FALSE(belts::underground_valid(belt));
  const nd::Vec3i stayed = belts::step_tile(nd::Vec3i{1, 2, 3}, 4, 5);
  REQUIRE(stayed.x == 1);
  REQUIRE(stayed.y == 2);
  REQUIRE(stayed.z == 3);
}

TEST_CASE("industry_belts: underground entrance/exit preserves a stack", "[industry_belts]") {
  belts::UndergroundBelt belt;
  belt.direction = 0;
  belt.entrance = nd::Vec3i{0, 0, 0};
  belt.exit = nd::Vec3i{2, 0, 0}; // 2 тайла => 1 с в пути при 2 тайла/с

  const nd::ItemStack stack = belts::make_stack(7, 1, 9);
  REQUIRE(belts::underground_insert(belt, stack));
  REQUIRE(belt.carrying);
  REQUIRE_FALSE(belts::underground_insert(belt, item(8))); // вход занят, пока едет

  nd::BeltSegment exit = make_segment(2);
  bool delivered = false;
  for (int tick = 0; tick < 10 && !delivered; ++tick) {
    delivered = belts::underground_update(belt, belts::kTickSeconds, exit);
  }
  REQUIRE_FALSE(delivered); // полсекунды — ещё в пути
  REQUIRE(belt.carrying);
  REQUIRE(belts::recount(exit).units == 0u);

  for (int tick = 0; tick < 20 && !delivered; ++tick) {
    delivered = belts::underground_update(belt, belts::kTickSeconds, exit);
  }
  REQUIRE(delivered);
  REQUIRE_FALSE(belt.carrying);
  REQUIRE(belts::recount(exit).units == 9u);
  REQUIRE(exit.slots[0].def == 7);
  REQUIRE(exit.slots[0].count == 9);
}

TEST_CASE("industry_belts: underground holds cargo when the exit is full", "[industry_belts]") {
  belts::UndergroundBelt belt;
  belt.direction = 0;
  belt.entrance = nd::Vec3i{0, 0, 0};
  belt.exit = nd::Vec3i{1, 0, 0}; // 1 тайл => 0.5 с в пути

  nd::BeltSegment dest = make_segment(2);
  dest.slots[0] = item(4); // вход приёмника занят — пробка

  REQUIRE(belts::underground_insert(belt, belts::make_stack(9, 1, 5)));
  for (int tick = 0; tick < 60; ++tick) {
    REQUIRE_FALSE(belts::underground_update(belt, belts::kTickSeconds, dest));
  }

  // Груз стоит на выходе, но не теряется и не попадает в приёмник дважды.
  REQUIRE(belt.carrying);
  REQUIRE(belt.cargo.def == 9);
  REQUIRE(belt.cargo.count == 5);
  REQUIRE(belt.progress == 1.0f);
  REQUIRE(belts::recount(dest).units == 1u);

  // Освободили вход — груз выезжает ровно один раз.
  dest.slots[0] = nd::ItemStack{};
  REQUIRE(belts::underground_update(belt, belts::kTickSeconds, dest));
  REQUIRE_FALSE(belt.carrying);
  REQUIRE(belts::recount(dest).units == 5u);
  REQUIRE(dest.slots[0].def == 9);
  REQUIRE_FALSE(belts::underground_update(belt, belts::kTickSeconds, dest)); // пусто
}

TEST_CASE("industry_belts: add_underground validates segment geometry", "[industry_belts]") {
  belts::BeltSystem system(6);
  REQUIRE(system.add_segment(make_segment(2, 0, 0, 0)) == 0u); // конец (1,0)
  REQUIRE(system.add_segment(make_segment(2, 3, 0, 0)) == 1u); // вход (2,0) -> d=1
  REQUIRE(system.add_segment(make_segment(2, 6, 0, 0)) == 2u); // d=4
  REQUIRE(system.add_segment(make_segment(2, 7, 0, 0)) == 3u); // d=5: нельзя
  REQUIRE(system.add_segment(make_segment(2, 2, 1, 0)) == 4u); // не по оси
  REQUIRE(system.add_segment(make_segment(2, 3, 0, 0)) == 5u); // ещё один d=1

  REQUIRE(system.add_underground(0, 1));
  REQUIRE(system.underground_count() == 1u);
  REQUIRE(system.underground(0) != nullptr);
  REQUIRE(system.underground(1) == nullptr);

  REQUIRE(system.add_underground(0, 2));        // d=4
  REQUIRE_FALSE(system.add_underground(0, 3));  // d=5
  REQUIRE_FALSE(system.add_underground(0, 4));  // не по оси
  REQUIRE_FALSE(system.add_underground(0, 0));  // сам в себя
  REQUIRE_FALSE(system.add_underground(0, 99)); // вне диапазона
  REQUIRE(system.add_underground(0, 5));        // d=1
  REQUIRE(system.underground_count() == 3u);
}

TEST_CASE("industry_belts: underground transfers a stack between belts", "[industry_belts]") {
  belts::BeltSystem system(2);
  nd::BeltSegment source = make_segment(2, 0, 0, 0);
  source.slots[7] = belts::make_stack(11, 1, 4);
  REQUIRE(system.add_segment(source) == 0u);
  REQUIRE(system.add_segment(make_segment(1, 3, 0, 0)) == 1u);
  REQUIRE(system.add_underground(0, 1));

  const std::vector<std::uint32_t> before = fingerprint_all(system);
  REQUIRE(before.size() == 1u);

  for (int tick = 0; tick < 40; ++tick) {
    system.tick();
  }

  REQUIRE(system.stats().underground_deliveries == 1u);
  REQUIRE(belts::recount(*system.segment(0)).units == 0u);
  REQUIRE(belts::recount(*system.segment(1)).units == 4u);
  REQUIRE(fingerprint_all(system) == before);
}

TEST_CASE("industry_belts: underground merge into one collector loses and duplicates nothing",
          "[industry_belts]") {
  // Два источника (разной длины) едут по +x и выходят под землёй в один и тот
  // же сегмент-сборщик: входы (2,0) и (0,0), выход (3,0).
  belts::BeltSystem system(3);
  nd::BeltSegment a = make_segment(2, 0, 0, 0);
  a.slots[6] = item(1);
  a.slots[7] = item(2);
  nd::BeltSegment b = make_segment(1, -1, 0, 0);
  b.slots[2] = item(3);
  b.slots[3] = item(4);
  REQUIRE(system.add_segment(a) == 0u);
  REQUIRE(system.add_segment(b) == 1u);
  REQUIRE(system.add_segment(make_segment(2, 3, 0, 0)) == 2u);

  REQUIRE(system.add_underground(0, 2)); // d=1
  REQUIRE(system.add_underground(1, 2)); // d=3

  const std::vector<std::uint32_t> before = fingerprint_all(system);
  REQUIRE(before.size() == 4u);

  for (int tick = 0; tick < 400; ++tick) {
    system.tick();
  }

  REQUIRE(system.stats().underground_deliveries == 4u);
  REQUIRE(belts::recount(*system.segment(0)).units == 0u);
  REQUIRE(belts::recount(*system.segment(1)).units == 0u);
  REQUIRE(belts::recount(*system.segment(2)).units == 4u);
  REQUIRE(fingerprint_all(system) == before); // ни потерь, ни дублей
}

TEST_CASE("industry_belts: 20k stacks with underground links fit the tick budget",
          "[industry_belts]") {
  constexpr std::uint32_t kPairs = 100; // 100 подземных связей
  constexpr std::uint32_t kSegments = kPairs * 2;
  constexpr int kStacksPerSegment = 100; // 200 * 100 = 20 000
  constexpr std::uint32_t kStacks = kSegments * static_cast<std::uint32_t>(kStacksPerSegment);
  constexpr int kTicks = 200;

  belts::BeltSystem system(kSegments);
  std::uint64_t expected_units = 0;
  for (std::uint32_t pair = 0; pair < kPairs; ++pair) {
    const int y = static_cast<int>(pair) * 3;
    nd::BeltSegment source = make_segment(nd::BeltSegment::MAX_LEN, 0, y, 0);
    nd::BeltSegment dest =
        make_segment(nd::BeltSegment::MAX_LEN, nd::BeltSegment::MAX_LEN + 1, y, 0);
    // Заполняем концы лент, чтобы переносы шли с первых тиков; сборщик
    // заполняем с начала, оставляя вход (слот 0) свободным.
    for (int i = 0; i < kStacksPerSegment; ++i) {
      const std::uint8_t count = static_cast<std::uint8_t>(1 + (i % 5));
      const int source_slot = 128 - kStacksPerSegment + i;
      source.slots[static_cast<std::size_t>(source_slot)] =
          belts::make_stack(static_cast<nd::DefId>(1 + (i % 3)), 1, count);
      dest.slots[static_cast<std::size_t>(i)] =
          belts::make_stack(static_cast<nd::DefId>(1 + ((i + 1) % 3)), 1, count);
      expected_units += count;
      expected_units += count;
    }
    const std::uint32_t source_index = system.add_segment(source); // source && dest returns
    const std::uint32_t dest_index = system.add_segment(dest);
    REQUIRE(source_index == pair * 2);
    REQUIRE(dest_index == pair * 2 + 1);
    REQUIRE(system.add_underground(source_index, dest_index)); // d=1
  }
  REQUIRE(system.underground_count() == kPairs);

  system.recount();
  REQUIRE(system.stats().stacks == kStacks);
  REQUIRE(system.stats().units == expected_units);
  const std::vector<std::uint32_t> before = fingerprint_all(system);
  REQUIRE(before.size() == kStacks);

  for (int tick = 0; tick < 10; ++tick) { // прогрев
    system.tick();
  }

  std::vector<double> samples;
  samples.reserve(kTicks);
  for (int tick = 0; tick < kTicks; ++tick) {
    const Clock::time_point start = Clock::now();
    system.tick();
    samples.push_back(millis(Clock::now() - start));
  }

  std::sort(samples.begin(), samples.end());
  const std::size_t rank = (samples.size() * 95 + 99) / 100;
  const double p95_ms = samples[rank - 1];
  std::printf("industry_belts: 20k stacks, %u underground links, p95 tick = %.3f ms\n", kPairs,
              p95_ms);

#if defined(NDEBUG)
  constexpr double kP95BudgetMs = 5.0;
#else
  constexpr double kP95BudgetMs = 10.0; // Debug: без оптимизаций
#endif
  REQUIRE(p95_ms < kP95BudgetMs);

  REQUIRE(system.stats().underground_deliveries > 0u);
  REQUIRE(fingerprint_all(system) == before); // с грузом в пути — ни потерь, ни дублей
}
