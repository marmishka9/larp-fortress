// tests/industry/belts/test_belts.cpp — тесты задачи M6-BELT-01.
//
// Зона: tests/industry/belts/** (AGENTS.md §2).
//
// Покрытие:
//   * скорость: 8 слотов/с (2 тайла/с по 4 слота), фаза в [0, 1);
//   * пробка: предметы упираются в конец и стоят, ничего не теряется;
//   * предметы не перепрыгивают друг друга;
//   * вставка: 1 перенос/с, кулдаун, фильтр по item и по tag_mask;
//   * полный приёмник (лента и контейнер): переноса нет, потерь и дублей нет;
//   * merge двух лент и split на два выхода;
//   * 20k стеков на лентах: мультимножество предметов совпадает до и после,
//     p95 тика в бюджете (5 мс Release / 10 мс Debug);
//   * 1000 циклов «лента -> вставка -> лента -> обратно» без потерь и дублей.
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

nd::BeltSegment make_segment(int length, int x = 0, int y = 0) {
  nd::BeltSegment segment;
  segment.length = static_cast<std::uint8_t>(length);
  segment.direction = 0;
  segment.start = nd::Vec3i{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y), 0};
  return segment;
}

nd::ItemStack item(nd::DefId def, std::uint8_t count = 1) {
  return belts::make_stack(def, 1, count);
}

// Мультимножество (def, count) по всем слотам — прямое доказательство, что
// предметы не потерялись и не продублировались за прогон.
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

// Один непрерывный блок занятых слотов с ожидаемым числом стеков.
bool contiguous_block(const nd::BeltSegment& segment, std::uint32_t expected_stacks) {
  const int slots = belts::segment_slots(segment);
  int first = -1;
  int last = -1;
  std::uint32_t count = 0;
  for (int i = 0; i < slots; ++i) {
    if (!belts::occupied(segment.slots[static_cast<std::size_t>(i)])) {
      continue;
    }
    if (first < 0) {
      first = i;
    } else if (i != last + 1) {
      return false; // дыра внутри блока: предметы «перепрыгнули»
    }
    last = i;
    ++count;
  }
  return count == expected_stacks;
}

// Таблица тегов для теста: один def и до двух тегов.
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

double millis(Clock::duration duration) {
  return std::chrono::duration<double, std::milli>(duration).count();
}

} // namespace

TEST_CASE("industry_belts: belt advances 4 slots per tile at 2 tiles per second", "[industry_belts]") {
  REQUIRE(nd::BeltSegment::SLOTS_PER_TILE == 4);

  nd::BeltSegment segment = make_segment(4); // 16 слотов
  float phase = 0.0f;
  segment.slots[0] = item(1);

  // 0.25 с при 20 Гц: 0.25 * 8 = 2 слота.
  for (int i = 0; i < 5; ++i) {
    belts::advance(segment, phase, belts::kTickSeconds);
  }
  REQUIRE(belts::front_index(segment) == 2);
  REQUIRE(phase >= 0.0f);
  REQUIRE(phase < 1.0f);

  // Ещё 0.75 с: суммарно 1 с = 8 слотов = 2 тайла.
  for (int i = 0; i < 15; ++i) {
    belts::advance(segment, phase, belts::kTickSeconds);
  }
  REQUIRE(belts::front_index(segment) == 8);
  REQUIRE(belts::recount(segment).units == 1u);
}

TEST_CASE("industry_belts: items stop at the end and form a plug", "[industry_belts]") {
  nd::BeltSegment segment = make_segment(2); // 8 слотов
  for (int i = 0; i < 4; ++i) {
    segment.slots[static_cast<std::size_t>(i)] = item(static_cast<nd::DefId>(1 + i));
  }

  float phase = 0.0f;
  for (int i = 0; i < 100; ++i) {
    belts::advance(segment, phase, belts::kTickSeconds);
  }

  // Четыре предмета упакованы в 4..7, ничего не потеряно и не продублировано.
  REQUIRE(contiguous_block(segment, 4));
  REQUIRE(belts::front_index(segment) == 7);
  REQUIRE(belts::recount(segment).stacks == 4u);
  REQUIRE(belts::recount(segment).units == 4u);
  for (int i = 4; i < 8; ++i) {
    REQUIRE(belts::occupied(segment.slots[static_cast<std::size_t>(i)]));
  }

  // Дальше двигаться некуда: сдвига нет.
  const belts::ShiftResult blocked = belts::advance(segment, phase, belts::kTickSeconds);
  REQUIRE(blocked.moved_stacks == 0u);
  REQUIRE(blocked.stacks == 4u);
}

