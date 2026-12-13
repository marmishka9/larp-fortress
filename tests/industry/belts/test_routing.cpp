// tests/industry/belts/test_routing.cpp — тесты задачи M6-BELT-02.
//
// Зона: tests/industry/belts/** (AGENTS.md §2).
//
// Покрытие маршрутов BeltSystem (фильтры, приоритеты, round-robin):
//   * валидация: from == to, индексы вне диапазона, priority вне 1..5;
//   * add_link == add_route без фильтра с приоритетом 3 (route_count);
//   * фильтр по item: каждый предмет уходит на свой выход;
//   * предмет без подходящего маршрута остаётся на источнике (пробка);
//   * приоритет: маршрут 1 предпочитается маршруту 3;
//   * полный приоритетный выход -> fallback на следующий подходящий;
//   * выключенный маршрут (set_route_enabled) не участвует;
//   * round-robin внутри одной полосы приоритета;
//   * фильтр по tag_mask через TagMatcher; без matcher маска не проходит;
//   * clear_routes убирает все маршруты;
//   * merge + split: ни потерь, ни дублей;
//   * 20k стеков с маршрутами в бюджете тика (5 мс Release / 10 мс Debug).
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

nd::BeltSegment make_segment(int length) {
  nd::BeltSegment segment;
  segment.length = static_cast<std::uint8_t>(length);
  segment.direction = 0;
  return segment;
}

nd::ItemStack item(nd::DefId def, std::uint8_t count = 1) {
  return belts::make_stack(def, 1, count);
}

// Мультимножество (def, count) по всем слотам: доказательство «ни потерь, ни
// дублей» за прогон.
std::vector<std::uint32_t> fingerprint(const nd::BeltSegment& segment) {
  std::vector<std::uint32_t> keys;
  const int slots = belts::segment_slots(segment);
  for (int i = 0; i < slots; ++i) {
    const nd::ItemStack& stack = segment.slots[static_cast<std::size_t>(i)];
    if (!belts::occupied(stack)) {
      continue;
    }
    keys.push_back((static_cast<std::uint32_t>(stack.def) << 16) |
                   static_cast<std::uint32_t>(stack.count));
  }
  std::sort(keys.begin(), keys.end());
  return keys;
}

std::vector<std::uint32_t> fingerprint_all(const belts::BeltSystem& system) {
  std::vector<std::uint32_t> keys;
  for (std::uint32_t s = 0; s < system.segment_count(); ++s) {
    const std::vector<std::uint32_t> local = fingerprint(*system.segment(s));
    keys.insert(keys.end(), local.begin(), local.end());
  }
  std::sort(keys.begin(), keys.end());
  return keys;
}

void fill(nd::BeltSegment& segment, nd::DefId def) {
  const int slots = belts::segment_slots(segment);
  for (int i = 0; i < slots; ++i) {
    segment.slots[static_cast<std::size_t>(i)] = item(def);
  }
}

double millis(Clock::duration duration) {
  return std::chrono::duration<double, std::milli>(duration).count();
}

// Таблица тегов для теста: один def и до двух тегов (как в test_belts.cpp).
struct TagTable {
  nd::DefId item = 0;
  std::uint16_t tags[2] = {0, 0};
  int count = 0;
};

bool tag_matcher(void* context, nd::DefId item_id, std::uint64_t mask) {
  const TagTable& table = *static_cast<const TagTable*>(context);
  if (table.item != item_id) {
    return false;
  }
  for (int i = 0; i < table.count; ++i) {
    const std::uint16_t tag = table.tags[i];
    if (tag < 64 && ((mask >> tag) & 1ull) != 0ull) {
      return true;
    }
  }
  return false;
}

} // namespace

