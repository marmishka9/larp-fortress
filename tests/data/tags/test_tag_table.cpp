// tests/data/tags/test_tag_table.cpp — TagTable (M2-TAGS-01).
//
// Зона: tests/data/tags/** (AGENTS.md §2).
//
// Проверяем:
//   * 10k тегов: intern идемпотентен, find/name дают round-trip;
//   * TagId 0 не выдаётся, пустой тег отклоняется;
//   * id в порядке первого интерна, повторный прогон с тем же набором даёт
//     те же id;
//   * sorted_ids() — детерминированный порядок по key независимо от порядка
//     интерна и сбрасывается новым intern();
//   * clear() не оставляет «хвостов»: размер 0, старые id/указатели мертвы,
//     повторная сборка снова начинается с id 1 (логическая проверка утечек).

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

#include "tag_table.hpp"

namespace {

constexpr std::size_t kTagCount = 10000;

std::string make_key(std::size_t index) {
  return "tag:" + std::to_string(index);
}

std::vector<std::string> make_keys(std::size_t count) {
  std::vector<std::string> keys;
  keys.reserve(count);
  for (std::size_t i = 0; i < count; ++i) {
    keys.push_back(make_key(i));
  }
  return keys;
}

std::vector<nd::TagId> intern_all(nd::data::TagTable& table, const std::vector<std::string>& keys) {
  std::vector<nd::TagId> ids;
  ids.reserve(keys.size());
  for (const std::string& key : keys) {
    ids.push_back(table.intern(key));
  }
  return ids;
}

std::vector<std::string> sorted_names(const nd::data::TagTable& table) {
  std::vector<std::string> names;
  names.reserve(table.sorted_ids().size());
  for (const nd::TagId id : table.sorted_ids()) {
    const std::string* name = table.name(id);
    if (name != nullptr) {
      names.push_back(*name);
    }
  }
  return names;
}

} // namespace

TEST_CASE("data_tags: 10k тегов интернируются идемпотентно", "[data_tags]") {
  nd::data::TagTable table;
  const std::vector<std::string> keys = make_keys(kTagCount);
  const std::vector<nd::TagId> ids = intern_all(table, keys);

  REQUIRE(table.size() == kTagCount);

  for (std::size_t i = 0; i < keys.size(); ++i) {
    // id идут в порядке первого интерна, начиная с 1.
    REQUIRE(ids[i] == static_cast<nd::TagId>(i + 1));

    // Повторный intern — тот же id, find — тот же id, name — та же строка.
    CHECK(table.intern(keys[i]) == ids[i]);
    CHECK(table.find(keys[i]) == ids[i]);

    const std::string* name = table.name(ids[i]);
    REQUIRE(name != nullptr);
    CHECK(*name == keys[i]);
  }

  // Неизвестные ключи и id не создаются.
  CHECK(table.find("tag:no_such_tag") == nd::data::TagTable::kNoTag);
  CHECK(table.name(static_cast<nd::TagId>(kTagCount + 1)) == nullptr);
}

TEST_CASE("data_tags: id 0 не выдаётся, пустой тег отклоняется", "[data_tags]") {
  nd::data::TagTable table;

  CHECK(table.intern("") == nd::data::TagTable::kNoTag);
  CHECK(table.find("") == nd::data::TagTable::kNoTag);
  CHECK(table.name(nd::data::TagTable::kNoTag) == nullptr);
  CHECK(table.size() == 0u);

  const nd::TagId first = table.intern("tag:first");
  CHECK(first == static_cast<nd::TagId>(1));
  CHECK(table.intern("") == nd::data::TagTable::kNoTag);
  CHECK(table.find("") == nd::data::TagTable::kNoTag);

  // Пустой тег ничего не добавил и не сдвинул id.
  CHECK(table.size() == 1u);
  CHECK(table.name(nd::data::TagTable::kNoTag) == nullptr);
  CHECK(table.name(static_cast<nd::TagId>(2)) == nullptr);
  CHECK(table.intern("tag:first") == first);
}