TEST_CASE("industry_belts: items never pass each other", "[industry_belts]") {
  nd::BeltSegment segment = make_segment(2); // 8 слотов
  segment.slots[0] = item(1);
  segment.slots[5] = item(2);

  float phase = 0.0f;
  belts::advance(segment, phase, 1.0f); // 8 слотов за раз

  // Передний упирается в конец (7), задний встаёт за ним (6): порядок цел.
  REQUIRE(segment.slots[7].def == 2);
  REQUIRE(segment.slots[6].def == 1);
  REQUIRE_FALSE(belts::occupied(segment.slots[5]));
  REQUIRE(belts::recount(segment).units == 2u);
}

TEST_CASE("industry_belts: inserter transfers one stack per second", "[industry_belts]") {
  nd::BeltSegment from = make_segment(2);
  nd::BeltSegment to = make_segment(2);
  nd::Inserter inserter;

  from.slots[0] = item(5);
  REQUIRE(belts::inserter_update(inserter, 0.0f, from, to, nullptr, nullptr));
  REQUIRE(belts::recount(from).units == 0u);
  REQUIRE(belts::recount(to).units == 1u);
  REQUIRE(to.slots[0].def == 5);
  REQUIRE(inserter.cooldown == belts::kTransferSeconds);

  // Кулдаун 1 с: полсекунды мало, ещё полсекунды — готов.
  REQUIRE_FALSE(belts::inserter_tick(inserter, 0.5f));
  REQUIRE(belts::inserter_tick(inserter, 0.5f));

  // Ровно 10 переносов за 10 с при непрерывной подпитке источника и
  // потребителе на конце приёмника (иначе приёмник просто заполнится).
  nd::Inserter paced;
  nd::BeltSegment source = make_segment(2);
  nd::BeltSegment sink = make_segment(2);
  float source_phase = 0.0f;
  float sink_phase = 0.0f;
  std::uint32_t transfers = 0;
  nd::ItemStack drained;
  for (int tick = 0; tick < 200; ++tick) {
    belts::advance(source, source_phase, belts::kTickSeconds);
    belts::advance(sink, sink_phase, belts::kTickSeconds);
    belts::insert_front(source, item(6)); // подпитка; если вход занят — ждём
    if (belts::inserter_update(paced, belts::kTickSeconds, source, sink, nullptr, nullptr)) {
      ++transfers;
    }
    belts::take_front(sink, drained); // потребитель забирает предметы с конца
  }
  REQUIRE(transfers == 10u);
  // Через 19 тиков после десятого переноса кулдаун ещё идёт (середина цикла).
  REQUIRE(paced.cooldown > 0.0f);
}

TEST_CASE("industry_belts: inserter filters by item and by tag mask", "[industry_belts]") {
  nd::BeltSegment from = make_segment(2);
  from.slots[6] = item(1);
  from.slots[7] = item(2);

  // Фильтр по item: проходит только def 2 (он ближе к концу ленты).
  nd::BeltSegment to_second = make_segment(2);
  nd::Inserter by_item;
  by_item.filter_item = 2;
  REQUIRE(belts::inserter_update(by_item, 0.0f, from, to_second, nullptr, nullptr));
  REQUIRE(to_second.slots[0].def == 2);
  REQUIRE(belts::recount(from).stacks == 1u);

  // Остался def 1 — его забирает вставка с фильтром на него.
  nd::BeltSegment to_first = make_segment(2);
  nd::Inserter first_only;
  first_only.filter_item = 1;
  REQUIRE(belts::inserter_update(first_only, 0.0f, from, to_first, nullptr, nullptr));
  REQUIRE(to_first.slots[0].def == 1);
  REQUIRE(belts::recount(from).units == 0u);
  REQUIRE(belts::recount(to_first).units + belts::recount(to_second).units == 2u);

  // Фильтр по тегу: тег 3 в маске пропускает, тег 4 — нет.
  TagTable table;
  table.item = 7;
  table.tags[0] = 3;
  table.tags[1] = 9;
  table.count = 2;

  nd::BeltSegment tagged_from = make_segment(2);
  tagged_from.slots[0] = item(7);
  nd::BeltSegment tagged_to = make_segment(2);
  nd::Inserter by_tag;
  by_tag.tag_mask = 1ull << 3;
  REQUIRE(belts::inserter_update(by_tag, 0.0f, tagged_from, tagged_to, tag_matcher, &table));
  REQUIRE(belts::recount(tagged_to).units == 1u);

  nd::BeltSegment wrong_from = make_segment(2);
  wrong_from.slots[0] = item(7);
  nd::BeltSegment wrong_to = make_segment(2);
  nd::Inserter wrong_tag;
  wrong_tag.tag_mask = 1ull << 4; // такого тега у предмета нет
  REQUIRE_FALSE(
      belts::inserter_update(wrong_tag, 0.0f, wrong_from, wrong_to, tag_matcher, &table));
  REQUIRE(belts::recount(wrong_from).units == 1u);
  REQUIRE(belts::recount(wrong_to).units == 0u);

  // Маска без источника тегов не пропускает ничего.
  nd::BeltSegment no_ctx_from = make_segment(2);
  no_ctx_from.slots[0] = item(7);
  nd::BeltSegment no_ctx_to = make_segment(2);
  nd::Inserter no_ctx;
  no_ctx.tag_mask = 1ull << 3;
  REQUIRE_FALSE(belts::inserter_update(no_ctx, 0.0f, no_ctx_from, no_ctx_to, nullptr, nullptr));
  REQUIRE(belts::recount(no_ctx_from).units == 1u);
}