TEST_CASE("industry_belts: routes validate range, self-links and priority", "[industry_belts]") {
  belts::BeltSystem system(4);
  for (int i = 0; i < 3; ++i) {
    REQUIRE(system.add_segment(make_segment(2)) == static_cast<std::uint32_t>(i));
  }
  REQUIRE(system.route_count() == 0u);

  REQUIRE(system.add_route(0, 1));
  REQUIRE(system.route_count() == 1u);
  REQUIRE(system.link_count() == 1u); // link_count — это же число маршрутов

  REQUIRE_FALSE(system.add_route(0, 0));                        // сам в себя нельзя
  REQUIRE_FALSE(system.add_route(0, 9));                        // выход вне диапазона
  REQUIRE_FALSE(system.add_route(9, 1));                        // источник вне диапазона
  REQUIRE_FALSE(system.add_route(0, 1, nd::kInvalidDef, 0, 0)); // приоритет 0
  REQUIRE_FALSE(system.add_route(0, 1, nd::kInvalidDef, 0, 6)); // приоритет 6
  REQUIRE(system.add_route(0, 1, nd::kInvalidDef, 0, 1));
  REQUIRE(system.add_route(0, 1, nd::kInvalidDef, 0, 5));
  REQUIRE(system.route_count() == 3u);

  // add_link — маршрут без фильтра с приоритетом 3 по умолчанию.
  REQUIRE(system.add_link(1, 2));
  REQUIRE(system.route_count() == 4u);
  REQUIRE_FALSE(system.add_link(2, 2));

  REQUIRE(system.set_route_enabled(0, 1, false));
  REQUIRE_FALSE(system.set_route_enabled(0, 7, false)); // такого маршрута нет
  REQUIRE(system.set_route_enabled(0, 1, true));

  system.clear_routes();
  REQUIRE(system.route_count() == 0u);
  REQUIRE(system.link_count() == 0u);
  REQUIRE_FALSE(system.set_route_enabled(0, 1, false));
}

TEST_CASE("industry_belts: filtered routes send each item to its own output", "[industry_belts]") {
  belts::BeltSystem system(3);
  nd::BeltSegment source = make_segment(2); // 8 слотов
  source.slots[7] = item(1);                // впереди def 1
  source.slots[6] = item(2);
  source.slots[5] = item(3); // маршрута для def 3 нет
  REQUIRE(system.add_segment(source) == 0u);
  REQUIRE(system.add_segment(make_segment(2)) == 1u);
  REQUIRE(system.add_segment(make_segment(2)) == 2u);

  REQUIRE(system.add_route(0, 1, 1, 0, 1)); // только def 1
  REQUIRE(system.add_route(0, 2, 2, 0, 1)); // только def 2
  REQUIRE(system.route_count() == 2u);

  for (int tick = 0; tick < 60; ++tick) {
    system.tick();
  }

  nd::ItemStack to_first;
  nd::ItemStack to_second;
  REQUIRE(belts::front_stack(*system.segment(1), to_first));
  REQUIRE(belts::front_stack(*system.segment(2), to_second));
  REQUIRE(to_first.def == 1);
  REQUIRE(to_second.def == 2);

  // def 3 не подходит ни одному фильтру: предмет остался на источнике и
  // стоит у конца ленты. Потерь нет.
  REQUIRE(belts::recount(*system.segment(0)).units == 1u);
  REQUIRE(system.segment(0)->slots[7].def == 3);
  REQUIRE(system.stats().transfers == 2u);
  REQUIRE(system.stats().units == 3u);
}

TEST_CASE("industry_belts: higher priority route wins over lower one", "[industry_belts]") {
  belts::BeltSystem system(3);
  nd::BeltSegment source = make_segment(2);
  source.slots[7] = item(5);
  REQUIRE(system.add_segment(source) == 0u);
  REQUIRE(system.add_segment(make_segment(2)) == 1u);
  REQUIRE(system.add_segment(make_segment(2)) == 2u);

  REQUIRE(system.add_route(0, 2, nd::kInvalidDef, 0, 3)); // низший
  REQUIRE(system.add_route(0, 1, nd::kInvalidDef, 0, 1)); // высший, добавлен позже
  system.tick();

  // Порядок добавления не должен перебивать приоритет.
  REQUIRE(belts::recount(*system.segment(1)).units == 1u);
  REQUIRE(belts::recount(*system.segment(2)).units == 0u);
  REQUIRE(system.stats().transfers == 1u);
}

