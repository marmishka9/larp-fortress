// tests/world/zones/test_zones.cpp — тесты задачи M4-ZONES-01.
//
// Зона: tests/world/zones/** (AGENTS.md §2). Покрытие:
//   * границы: объём, contains, пересечение, пустая/перевёрнутая граница,
//     расстояние до параллелепипеда;
//   * фильтры item/tag/category, их И/ИЛИ-семантика и kInvalidDef;
//   * вместимость: без ограничения, частичное заполнение, store() через реестр;
//   * резервы (M30-ZONES-02): reserve/release/commit, free_capacity и
//     find_best с учётом stored+reserved, безлимит и переполнение счётчиков;
//   * ранжирование: приоритет важнее расстояния, затем расстояние, затем id;
//     пустой фильтр/полная/выключенная зона пропускаются; пустой реестр;
//   * ленивая переиндексация после add/remove/update, remove/clear;
//   * ответ BVH совпадает с полным перебором на детерминированном наборе;
//   * одинаковые реестры отвечают одинаково, лишняя далёкая зона не меняет
//     ответ.

#include <cstddef>
#include <cstdint>
#include <limits>

#include "stockpile_zone.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

using nd::DefId;
using nd::ItemCategory;
using nd::TagId;
using nd::Vec3i;
using nd::zones::StockpileRegistry;
using nd::zones::StockpileZone;
using nd::zones::ZoneBounds;
using nd::zones::ZoneId;
using nd::zones::ZoneItem;

Vec3i v(int x, int y, int z) noexcept {
  return Vec3i{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
               static_cast<std::int16_t>(z)};
}

ZoneBounds box(Vec3i min, Vec3i max) noexcept {
  return ZoneBounds{min, max};
}

StockpileZone zone_with(ZoneBounds bounds, std::uint8_t priority) noexcept {
  StockpileZone zone;
  zone.bounds = bounds;
  zone.priority = priority;
  return zone;
}

ItemCategory category_of(std::uint32_t index) noexcept {
  switch (index % 3u) {
  case 0:
    return ItemCategory::Misc;
  case 1:
    return ItemCategory::Food;
  default:
    return ItemCategory::Weapon;
  }
}

// Полный перебор по всем зонам — эталон для проверки индекса.
ZoneId best_brute(const StockpileRegistry& registry, const ZoneItem& item, std::uint32_t quantity,
                  Vec3i from_pos) noexcept {
  ZoneId best = nd::zones::kInvalidZoneId;
  bool have_best = false;
  std::uint8_t best_priority = 0;
  std::uint64_t best_dist = 0;
  for (std::size_t i = 0; i < registry.size(); ++i) {
    const StockpileZone& zone = registry.zone_at(i);
    if (!zone.accepts(item, quantity)) {
      continue;
    }
    const std::uint64_t dist = nd::zones::zone_distance_sq(zone.bounds, from_pos);
    const ZoneId id = registry.id_at(i);
    bool better = !have_best;
    if (have_best) {
      if (zone.priority != best_priority) {
        better = zone.priority > best_priority;
      } else if (dist != best_dist) {
        better = dist < best_dist;
      } else {
        better = id < best;
      }
    }
    if (better) {
      best = id;
      best_priority = zone.priority;
      best_dist = dist;
      have_best = true;
    }
  }
  return best;
}

// Детерминированный ГПСЧ для набора зон и запросов (без зависимости от core).
struct Lcg {
  std::uint64_t state = 0;

  std::uint32_t next() noexcept {
    state = state * 6364136223846793005ull + 1442695040888963407ull;
    return static_cast<std::uint32_t>(state >> 33);
  }
  std::uint32_t below(std::uint32_t bound) noexcept {
    return next() % bound;
  }
  int range(int lo, int hi) noexcept {
    return lo + static_cast<int>(below(static_cast<std::uint32_t>(hi - lo + 1)));
  }
};