TEST_CASE("industry_belts: full destination blocks the inserter without loss", "[industry_belts]") {
  // Полная лента-приёмник: занят входной слот.
  nd::BeltSegment from = make_segment(2);
  from.slots[0] = item(3);
  nd::BeltSegment full = make_segment(2);
  for (int i = 0; i < 8; ++i) {
    full.slots[static_cast<std::size_t>(i)] = item(4);
  }

  nd::Inserter inserter;
  REQUIRE_FALSE(belts::inserter_update(inserter, 0.0f, from, full, nullptr, nullptr));
  REQUIRE(belts::recount(from).units == 1u); // предмет остался на источнике
  REQUIRE(belts::recount(full).units == 8u); // приёмник не изменился
  REQUIRE(inserter.cooldown == 0.0f);        // неудачная попытка не тратит цикл

  // Полный контейнер/станок: capacity исчерпана.
  std::vector<nd::ItemStack> buffer;
  buffer.push_back(item(4));
  buffer.push_back(item(4));
  nd::Inserter to_buffer;
  REQUIRE_FALSE(belts::inserter_update(to_buffer, 0.0f, from, buffer, 2, nullptr, nullptr));
  REQUIRE(buffer.size() == 2u);
  REQUIRE(belts::recount(from).units == 1u);

  // Как только место появилось — перенос проходит.
  REQUIRE(belts::inserter_update(to_buffer, 0.0f, from, buffer, 3, nullptr, nullptr));
  REQUIRE(buffer.size() == 3u);
  REQUIRE(belts::recount(from).units == 0u);
}

TEST_CASE("industry_belts: merge of two belts", "[industry_belts]") {
  belts::BeltSystem system(3);
  nd::BeltSegment a = make_segment(2);
  nd::BeltSegment b = make_segment(2);
  nd::BeltSegment c = make_segment(3);
  a.slots[7] = item(1);
  b.slots[7] = item(2);
  REQUIRE(system.add_segment(a) == 0u);
  REQUIRE(system.add_segment(b) == 1u);
  REQUIRE(system.add_segment(c) == 2u);
  REQUIRE(system.segment_count() == 3u);

  REQUIRE(system.add_link(0, 2));
  REQUIRE(system.add_link(1, 2));
  REQUIRE_FALSE(system.add_link(0, 0)); // сам в себя нельзя
  REQUIRE_FALSE(system.add_link(0, 9)); // вне диапазона
  REQUIRE(system.link_count() == 2u);

  system.recount();
  REQUIRE(system.stats().units == 2u);

  for (int tick = 0; tick < 10; ++tick) {
    system.tick();
  }

  REQUIRE(system.stats().transfers == 2u);
  REQUIRE(system.stats().units == 2u);
  REQUIRE(system.stats().stacks == 2u);
  REQUIRE(system.stats().ticks == 10u);
  REQUIRE(belts::recount(*system.segment(0)).units == 0u);
  REQUIRE(belts::recount(*system.segment(1)).units == 0u);
  REQUIRE(belts::recount(*system.segment(2)).stacks == 2u);
  REQUIRE(system.segment(7) == nullptr);
}

TEST_CASE("industry_belts: split rotates between two outputs", "[industry_belts]") {
  belts::BeltSystem system(3);
  nd::BeltSegment source = make_segment(2);
  source.slots[6] = item(1);
  source.slots[7] = item(2);
  REQUIRE(system.add_segment(source) == 0u);
  REQUIRE(system.add_segment(make_segment(2)) == 1u);
  REQUIRE(system.add_segment(make_segment(2)) == 2u);
  REQUIRE(system.add_link(0, 1));
  REQUIRE(system.add_link(0, 2));

  for (int tick = 0; tick < 20; ++tick) {
    system.tick();
  }

  REQUIRE(system.stats().transfers == 2u);
  REQUIRE(belts::recount(*system.segment(0)).units == 0u);
  REQUIRE(belts::recount(*system.segment(1)).units == 1u);
  REQUIRE(belts::recount(*system.segment(2)).units == 1u);
  REQUIRE(system.stats().units == 2u);
}

