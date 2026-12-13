// tests/data/tags/test_tag_index.cpp — TagIndex (M2-TAGS-02).
//
// Зона: tests/data/tags/** (AGENTS.md §2).
//
// Проверяем:
//   * запрос по маске: бит N = TagId N, теги >= 64 в 64-битную маску не входят;
//   * запрос по категории (owners_with_tag) и обратный набор tags();
//   * обновление индекса: add/remove/set/clear_owner/clear не оставляют мусора
//     в обратных списках и корректно правят счётчики;
//   * 10k запросов по маске/категории укладываются в 2 мс (Debug-сборка,
//     best-of-3, чтобы не ловить шум загрузки CI).

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

#include "tag_index.hpp"
#include "tag_table.hpp"

namespace {

using nd::TagId;
using nd::data::TagIndex;

TagIndex::Mask bit(TagId tag) {
  return TagIndex::Mask{1} << tag;
}

std::vector<TagIndex::OwnerId> owners_with(const TagIndex& index, TagId tag) {
  const std::vector<TagIndex::OwnerId>& list = index.owners_with_tag(tag);
  return std::vector<TagIndex::OwnerId>(list.begin(), list.end());
}

} // namespace

TEST_CASE("data_tags: индекс отвечает по маске и категории", "[data_tags]") {
  TagIndex index;
  index.set_tags(1, {2, 5});
  index.set_tags(2, {3, 64, 70});
  index.set_tags(3, {1, 63});
  index.set_tags(4, {64});
  index.set_tags(0, {2, 5}); // owner 0 зарезервирован и игнорируется

  REQUIRE(index.owner_count() == 4u);
  // Уникальные теги: 1, 2, 3, 5, 63, 64, 70.
  CHECK(index.tag_count() == 7u);

  // Маска owner 1: биты 2 и 5; запрос по одному биту и по объединению.
  CHECK(index.mask(1) == (bit(2) | bit(5)));
  CHECK(index.matches(1, bit(2)));
  CHECK(index.matches(1, bit(5)));
  CHECK(index.matches(1, bit(2) | bit(3)));
  CHECK_FALSE(index.matches(1, bit(3)));
  CHECK_FALSE(index.matches(1, 0));
  CHECK_FALSE(index.matches(1, bit(0))); // TagId 0 — «нет тега»

  CHECK(index.matches(2, bit(3)));
  CHECK(index.matches(3, bit(1)));
  CHECK(index.matches(3, bit(63)));

  // Теги >= 64 индексируются по id, но в 64-битную маску не входят.
  CHECK(index.mask(4) == 0);
  CHECK(index.has_tag(4, 64));
  CHECK(index.has_tag(2, 70));
  CHECK_FALSE(index.matches(4, ~TagIndex::Mask{0}));

  // Запрос по категории: отсортированные списки, без TagId 0.
  CHECK(owners_with(index, 2) == std::vector<TagIndex::OwnerId>{1});
  CHECK(owners_with(index, 3) == std::vector<TagIndex::OwnerId>{2});
  CHECK(owners_with(index, 64) == (std::vector<TagIndex::OwnerId>{2, 4}));
  CHECK(owners_with(index, 63) == std::vector<TagIndex::OwnerId>{3});
  CHECK(owners_with(index, TagIndex::kNoTag).empty());
  CHECK(owners_with(index, 999).empty());
  CHECK(index.tags(1) == (std::vector<TagId>{2, 5}));
  CHECK(index.tags(0).empty());
  CHECK(index.tags(99).empty());

  // Запрос по маске возвращает каждого owner ровно один раз, по возрастанию.
  std::vector<TagIndex::OwnerId> out;
  index.query_mask(bit(2) | bit(3), out);
  CHECK(out == (std::vector<TagIndex::OwnerId>{1, 2}));

  index.set_tags(5, {2, 5}); // пересекается с owner 1 по двум тегам
  index.query_mask(bit(2) | bit(5), out);
  CHECK(out == (std::vector<TagIndex::OwnerId>{1, 5}));

  index.query_mask(bit(5), out);
  CHECK(out == (std::vector<TagIndex::OwnerId>{1, 5}));

  index.query_mask(0, out);
  CHECK(out.empty());

  // make_tag_mask/tag_mask_contains повторяют семантику маски.
  const TagId mask_tags[] = {2, 5, 64, 0};
  CHECK(nd::data::make_tag_mask(std::span<const TagId>(mask_tags, 4)) == (bit(2) | bit(5)));
  CHECK(nd::data::tag_mask_contains(bit(2), 2));
  CHECK_FALSE(nd::data::tag_mask_contains(bit(2), 3));
  CHECK_FALSE(nd::data::tag_mask_contains(bit(2), 64));
  CHECK_FALSE(nd::data::tag_mask_contains(bit(2), 0));
}