void build_sample(StockpileRegistry& registry) {
  Lcg rng{777};
  for (int i = 0; i < 50; ++i) {
    StockpileZone zone;
    const Vec3i min = v(rng.range(-30, 30), rng.range(-30, 30), rng.range(-2, 2));
    const Vec3i size = v(rng.range(0, 3), rng.range(0, 3), rng.range(0, 1));
    zone.bounds = box(min, v(min.x + size.x, min.y + size.y, min.z + size.z));
    zone.priority = static_cast<std::uint8_t>(rng.below(4));
    if (rng.below(3) == 0) {
      zone.capacity = static_cast<std::uint32_t>(rng.range(1, 30));
      zone.stored = static_cast<std::uint32_t>(rng.range(0, 20));
    }
    if (rng.below(4) == 0) {
      zone.filters.items = {2, 4};
    }
    if (rng.below(4) == 0) {
      zone.filters.categories = {ItemCategory::Food};
    }
    registry.add(zone);
  }
}

} // namespace

TEST_CASE("world_zones: bounds volume, contains, intersection and distance", "[world_zones]") {
  const ZoneBounds volume_box = ZoneBounds::from_corners(v(5, 5, 1), v(2, 1, 3));
  REQUIRE(volume_box.min.x == 2);
  REQUIRE(volume_box.min.y == 1);
  REQUIRE(volume_box.max.x == 5);
  REQUIRE(volume_box.max.y == 5);
  REQUIRE(volume_box.volume() == static_cast<std::uint64_t>(4 * 5 * 3));

  REQUIRE(volume_box.contains(v(2, 1, 1)));
  REQUIRE(volume_box.contains(v(5, 5, 3)));
  REQUIRE_FALSE(volume_box.contains(v(6, 1, 1)));
  REQUIRE_FALSE(volume_box.contains(v(1, 1, 1)));

  const ZoneBounds single = ZoneBounds::from_corners(v(7, 7, 7), v(7, 7, 7));
  REQUIRE_FALSE(single.empty());
  REQUIRE(single.volume() == 1u);

  ZoneBounds inverted{};
  inverted.min = v(2, 0, 0);
  inverted.max = v(1, 0, 0);
  REQUIRE(inverted.empty());
  REQUIRE(inverted.volume() == 0u);
  REQUIRE_FALSE(inverted.contains(v(1, 0, 0)));
  REQUIRE(nd::zones::zone_distance_sq(inverted, v(0, 0, 0)) == nd::zones::kZoneDistanceInf);
  REQUIRE_FALSE(inverted.intersects(single));

  REQUIRE(nd::zones::zone_distance_sq(volume_box, v(3, 3, 2)) == 0u);
  REQUIRE(nd::zones::zone_distance_sq(volume_box, v(6, 1, 1)) == 1u);
  REQUIRE(nd::zones::zone_distance_sq(volume_box, v(6, 6, 1)) == 2u);
  REQUIRE(nd::zones::zone_distance_sq(volume_box, v(7, 1, 1)) == 4u);

  REQUIRE(volume_box.intersects(ZoneBounds::from_corners(v(5, 5, 3), v(9, 9, 9))));
  REQUIRE_FALSE(volume_box.intersects(ZoneBounds::from_corners(v(6, 6, 4), v(9, 9, 9))));
  REQUIRE(single.intersects(single));

  StockpileRegistry registry;
  StockpileZone broken;
  broken.bounds = inverted;
  REQUIRE(registry.add(broken) == nd::zones::kInvalidZoneId);
  REQUIRE(registry.empty());
  REQUIRE(registry.total_volume() == 0u);
}