TEST_CASE("industry_belts: full priority output falls back to the next route", "[industry_belts]") {
  belts::BeltSystem system(3);
  nd::BeltSegment source = make_segment(2);
  source.slots[7] = item(5);
  nd::BeltSegment high = make_segment(2);
  fill(high, 9); // вход приоритетного выхода занят
  REQUIRE(system.add_segment(source) == 0u);
  REQUIRE(system.add_segment(high) == 1u);
  REQUIRE(system.add_segment(make_segment(2)) == 2u);

  REQUIRE(system.add_route(0, 1, nd::kInvalidDef, 0, 1));
  REQUIRE(system.add_route(0, 2, nd::kInvalidDef, 0, 3));

  system.tick();

  REQUIRE(belts::recount(*system.segment(1)).units == 8u); // не изменился
  REQUIRE(belts::recount(*system.segment(2)).units == 1u); // fallback сработал
  REQUIRE(belts::recount(*system.segment(0)).units == 0u);
  REQUIRE(system.stats().transfers == 1u);
}

TEST_CASE("industry_belts: disabled route is skipped, enabled works again", "[industry_belts]") {
  belts::BeltSystem system(3);
  nd::BeltSegment source = make_segment(2);
  source.slots[7] = item(5);
  REQUIRE(system.add_segment(source) == 0u);
  REQUIRE(system.add_segment(make_segment(2)) == 1u);
  REQUIRE(system.add_segment(make_segment(2)) == 2u);
  REQUIRE(system.add_route(0, 1, nd::kInvalidDef, 0, 1));
  REQUIRE(system.add_route(0, 2, nd::kInvalidDef, 0, 3));

  REQUIRE(system.set_route_enabled(0, 1, false));
  system.tick();
  REQUIRE(belts::recount(*system.segment(1)).units == 0u);
  REQUIRE(belts::recount(*system.segment(2)).units == 1u);

  // Выключаем и второй маршрут: предмет остаётся на источнике.
  REQUIRE(system.set_route_enabled(0, 2, false));
  system.segment(0)->slots[7] = item(6);
  for (int tick = 0; tick < 20; ++tick) {
    system.tick();
  }
  REQUIRE(belts::recount(*system.segment(0)).units == 1u);
  REQUIRE(system.stats().transfers == 1u);

  // Включаем приоритетный обратно — предмет снова уезжает на выход 1.
  REQUIRE(system.set_route_enabled(0, 1, true));
  for (int tick = 0; tick < 40; ++tick) {
    system.tick();
  }
  REQUIRE(belts::recount(*system.segment(0)).units == 0u);
  REQUIRE(belts::recount(*system.segment(1)).units == 1u);
  REQUIRE(system.stats().transfers == 2u);
}

TEST_CASE("industry_belts: routes of one priority share round-robin", "[industry_belts]") {
  belts::BeltSystem system(3);
  nd::BeltSegment source = make_segment(2);
  source.slots[6] = item(1);
  source.slots[7] = item(2);
  REQUIRE(system.add_segment(source) == 0u);
  REQUIRE(system.add_segment(make_segment(2)) == 1u);
  REQUIRE(system.add_segment(make_segment(2)) == 2u);
  REQUIRE(system.add_route(0, 1, nd::kInvalidDef, 0, 1));
  REQUIRE(system.add_route(0, 2, nd::kInvalidDef, 0, 1));

  for (int tick = 0; tick < 20; ++tick) {
    system.tick();
  }

  REQUIRE(system.stats().transfers == 2u);
  REQUIRE(belts::recount(*system.segment(1)).units == 1u);
  REQUIRE(belts::recount(*system.segment(2)).units == 1u);
  REQUIRE(belts::recount(*system.segment(0)).units == 0u);
}