TEST_CASE("data_tags: индекс строится из TagId, выданных TagTable", "[data_tags]") {
  nd::data::TagTable table;
  const TagId metal = table.intern("tag:metal");
  const TagId sharp = table.intern("tag:sharp");
  const TagId food = table.intern("tag:food");
  REQUIRE(metal != nd::data::TagTable::kNoTag);
  REQUIRE(sharp != nd::data::TagTable::kNoTag);
  REQUIRE(food != nd::data::TagTable::kNoTag);

  TagIndex index;
  index.set_tags(10, {metal, sharp});
  index.set_tags(20, {food});

  CHECK(index.has_tag(10, metal));
  CHECK(index.has_tag(10, sharp));
  CHECK_FALSE(index.has_tag(10, food));
  CHECK(owners_with(index, metal) == std::vector<TagIndex::OwnerId>{10});
  CHECK(owners_with(index, food) == std::vector<TagIndex::OwnerId>{20});

  const TagId query[] = {metal, food};
  const TagIndex::Mask mask = nd::data::make_tag_mask(std::span<const TagId>(query, 2));
  CHECK(index.matches(10, mask));
  CHECK(index.matches(20, mask));

  std::vector<TagIndex::OwnerId> out;
  index.query_mask(mask, out);
  CHECK(out == (std::vector<TagIndex::OwnerId>{10, 20}));
}

TEST_CASE("data_tags: индекс обновляется add/remove/set/clear", "[data_tags]") {
  TagIndex index;
  index.set_tags(1, {1, 2});
  index.set_tags(2, {2, 3});
  REQUIRE(index.owner_count() == 2u);
  CHECK(owners_with(index, 2) == (std::vector<TagIndex::OwnerId>{1, 2}));

  // Добавление тега обновляет обе стороны.
  CHECK(index.add_tag(1, 4));
  CHECK_FALSE(index.add_tag(1, 4)); // тег уже есть — no-op
  CHECK_FALSE(index.add_tag(1, 0));
  CHECK_FALSE(index.add_tag(0, 1));
  CHECK(index.tags(1) == (std::vector<TagId>{1, 2, 4}));
  CHECK(index.matches(1, bit(4)));
  CHECK(owners_with(index, 4) == std::vector<TagIndex::OwnerId>{1});
  CHECK(index.owner_count() == 2u);

  // Удаление тега чистит обратный список, но не owner.
  CHECK(index.remove_tag(1, 2));
  CHECK_FALSE(index.remove_tag(1, 2));
  CHECK(index.tags(1) == (std::vector<TagId>{1, 4}));
  CHECK_FALSE(index.matches(1, bit(2)));
  CHECK(owners_with(index, 2) == std::vector<TagIndex::OwnerId>{2});
  CHECK(index.owner_count() == 2u);

  // set_tags заменяет набор и убирает старые связи.
  index.set_tags(1, {3});
  CHECK(index.tags(1) == std::vector<TagId>{3});
  CHECK(owners_with(index, 1).empty());
  CHECK(owners_with(index, 4).empty());
  CHECK(owners_with(index, 3) == (std::vector<TagIndex::OwnerId>{1, 2}));
  CHECK_FALSE(index.matches(1, bit(1)));

  // Дубликаты и kNoTag схлопываются.
  index.set_tags(1, {3, 3, 0});
  CHECK(index.tags(1) == std::vector<TagId>{3});

  // clear_owner чистит обратные списки и счётчики.
  index.clear_owner(2);
  CHECK(index.tags(2).empty());
  CHECK(owners_with(index, 3) == std::vector<TagIndex::OwnerId>{1});
  CHECK(index.owner_count() == 1u);

  // Повторное использование пустого слота.
  index.set_tags(2, {5});
  CHECK(owners_with(index, 5) == std::vector<TagIndex::OwnerId>{2});
  CHECK(index.owner_count() == 2u);

  index.clear();
  CHECK(index.empty());
  CHECK(index.owner_count() == 0u);
  CHECK(index.tag_count() == 0u);
  CHECK(owners_with(index, 5).empty());
  CHECK(index.tags(1).empty());
}

TEST_CASE("data_tags: 10k запросов по маске укладываются в 2 мс", "[data_tags]") {
  constexpr std::size_t kOwners = 10000;
  constexpr std::size_t kQueries = 10000;

  TagIndex index(kOwners);
  for (std::size_t i = 0; i < kOwners; ++i) {
    const TagId tags[2] = {
        static_cast<TagId>(1 + (i % 31)),
        static_cast<TagId>(32 + (i % 31)),
    };
    index.set_tags(static_cast<TagIndex::OwnerId>(i + 1), std::span<const TagId>(tags, 2));
  }
  REQUIRE(index.owner_count() == kOwners);

  std::size_t hits = 0;
  std::size_t category_hits = 0;
  double best_ms = 1e9;

  for (int round = 0; round < 3; ++round) {
    hits = 0;
    category_hits = 0;
    const auto start = std::chrono::steady_clock::now();
    for (std::size_t i = 0; i < kQueries; ++i) {
      const auto owner = static_cast<TagIndex::OwnerId>(1 + (i % kOwners));
      const TagId tag = static_cast<TagId>(1 + (i % 63));
      const TagIndex::Mask mask = TagIndex::Mask{1} << tag;
      hits += index.matches(owner, mask) ? 1u : 0u;
      category_hits += index.owners_with_tag(tag).size();
    }
    const auto stop = std::chrono::steady_clock::now();
    const double elapsed_ms = std::chrono::duration<double, std::milli>(stop - start).count();
    best_ms = std::min(best_ms, elapsed_ms);
  }

  CHECK(hits > 0u);
  CHECK(category_hits > 0u);
  CHECK(best_ms < 2.0);
}