TEST_CASE("world_zones: filters by item, tag and category", "[world_zones]") {
  StockpileZone zone;
  zone.bounds = box(v(0, 0, 0), v(1, 1, 0));
  REQUIRE(zone.valid());
  REQUIRE(zone.accepts(nd::zones::make_item(5), 1));
  REQUIRE(zone.accepts(nd::zones::make_item(42, ItemCategory::Weapon), 1));

  zone.filters.items = {5, 7};
  REQUIRE(zone.accepts(nd::zones::make_item(5), 1));
  REQUIRE(zone.accepts(nd::zones::make_item(7), 1));
  REQUIRE_FALSE(zone.accepts(nd::zones::make_item(6), 1));
  REQUIRE_FALSE(zone.accepts(nd::zones::make_item(nd::kInvalidDef), 1));

  StockpileZone tag_zone;
  tag_zone.bounds = box(v(0, 0, 0), v(1, 1, 0));
  tag_zone.filters.tags = {3, 9};
  const TagId tags_hit[] = {11, 9};
  const TagId tags_miss[] = {11, 12};
  REQUIRE(tag_zone.accepts(ZoneItem{5, ItemCategory::Misc, tags_hit}, 1));
  REQUIRE_FALSE(tag_zone.accepts(ZoneItem{5, ItemCategory::Misc, tags_miss}, 1));
  REQUIRE_FALSE(tag_zone.accepts(ZoneItem{5, ItemCategory::Misc, {}}, 1));

  StockpileZone food_zone;
  food_zone.bounds = box(v(0, 0, 0), v(1, 1, 0));
  food_zone.filters.categories = {ItemCategory::Food};
  REQUIRE(food_zone.accepts(nd::zones::make_item(5, ItemCategory::Food), 1));
  REQUIRE_FALSE(food_zone.accepts(nd::zones::make_item(5, ItemCategory::Weapon), 1));

  StockpileZone and_zone;
  and_zone.bounds = box(v(0, 0, 0), v(1, 1, 0));
  and_zone.filters.items = {5};
  and_zone.filters.categories = {ItemCategory::Food};
  REQUIRE(and_zone.accepts(nd::zones::make_item(5, ItemCategory::Food), 1));
  REQUIRE_FALSE(and_zone.accepts(nd::zones::make_item(5, ItemCategory::Weapon), 1));
  REQUIRE_FALSE(and_zone.accepts(nd::zones::make_item(6, ItemCategory::Food), 1));

  StockpileZone disabled;
  disabled.bounds = box(v(0, 0, 0), v(1, 1, 0));
  disabled.enabled = false;
  REQUIRE_FALSE(disabled.accepts(nd::zones::make_item(5), 1));

  StockpileZone broken;
  broken.bounds.min = v(2, 0, 0);
  broken.bounds.max = v(1, 0, 0);
  REQUIRE_FALSE(broken.valid());
  REQUIRE_FALSE(broken.accepts(nd::zones::make_item(5), 1));
}

TEST_CASE("world_zones: capacity and store", "[world_zones]") {
  StockpileZone zone;
  zone.bounds = box(v(0, 0, 0), v(2, 2, 0));
  REQUIRE(zone.capacity == nd::zones::kUnlimitedCapacity);
  REQUIRE(zone.free_capacity() == std::numeric_limits<std::uint32_t>::max());
  REQUIRE(zone.has_room(1'000'000));

  zone.capacity = 10;
  REQUIRE(zone.free_capacity() == 10u);
  REQUIRE(zone.accepts(nd::zones::make_item(5), 10));
  REQUIRE_FALSE(zone.accepts(nd::zones::make_item(5), 11));
  REQUIRE(zone.accepts(nd::zones::make_item(5), 0));

  zone.stored = 7;
  REQUIRE(zone.free_capacity() == 3u);
  REQUIRE(zone.accepts(nd::zones::make_item(5), 3));
  REQUIRE_FALSE(zone.accepts(nd::zones::make_item(5), 4));

  zone.stored = 10;
  REQUIRE(zone.free_capacity() == 0u);
  REQUIRE_FALSE(zone.accepts(nd::zones::make_item(5), 1));

  StockpileRegistry registry;
  StockpileZone limited;
  limited.bounds = box(v(0, 0, 0), v(1, 1, 1));
  limited.capacity = 5;
  const ZoneId id = registry.add(limited);
  REQUIRE(id != nd::zones::kInvalidZoneId);
  REQUIRE(registry.store(id, 3));
  REQUIRE(registry.zone(id) != nullptr);
  REQUIRE(registry.zone(id)->stored == 3u);
  REQUIRE_FALSE(registry.store(id, 3));
  REQUIRE(registry.store(id, 2));
  REQUIRE_FALSE(registry.store(id, 1));
  REQUIRE_FALSE(registry.store(nd::zones::kInvalidZoneId, 1));
  REQUIRE_FALSE(registry.store(static_cast<ZoneId>(id + 100), 1));
}