TEST_CASE("industry_belts: route tag mask needs a tag matcher", "[industry_belts]") {
  TagTable table;
  table.item = 7;
  table.tags[0] = 3;
  table.tags[1] = 9;
  table.count = 2;

  belts::BeltSystem system(2);
  nd::BeltSegment source = make_segment(2);
  source.slots[7] = item(7);
  REQUIRE(system.add_segment(source) == 0u);
  REQUIRE(system.add_segment(make_segment(2)) == 1u);
  REQUIRE(system.add_route(0, 1, nd::kInvalidDef, 1ull << 3, 3));

  // Маска без matcher не пропускает ничего — как у вставки.
  system.tick();
  REQUIRE(belts::recount(*system.segment(1)).units == 0u);
  REQUIRE(belts::recount(*system.segment(0)).units == 1u);

  system.set_tag_matcher(tag_matcher, &table);
  system.tick();
  REQUIRE(belts::recount(*system.segment(1)).units == 1u);
  REQUIRE(system.stats().transfers == 1u);

  // Другая маска (тег 4) не подходит: предмет остаётся на ленте.
  belts::BeltSystem wrong(2);
  nd::BeltSegment wrong_source = make_segment(2);
  wrong_source.slots[7] = item(7);
  REQUIRE(wrong.add_segment(wrong_source) == 0u);
  REQUIRE(wrong.add_segment(make_segment(2)) == 1u);
  REQUIRE(wrong.add_route(0, 1, nd::kInvalidDef, 1ull << 4, 3));
  wrong.set_tag_matcher(tag_matcher, &table);
  for (int tick = 0; tick < 10; ++tick) {
    wrong.tick();
  }
  REQUIRE(belts::recount(*wrong.segment(1)).units == 0u);
  REQUIRE(wrong.stats().transfers == 0u);
}

TEST_CASE("industry_belts: clear_routes stops all transfers but keeps items", "[industry_belts]") {
  belts::BeltSystem system(2);
  nd::BeltSegment source = make_segment(2);
  source.slots[6] = item(4);
  source.slots[7] = item(4);
  REQUIRE(system.add_segment(source) == 0u);
  REQUIRE(system.add_segment(make_segment(2)) == 1u);
  REQUIRE(system.add_route(0, 1));
  system.clear_routes();
  REQUIRE(system.route_count() == 0u);

  for (int tick = 0; tick < 50; ++tick) {
    system.tick();
  }
  REQUIRE(system.stats().transfers == 0u);
  REQUIRE(belts::recount(*system.segment(0)).units == 2u);
  REQUIRE(belts::recount(*system.segment(1)).units == 0u);
}