TEST_CASE("data_tags: повторный прогон с тем же набором даёт те же id", "[data_tags]") {
  constexpr std::size_t kCount = 512;
  const std::vector<std::string> keys = make_keys(kCount);

  nd::data::TagTable first;
  nd::data::TagTable second;
  const std::vector<nd::TagId> first_ids = intern_all(first, keys);
  const std::vector<nd::TagId> second_ids = intern_all(second, keys);

  CHECK(first_ids == second_ids);
  CHECK(first.size() == second.size());

  // Другой порядок интерна даёт другие id, но канонический порядок по key
  // (sorted_ids) совпадает — финализация детерминирована.
  std::vector<std::string> reversed(keys.rbegin(), keys.rend());
  nd::data::TagTable shuffled;
  intern_all(shuffled, reversed);

  // Тот же набор в другом порядке: id привязаны к порядку интерна, поэтому
  // первый ключ прямого прогона получает другой id.
  CHECK(first.find(keys.front()) == static_cast<nd::TagId>(1));
  CHECK(shuffled.find(keys.front()) == static_cast<nd::TagId>(kCount));
  CHECK(shuffled.find(keys.back()) == static_cast<nd::TagId>(1));

  const std::vector<std::string> first_sorted = sorted_names(first);
  const std::vector<std::string> shuffled_sorted = sorted_names(shuffled);
  CHECK(first_sorted == shuffled_sorted);
  CHECK(std::is_sorted(first_sorted.begin(), first_sorted.end()));
  CHECK(first.sorted_ids().size() == first.size());
}

TEST_CASE("data_tags: finalize кэширует порядок и сбрасывается новым intern", "[data_tags]") {
  nd::data::TagTable table;
  CHECK(table.intern("tag:zeta") == static_cast<nd::TagId>(1));
  CHECK(table.intern("tag:alpha") == static_cast<nd::TagId>(2));
  CHECK(table.intern("tag:mu") == static_cast<nd::TagId>(3));

  table.finalize();
  const std::vector<std::string> before = sorted_names(table);
  REQUIRE(before.size() == 3u);
  CHECK(before[0] == "tag:alpha");
  CHECK(before[1] == "tag:mu");
  CHECK(before[2] == "tag:zeta");

  // Идемпотентность finalize().
  table.finalize();
  CHECK(sorted_names(table) == before);

  // Новый тег инвалидирует кэш порядка: beta встаёт между alpha и mu, id
  // существующих тегов не меняются.
  const nd::TagId beta = table.intern("tag:beta");
  CHECK(beta == static_cast<nd::TagId>(4));
  CHECK(table.intern("tag:alpha") == static_cast<nd::TagId>(2));

  const std::vector<std::string> after = sorted_names(table);
  REQUIRE(after.size() == 4u);
  CHECK(after[0] == "tag:alpha");
  CHECK(after[1] == "tag:beta");
  CHECK(after[2] == "tag:mu");
  CHECK(after[3] == "tag:zeta");
}

TEST_CASE("data_tags: 10k тегов без утечек после clear", "[data_tags]") {
  const std::vector<std::string> keys = make_keys(kTagCount);

  for (int round = 0; round < 3; ++round) {
    nd::data::TagTable table;
    const std::vector<nd::TagId> ids = intern_all(table, keys);

    REQUIRE(table.size() == kTagCount);
    REQUIRE(table.name(ids.front()) != nullptr);
    CHECK(*table.name(ids.front()) == keys.front());
    CHECK(table.find(keys.back()) == ids.back());

    table.clear();
    CHECK(table.size() == 0u);
    CHECK(table.find(keys.front()) == nd::data::TagTable::kNoTag);
    CHECK(table.find(keys.back()) == nd::data::TagTable::kNoTag);
    CHECK(table.name(ids.front()) == nullptr);
    CHECK(table.name(ids.back()) == nullptr);
    CHECK(table.sorted_ids().empty());

    // После clear таблица пуста: id снова начинаются с 1, «хвостов» нет.
    CHECK(table.intern(keys.front()) == static_cast<nd::TagId>(1));
    CHECK(table.size() == 1u);
    table.clear();
    CHECK(table.size() == 0u);
  }
}