TEST_CASE("world_zones: reserve, release and commit keep capacity invariants", "[world_zones]") {
  StockpileRegistry registry;
  StockpileZone limited;
  limited.bounds = box(v(0, 0, 0), v(1, 1, 1));
  limited.capacity = 10;
  const ZoneId id = registry.add(limited);
  REQUIRE(id != nd::zones::kInvalidZoneId);

  const ZoneItem item = nd::zones::make_item(5);
  REQUIRE(registry.reserved(id) == 0u);
  REQUIRE(registry.free_capacity(id) == 10u);
  REQUIRE(registry.accepts(id, item, 10));
  REQUIRE_FALSE(registry.accepts(id, item, 11));

  REQUIRE(registry.reserve(id, 4));
  REQUIRE(registry.reserved(id) == 4u);
  REQUIRE(registry.free_capacity(id) == 6u);
  REQUIRE(registry.zone(id)->stored == 0u);
  REQUIRE(registry.accepts(id, item, 6));
  REQUIRE_FALSE(registry.accepts(id, item, 7));

  REQUIRE(registry.reserve(id, 6));
  REQUIRE(registry.reserved(id) == 10u);
  REQUIRE(registry.free_capacity(id) == 0u);
  // Сверх свободного места резерв не создаётся и stored не меняется.
  REQUIRE_FALSE(registry.reserve(id, 1));
  REQUIRE(registry.reserved(id) == 10u);
  REQUIRE(registry.zone(id)->stored == 0u);

  REQUIRE(registry.release(id, 3));
  REQUIRE(registry.reserved(id) == 7u);
  REQUIRE(registry.free_capacity(id) == 3u);
  // Снять больше, чем зарезервировано, нельзя: счётчик не уходит ниже нуля.
  REQUIRE_FALSE(registry.release(id, 8));
  REQUIRE(registry.reserved(id) == 7u);

  REQUIRE(registry.commit(id, 2));
  REQUIRE(registry.zone(id)->stored == 2u);
  REQUIRE(registry.reserved(id) == 5u);
  REQUIRE(registry.free_capacity(id) == 3u);
  REQUIRE_FALSE(registry.commit(id, 6));
  REQUIRE(registry.zone(id)->stored == 2u);
  REQUIRE(registry.reserved(id) == 5u);

  REQUIRE(registry.commit(id, 5));
  REQUIRE(registry.zone(id)->stored == 7u);
  REQUIRE(registry.reserved(id) == 0u);
  REQUIRE(registry.free_capacity(id) == 3u);
  REQUIRE_FALSE(registry.store(id, 4));
  REQUIRE(registry.store(id, 3));
  REQUIRE(registry.free_capacity(id) == 0u);

  // Нулевые операции не меняют состояние и не считаются ошибкой.
  REQUIRE(registry.reserve(id, 0));
  REQUIRE(registry.release(id, 0));
  REQUIRE(registry.commit(id, 0));

  // Выключенная зона не принимает резерв.
  StockpileZone disabled;
  disabled.bounds = box(v(2, 0, 0), v(3, 1, 1));
  disabled.enabled = false;
  const ZoneId disabled_id = registry.add(disabled);
  REQUIRE(disabled_id != nd::zones::kInvalidZoneId);
  REQUIRE_FALSE(registry.reserve(disabled_id, 1));

  // Неизвестная зона: false/0, состояние не меняется.
  REQUIRE_FALSE(registry.reserve(nd::zones::kInvalidZoneId, 1));
  REQUIRE_FALSE(registry.release(nd::zones::kInvalidZoneId, 1));
  REQUIRE_FALSE(registry.commit(nd::zones::kInvalidZoneId, 1));
  REQUIRE(registry.reserved(nd::zones::kInvalidZoneId) == 0u);
  REQUIRE(registry.free_capacity(nd::zones::kInvalidZoneId) == 0u);
  const ZoneId missing = static_cast<ZoneId>(id + 100);
  REQUIRE_FALSE(registry.reserve(missing, 1));
  REQUIRE_FALSE(registry.release(missing, 1));
  REQUIRE_FALSE(registry.commit(missing, 1));
  REQUIRE(registry.reserved(missing) == 0u);
  REQUIRE(registry.free_capacity(missing) == 0u);
}