TEST_CASE("industry_belts: 20k stacks keep their multiset and fit the tick budget",
          "[industry_belts]") {
  constexpr std::uint32_t kSegments = 200;      // 200 * 32 тайла
  constexpr int kStacksPerSegment = 100;        // 200 * 100 = 20 000 стеков
  constexpr std::uint32_t kStacks = kSegments * static_cast<std::uint32_t>(kStacksPerSegment);
  constexpr int kTicks = 200;

  belts::BeltSystem system(kSegments);
  std::uint64_t expected_units = 0;
  for (std::uint32_t s = 0; s < kSegments; ++s) {
    nd::BeltSegment segment = make_segment(nd::BeltSegment::MAX_LEN, static_cast<int>(s % 16),
                                           static_cast<int>(s / 16));
    segment.direction = static_cast<std::uint8_t>(s % 4);
    for (int i = 0; i < kStacksPerSegment; ++i) {
      const std::uint8_t count = static_cast<std::uint8_t>(1 + (i % 5));
      segment.slots[static_cast<std::size_t>(i)] =
          belts::make_stack(static_cast<nd::DefId>(1 + (i % 3)), 1, count);
      expected_units += count;
    }
    REQUIRE(system.add_segment(segment) == s);
  }

  system.recount();
  REQUIRE(system.stats().stacks == kStacks);
  REQUIRE(system.stats().units == expected_units);

  std::vector<std::uint32_t> before;
  before.reserve(kStacks);
  for (std::uint32_t s = 0; s < kSegments; ++s) {
    const std::vector<std::uint32_t> keys = fingerprint(*system.segment(s));
    before.insert(before.end(), keys.begin(), keys.end());
  }
  std::sort(before.begin(), before.end());
  REQUIRE(before.size() == kStacks);

  // Прогрев (кеши, first-touch) в выборку не попадает.
  for (int tick = 0; tick < 10; ++tick) {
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
  const std::size_t rank = (samples.size() * 95 + 99) / 100; // ceil(0.95 * n)
  const double p95_ms = samples[rank - 1];
  std::printf("industry_belts: 20k stacks on belts, p95 tick = %.3f ms\n", p95_ms);

#if defined(NDEBUG)
  constexpr double kP95BudgetMs = 5.0;
#else
  constexpr double kP95BudgetMs = 10.0; // Debug: без оптимизаций
#endif
  REQUIRE(p95_ms < kP95BudgetMs);

  // Мультимножество предметов не изменилось: ни потерь, ни дублей.
  std::vector<std::uint32_t> after;
  after.reserve(kStacks);
  for (std::uint32_t s = 0; s < kSegments; ++s) {
    const std::vector<std::uint32_t> keys = fingerprint(*system.segment(s));
    after.insert(after.end(), keys.begin(), keys.end());
    REQUIRE(contiguous_block(*system.segment(s), static_cast<std::uint32_t>(kStacksPerSegment)));
  }
  std::sort(after.begin(), after.end());
  REQUIRE(after == before);
  REQUIRE(system.stats().stacks == kStacks);
  REQUIRE(system.stats().units == expected_units);
}

TEST_CASE("industry_belts: 1000 inserter cycles neither lose nor duplicate items",
          "[industry_belts]") {
  constexpr int kCycles = 1000;

  nd::BeltSegment a = make_segment(2);
  nd::BeltSegment b = make_segment(2);
  a.slots[0] = item(9, 7);
  std::uint64_t units = belts::recount(a).units;
  REQUIRE(units == 7u);

  nd::Inserter inserter;
  float phase_a = 0.0f;
  float phase_b = 0.0f;

  for (int cycle = 0; cycle < kCycles; ++cycle) {
    bool moved = false;
    for (int tick = 0; tick < 40 && !moved; ++tick) {
      belts::advance(a, phase_a, belts::kTickSeconds);
      belts::advance(b, phase_b, belts::kTickSeconds);
      moved = belts::inserter_update(inserter, belts::kTickSeconds, a, b, nullptr, nullptr);
    }
    REQUIRE(moved);
    REQUIRE(belts::recount(a).units == 0u);
    REQUIRE(belts::recount(b).units == units);

    // Замкнутый цикл: забираем из b и возвращаем в a. Если бы перенос терял
    // или дублировал предмет, сумма перестала бы совпадать уже на первых циклах.
    nd::ItemStack carried;
    REQUIRE(belts::take_front(b, carried));
    REQUIRE(carried.count == 7);
    REQUIRE(belts::insert_front(a, carried));
    REQUIRE(belts::recount(a).units + belts::recount(b).units == units);
    REQUIRE(belts::recount(a).stacks + belts::recount(b).stacks == 1u);
  }

  // Ни одного лишнего слота не появилось: на лентах ровно один стек.
  REQUIRE(belts::recount(a).units + belts::recount(b).units == units);
  REQUIRE(belts::recount(a).stacks + belts::recount(b).stacks == 1u);
}