TEST_CASE("industry_belts: merge into a collector then split without loss or duplicates",
          "[industry_belts]") {
  // 0,1 -> 2 (merge), 2 -> 3,4 (split).
  belts::BeltSystem system(5);
  nd::BeltSegment a = make_segment(1);
  a.slots[0] = item(1);
  a.slots[1] = item(2);
  nd::BeltSegment b = make_segment(1);
  b.slots[2] = item(3);
  b.slots[3] = item(4);
  REQUIRE(system.add_segment(a) == 0u);
  REQUIRE(system.add_segment(b) == 1u);
  REQUIRE(system.add_segment(make_segment(1)) == 2u);
  REQUIRE(system.add_segment(make_segment(1)) == 3u);
  REQUIRE(system.add_segment(make_segment(1)) == 4u);

  const std::vector<std::uint32_t> before = fingerprint_all(system);
  REQUIRE(before.size() == 4u);

  REQUIRE(system.add_route(0, 2, nd::kInvalidDef, 0, 1));
  REQUIRE(system.add_route(1, 2, nd::kInvalidDef, 0, 2));
  REQUIRE(system.add_route(2, 3, nd::kInvalidDef, 0, 1));
  REQUIRE(system.add_route(2, 4, nd::kInvalidDef, 0, 1));

  for (int tick = 0; tick < 400; ++tick) {
    system.tick();
  }

  const std::vector<std::uint32_t> after = fingerprint_all(system);
  REQUIRE(after == before);
  REQUIRE(system.stats().units == 4u);
  REQUIRE(system.stats().stacks == 4u);
  REQUIRE(belts::recount(*system.segment(0)).units == 0u);
  REQUIRE(belts::recount(*system.segment(1)).units == 0u);
  REQUIRE(belts::recount(*system.segment(2)).units == 0u);
  // Все четыре предмета дошли до двух выходов split-а (сколько на какой —
  // решает round-robin и занятость входов, поэтому проверяется сумма).
  REQUIRE(belts::recount(*system.segment(3)).units + belts::recount(*system.segment(4)).units ==
          4u);
  // Каждый предмет переехал ровно дважды: в сборщик и из него.
  REQUIRE(system.stats().transfers == 8u);
}

TEST_CASE("industry_belts: 20k stacks routed between belts fit the tick budget",
          "[industry_belts]") {
  constexpr std::uint32_t kSegments = 200; // 100 пар источник -> приёмник
  constexpr int kStacksPerSegment = 100;   // 200 * 100 = 20 000 стеков
  constexpr std::uint32_t kStacks = kSegments * static_cast<std::uint32_t>(kStacksPerSegment);
  constexpr int kTicks = 200;

  belts::BeltSystem system(kSegments);
  std::uint64_t expected_units = 0;
  for (std::uint32_t s = 0; s < kSegments; ++s) {
    nd::BeltSegment segment = make_segment(nd::BeltSegment::MAX_LEN);
    segment.direction = static_cast<std::uint8_t>(s % 4);
    for (int i = 0; i < kStacksPerSegment; ++i) {
      const std::uint8_t count = static_cast<std::uint8_t>(1 + (i % 5));
      segment.slots[static_cast<std::size_t>(i)] =
          belts::make_stack(static_cast<nd::DefId>(1 + (i % 3)), 1, count);
      expected_units += count;
    }
    REQUIRE(system.add_segment(segment) == s);
  }

  // Маршруты чётный -> нечётный: половина без фильтра (приоритет 3),
  // половина с фильтром def 1 (приоритет 2) и fallback-маршрутом (4).
  std::uint32_t routes = 0;
  for (std::uint32_t pair = 0; pair < kSegments / 2; ++pair) {
    const std::uint32_t from = pair * 2;
    const std::uint32_t to = from + 1;
    if ((pair % 2) == 0) {
      REQUIRE(system.add_route(from, to));
      ++routes;
    } else {
      REQUIRE(system.add_route(from, to, 1, 0, 2));
      REQUIRE(system.add_route(from, to, nd::kInvalidDef, 0, 4));
      routes += 2;
    }
  }
  REQUIRE(system.route_count() == routes);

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
  std::printf("industry_belts: 20k stacks, %u routes, p95 tick = %.3f ms\n", routes, p95_ms);

#if defined(NDEBUG)
  constexpr double kP95BudgetMs = 5.0;
#else
  constexpr double kP95BudgetMs = 10.0; // Debug: без оптимизаций
#endif
  REQUIRE(p95_ms < kP95BudgetMs);

  // Переносы действительно были и ничего не потерялось.
  REQUIRE(system.stats().transfers > 0u);
  const std::vector<std::uint32_t> after = fingerprint_all(system);
  REQUIRE(after == before);
  REQUIRE(system.stats().stacks == kStacks);
  REQUIRE(system.stats().units == expected_units);
}