TEST_CASE("world_zones: unlimited capacity reserves without overflow", "[world_zones]") {
  StockpileRegistry registry;
  const ZoneId id = registry.add(zone_with(box(v(0, 0, 0), v(1, 1, 0)), 0));
  REQUIRE(id != nd::zones::kInvalidZoneId);
  REQUIRE(registry.free_capacity(id) == std::numeric_limits<std::uint32_t>::max());

  REQUIRE(registry.reserve(id, 5));
  REQUIRE(registry.reserved(id) == 5u);
  // Безлимит остаётся безлимитом и с резервом.
  REQUIRE(registry.free_capacity(id) == std::numeric_limits<std::uint32_t>::max());
  REQUIRE(registry.commit(id, 2));
  REQUIRE(registry.zone(id)->stored == 2u);
  REQUIRE(registry.reserved(id) == 3u);
  REQUIRE(registry.release(id, 3));
  REQUIRE(registry.reserved(id) == 0u);

  // Счётчик reserved не переполняется.
  const std::uint32_t max = std::numeric_limits<std::uint32_t>::max();
  REQUIRE(registry.reserve(id, max));
  REQUIRE(registry.reserved(id) == max);
  REQUIRE_FALSE(registry.reserve(id, 1));
  REQUIRE(registry.reserved(id) == max);
  // stored тоже не переполняется: 2 + max не влезает в uint32.
  REQUIRE_FALSE(registry.commit(id, max));
  REQUIRE(registry.zone(id)->stored == 2u);
  REQUIRE(registry.reserved(id) == max);
  REQUIRE(registry.release(id, max));
  REQUIRE(registry.reserved(id) == 0u);
}

TEST_CASE("world_zones: find_best accounts for reservations without reindex", "[world_zones]") {
  StockpileRegistry registry;
  StockpileZone near_zone = zone_with(box(v(0, 0, 0), v(0, 0, 0)), 2);
  near_zone.capacity = 2;
  const ZoneId near = registry.add(near_zone);
  StockpileZone far_zone = zone_with(box(v(10, 0, 0), v(10, 0, 0)), 1);
  far_zone.capacity = 2;
  const ZoneId far = registry.add(far_zone);
  REQUIRE(near != nd::zones::kInvalidZoneId);
  REQUIRE(far != nd::zones::kInvalidZoneId);

  const ZoneItem item = nd::zones::make_item(5);
  // Первый запрос строит индекс; дальше резервы не помечают его грязным.
  REQUIRE(registry.find_best(item, 1, v(0, 0, 0)) == near);
  REQUIRE(registry.reserve(near, 2));
  REQUIRE(registry.find_best(item, 1, v(0, 0, 0)) == far);
  REQUIRE(registry.find_best(item, 2, v(0, 0, 0)) == far);

  REQUIRE(registry.release(near, 1));
  REQUIRE(registry.find_best(item, 1, v(0, 0, 0)) == near);
  REQUIRE(registry.find_best(item, 2, v(0, 0, 0)) == far);

  REQUIRE(registry.reserve(near, 1));
  REQUIRE(registry.commit(near, 2));
  REQUIRE(registry.zone(near)->stored == 2u);
  REQUIRE(registry.reserved(near) == 0u);
  REQUIRE(registry.find_best(item, 1, v(0, 0, 0)) == far);
}

TEST_CASE("world_zones: find_best ranks by priority, distance and id", "[world_zones]") {
  StockpileRegistry registry;
  REQUIRE(registry.find_best(nd::zones::make_item(5), 1, v(0, 0, 0)) == nd::zones::kInvalidZoneId);

  const ZoneId near_low = registry.add(zone_with(box(v(5, 0, 0), v(5, 0, 0)), 1));
  const ZoneId far_high = registry.add(zone_with(box(v(20, 0, 0), v(20, 0, 0)), 2));
  REQUIRE(near_low != nd::zones::kInvalidZoneId);
  REQUIRE(registry.find_best(nd::zones::make_item(5), 1, v(0, 0, 0)) == far_high);

  const ZoneId mid_high = registry.add(zone_with(box(v(10, 0, 0), v(10, 0, 0)), 2));
  REQUIRE(registry.find_best(nd::zones::make_item(5), 1, v(0, 0, 0)) == mid_high);

  // mid_high на +10, left_high на -10: расстояния равны, побеждает меньший id.
  const ZoneId left_high = registry.add(zone_with(box(v(-10, 0, 0), v(-10, 0, 0)), 2));
  REQUIRE(mid_high < left_high);
  REQUIRE(registry.find_best(nd::zones::make_item(5), 1, v(0, 0, 0)) == mid_high);
  // Ближе к left_high — теперь она.
  REQUIRE(registry.find_best(nd::zones::make_item(5), 1, v(-5, 0, 0)) == left_high);

  StockpileRegistry reversed;
  const ZoneId left_first = reversed.add(zone_with(box(v(-10, 0, 0), v(-10, 0, 0)), 2));
  const ZoneId right_second = reversed.add(zone_with(box(v(10, 0, 0), v(10, 0, 0)), 2));
  REQUIRE(left_first < right_second);
  REQUIRE(reversed.find_best(nd::zones::make_item(5), 1, v(0, 0, 0)) == left_first);

  // Пересекающиеся зоны: изнутри обеих выбирает приоритет.
  StockpileRegistry overlap;
  overlap.add(zone_with(box(v(0, 0, 0), v(4, 4, 0)), 1));
  const ZoneId overlap_high = overlap.add(zone_with(box(v(2, 2, 0), v(6, 6, 0)), 2));
  REQUIRE(overlap.find_best(nd::zones::make_item(5), 1, v(3, 3, 0)) == overlap_high);
  // Снаружи обеих побеждает ближайшая граница.
  REQUIRE(overlap.find_best(nd::zones::make_item(5), 1, v(9, 9, 0)) == overlap_high);

  // Одинаковые границы и приоритет: меньший id.
  StockpileRegistry same;
  const ZoneId first_same = same.add(zone_with(box(v(0, 0, 0), v(2, 2, 2)), 3));
  same.add(zone_with(box(v(0, 0, 0), v(2, 2, 2)), 3));
  REQUIRE(same.find_best(nd::zones::make_item(5), 1, v(1, 1, 1)) == first_same);

  // Фильтры, выключенная и полная зона пропускаются.
  StockpileRegistry filtered;
  StockpileZone food_only = zone_with(box(v(0, 0, 0), v(1, 1, 0)), 5);
  food_only.filters.categories = {ItemCategory::Food};
  food_only.capacity = 1;
  const ZoneId food_zone = filtered.add(food_only);
  const ZoneId generic_zone = filtered.add(zone_with(box(v(10, 0, 0), v(11, 1, 0)), 1));
  REQUIRE(filtered.find_best(nd::zones::make_item(9, ItemCategory::Food), 1, v(0, 0, 0)) ==
          food_zone);
  REQUIRE(filtered.find_best(nd::zones::make_item(9, ItemCategory::Weapon), 1, v(0, 0, 0)) ==
          generic_zone);

  REQUIRE(filtered.store(food_zone, 1));
  REQUIRE(filtered.find_best(nd::zones::make_item(9, ItemCategory::Food), 1, v(0, 0, 0)) ==
          generic_zone);

  filtered.zone(generic_zone)->enabled = false;
  REQUIRE(filtered.find_best(nd::zones::make_item(9, ItemCategory::Food), 1, v(0, 0, 0)) ==
          nd::zones::kInvalidZoneId);
}

TEST_CASE("world_zones: add, remove and update reindex lazily", "[world_zones]") {
  StockpileRegistry registry;
  const ZoneId far_zone = registry.add(zone_with(box(v(5, 0, 0), v(5, 0, 0)), 1));
  REQUIRE(registry.find_best(nd::zones::make_item(5), 1, v(0, 0, 0)) == far_zone);

  const ZoneId near_zone = registry.add(zone_with(box(v(1, 0, 0), v(1, 0, 0)), 1));
  REQUIRE(registry.find_best(nd::zones::make_item(5), 1, v(0, 0, 0)) == near_zone);

  REQUIRE(registry.remove(near_zone));
  REQUIRE_FALSE(registry.contains(near_zone));
  REQUIRE(registry.find_best(nd::zones::make_item(5), 1, v(0, 0, 0)) == far_zone);
  REQUIRE_FALSE(registry.remove(near_zone));

  StockpileZone moved = *registry.zone(far_zone);
  moved.bounds = box(v(30, 0, 0), v(30, 0, 0));
  REQUIRE(registry.update(far_zone, moved));
  REQUIRE(registry.find_best(nd::zones::make_item(5), 1, v(0, 0, 0)) == far_zone);

  const ZoneId closest = registry.add(zone_with(box(v(2, 0, 0), v(2, 0, 0)), 1));
  REQUIRE(registry.find_best(nd::zones::make_item(5), 1, v(0, 0, 0)) == closest);

  StockpileZone promoted = *registry.zone(closest);
  promoted.priority = 9;
  promoted.bounds = box(v(-2, 0, 0), v(-2, 0, 0));
  REQUIRE(registry.update(closest, promoted));
  REQUIRE(registry.find_best(nd::zones::make_item(5), 1, v(0, 0, 0)) == closest);

  StockpileZone invalid_zone;
  invalid_zone.bounds.min = v(3, 0, 0);
  invalid_zone.bounds.max = v(2, 0, 0);
  REQUIRE_FALSE(registry.update(closest, invalid_zone));
  REQUIRE(registry.size() == 2u);

  // Объём и порядок id.
  REQUIRE(registry.id_at(0) < registry.id_at(1));
  REQUIRE(registry.total_volume() == registry.zone_at(0).volume() + registry.zone_at(1).volume());

  registry.clear();
  REQUIRE(registry.empty());
  REQUIRE(registry.find_best(nd::zones::make_item(5), 1, v(0, 0, 0)) == nd::zones::kInvalidZoneId);
}

TEST_CASE("world_zones: indexed lookup equals brute force", "[world_zones]") {
  StockpileRegistry registry;
  Lcg rng{24680};
  for (int i = 0; i < 200; ++i) {
    StockpileZone zone;
    const Vec3i min = v(rng.range(-40, 40), rng.range(-40, 40), rng.range(-4, 4));
    const Vec3i size = v(rng.range(0, 3), rng.range(0, 3), rng.range(0, 1));
    zone.bounds = box(min, v(min.x + size.x, min.y + size.y, min.z + size.z));
    zone.priority = static_cast<std::uint8_t>(rng.below(6));
    if (rng.below(4) == 0) {
      zone.capacity = static_cast<std::uint32_t>(rng.range(1, 40));
      zone.stored = static_cast<std::uint32_t>(rng.range(0, 30));
    }
    if (rng.below(3) == 0) {
      zone.filters.items = {2, 4};
    }
    if (rng.below(3) == 0) {
      zone.filters.categories = {ItemCategory::Food};
    }
    if (rng.below(8) == 0) {
      zone.enabled = false;
    }
    REQUIRE(registry.add(zone) != nd::zones::kInvalidZoneId);
  }
  REQUIRE(registry.size() == 200u);

  for (int q = 0; q < 300; ++q) {
    const TagId tags[] = {static_cast<TagId>(rng.below(6)), static_cast<TagId>(rng.below(6))};
    const ZoneItem item{static_cast<DefId>(rng.range(1, 6)), category_of(rng.below(3)), tags};
    const Vec3i from = v(rng.range(-60, 60), rng.range(-60, 60), rng.range(-6, 6));
    const std::uint32_t quantity = static_cast<std::uint32_t>(rng.range(1, 3));
    REQUIRE(registry.find_best(item, quantity, from) == best_brute(registry, item, quantity, from));
  }
}

TEST_CASE("world_zones: identical registries answer identically", "[world_zones]") {
  StockpileRegistry first;
  StockpileRegistry second;
  build_sample(first);
  build_sample(second);
  REQUIRE(first.size() == second.size());
  REQUIRE_FALSE(first.empty());
  for (std::size_t i = 0; i < first.size(); ++i) {
    REQUIRE(first.id_at(i) == second.id_at(i));
  }

  ZoneId reference[100];
  for (int q = 0; q < 100; ++q) {
    const ZoneItem item = nd::zones::make_item(
        static_cast<DefId>(1 + q % 6), (q % 2 == 0) ? ItemCategory::Food : ItemCategory::Misc);
    const Vec3i from = v((q * 13) % 60 - 30, (q * 7) % 60 - 30, q % 4 - 2);
    reference[q] = second.find_best(item, 1, from);
    REQUIRE(first.find_best(item, 1, from) == reference[q]);
  }

  // Далёкая зона минимального приоритета не может обыграть существующие
  // ответы: расстояния до всех зон набора заведомо меньше.
  first.add(zone_with(box(v(300, 300, 0), v(301, 301, 0)), 0));
  for (int q = 0; q < 100; ++q) {
    if (reference[q] == nd::zones::kInvalidZoneId) {
      continue;
    }
    const ZoneItem item = nd::zones::make_item(
        static_cast<DefId>(1 + q % 6), (q % 2 == 0) ? ItemCategory::Food : ItemCategory::Misc);
    const Vec3i from = v((q * 13) % 60 - 30, (q * 7) % 60 - 30, q % 4 - 2);
    REQUIRE(first.find_best(item, 1, from) == reference[q]);
  }
}
