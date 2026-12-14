// src/world/zones/stockpile_zone.cpp — складские зоны (M4-ZONES-01, M30-ZONES-02).
//
// Зона: src/world/zones/** (AGENTS.md §2). Реализация фильтров, резервов,
// ранжирования и ленивого AABB-индекса по приоритетам; см. stockpile_zone.hpp.

#include "stockpile_zone.hpp"

#include <algorithm>
#include <utility>

namespace nd {
namespace zones {

namespace {

// Максимум зон в листе BVH. Границы листа — общий AABB, поэтому мелкие листья
// дают более точное отсечение, а сборка остаётся дешёвой (add/remove редки).
constexpr std::uint32_t kLeafSize = 4;

// Глубина сбалансированного дерева по медиане: log2(n / kLeafSize) + 1. Даже
// для миллиарда зон это < 30, поэтому фиксированный стек обхода безопасен.
constexpr std::size_t kMaxTreeDepth = 64;

// Центр границы по оси (сумма min+max без деления — сравнение эквивалентно).
std::int32_t center_axis(const ZoneBounds& box, int axis) noexcept {
  switch (axis) {
  case 0:
    return static_cast<std::int32_t>(box.min.x) + static_cast<std::int32_t>(box.max.x);
  case 1:
    return static_cast<std::int32_t>(box.min.y) + static_cast<std::int32_t>(box.max.y);
  default:
    return static_cast<std::int32_t>(box.min.z) + static_cast<std::int32_t>(box.max.z);
  }
}

// Ось наибольшей протяжённости границы; 0 = x, 1 = y, 2 = z.
int longest_axis(const ZoneBounds& box) noexcept {
  const std::int32_t ex =
      static_cast<std::int32_t>(box.max.x) - static_cast<std::int32_t>(box.min.x);
  const std::int32_t ey =
      static_cast<std::int32_t>(box.max.y) - static_cast<std::int32_t>(box.min.y);
  const std::int32_t ez =
      static_cast<std::int32_t>(box.max.z) - static_cast<std::int32_t>(box.min.z);
  if (ex >= ey && ex >= ez) {
    return 0;
  }
  return ey >= ez ? 1 : 2;
}

bool contains_def(const std::vector<DefId>& list, DefId value) noexcept {
  return std::find(list.begin(), list.end(), value) != list.end();
}

bool contains_category(const std::vector<ItemCategory>& list, ItemCategory value) noexcept {
  return std::find(list.begin(), list.end(), value) != list.end();
}

} // namespace

bool ZoneFilter::accepts(const ZoneItem& item) const noexcept {
  // 0 — «нет предмета», а не предмет: зона не должна его принимать.
  if (item.item == kInvalidDef) {
    return false;
  }
  if (!items.empty() && !contains_def(items, item.item)) {
    return false;
  }
  if (!categories.empty() && !contains_category(categories, item.category)) {
    return false;
  }
  if (!tags.empty()) {
    bool matched = false;
    for (TagId wanted : tags) {
      for (TagId actual : item.tags) {
        if (actual == wanted) {
          matched = true;
          break;
        }
      }
      if (matched) {
        break;
      }
    }
    if (!matched) {
      return false;
    }
  }
  return true;
}

std::uint32_t StockpileZone::free_capacity() const noexcept {
  if (capacity == kUnlimitedCapacity) {
    return std::numeric_limits<std::uint32_t>::max();
  }
  const std::uint64_t used =
      static_cast<std::uint64_t>(stored) + static_cast<std::uint64_t>(reserved);
  if (used >= static_cast<std::uint64_t>(capacity)) {
    return 0;
  }
  return static_cast<std::uint32_t>(static_cast<std::uint64_t>(capacity) - used);
}

bool StockpileZone::accepts(const ZoneItem& item, std::uint32_t quantity) const noexcept {
  if (!enabled || bounds.empty()) {
    return false;
  }
  if (!filters.accepts(item)) {
    return false;
  }
  return has_room(quantity);
}

bool StockpileRegistry::index_of(ZoneId id, std::size_t& out) const noexcept {
  if (id == kInvalidZoneId) {
    return false;
  }
  const auto it = std::lower_bound(ids_.begin(), ids_.end(), id);
  if (it == ids_.end() || *it != id) {
    return false;
  }
  out = static_cast<std::size_t>(it - ids_.begin());
  return true;
}

ZoneId StockpileRegistry::add(StockpileZone zone) {
  if (!zone.valid() || next_id_ == kInvalidZoneId) {
    return kInvalidZoneId;
  }
  const ZoneId id = next_id_++;
  zones_.push_back(std::move(zone));
  ids_.push_back(id);
  mark_dirty();
  return id;
}

bool StockpileRegistry::update(ZoneId id, const StockpileZone& zone) {
  std::size_t index = 0;
  if (!index_of(id, index)) {
    return false;
  }
  if (!zone.valid()) {
    return false;
  }
  zones_[index] = zone;
  mark_dirty();
  return true;
}

bool StockpileRegistry::remove(ZoneId id) {
  std::size_t index = 0;
  if (!index_of(id, index)) {
    return false;
  }
  zones_.erase(zones_.begin() + static_cast<std::ptrdiff_t>(index));
  ids_.erase(ids_.begin() + static_cast<std::ptrdiff_t>(index));
  mark_dirty();
  return true;
}

void StockpileRegistry::clear() {
  zones_.clear();
  ids_.clear();
  next_id_ = 0;
  mark_dirty();
}

bool StockpileRegistry::contains(ZoneId id) const noexcept {
  std::size_t index = 0;
  return index_of(id, index);
}

const StockpileZone* StockpileRegistry::zone(ZoneId id) const noexcept {
  std::size_t index = 0;
  if (!index_of(id, index)) {
    return nullptr;
  }
  return &zones_[index];
}

StockpileZone* StockpileRegistry::zone(ZoneId id) noexcept {
  std::size_t index = 0;
  if (!index_of(id, index)) {
    return nullptr;
  }
  return &zones_[index];
}

bool StockpileRegistry::accepts(ZoneId id, const ZoneItem& item,
                                std::uint32_t quantity) const noexcept {
  const StockpileZone* found = zone(id);
  return found != nullptr && found->accepts(item, quantity);
}

std::uint64_t StockpileRegistry::total_volume() const noexcept {
  std::uint64_t total = 0;
  for (const StockpileZone& zone_value : zones_) {
    total += zone_value.volume();
  }
  return total;
}

bool StockpileRegistry::store(ZoneId id, std::uint32_t units) noexcept {
  StockpileZone* found = zone(id);
  if (found == nullptr || !found->has_room(units)) {
    return false;
  }
  const std::uint64_t total = static_cast<std::uint64_t>(found->stored) + units;
  if (total > std::numeric_limits<std::uint32_t>::max()) {
    return false;
  }
  found->stored = static_cast<std::uint32_t>(total);
  return true;
}

// --- резервы (M30-ZONES-02) ------------------------------------------------

bool StockpileRegistry::reserve(ZoneId id, std::uint32_t units) noexcept {
  StockpileZone* found = zone(id);
  if (found == nullptr || !found->enabled || !found->valid() || !found->has_room(units)) {
    return false;
  }
  const std::uint64_t total = static_cast<std::uint64_t>(found->reserved) + units;
  if (total > std::numeric_limits<std::uint32_t>::max()) {
    return false;
  }
  found->reserved = static_cast<std::uint32_t>(total);
  return true;
}

bool StockpileRegistry::release(ZoneId id, std::uint32_t units) noexcept {
  StockpileZone* found = zone(id);
  if (found == nullptr || units > found->reserved) {
    return false;
  }
  found->reserved -= units;
  return true;
}

bool StockpileRegistry::commit(ZoneId id, std::uint32_t units) noexcept {
  StockpileZone* found = zone(id);
  if (found == nullptr || units > found->reserved) {
    return false;
  }
  const std::uint64_t total = static_cast<std::uint64_t>(found->stored) + units;
  if (total > std::numeric_limits<std::uint32_t>::max()) {
    return false;
  }
  if (found->capacity != kUnlimitedCapacity &&
      total > static_cast<std::uint64_t>(found->capacity)) {
    return false;
  }
  found->reserved -= units;
  found->stored = static_cast<std::uint32_t>(total);
  return true;
}

std::uint32_t StockpileRegistry::reserved(ZoneId id) const noexcept {
  const StockpileZone* found = zone(id);
  return found != nullptr ? found->reserved : 0;
}

std::uint32_t StockpileRegistry::free_capacity(ZoneId id) const noexcept {
  const StockpileZone* found = zone(id);
  return found != nullptr ? found->free_capacity() : 0;
}

// --- индекс ----------------------------------------------------------------

void StockpileRegistry::ensure_index() const {
  if (index_dirty_) {
    rebuild_index();
  }
}

void StockpileRegistry::rebuild_index() const {
  for (Bucket& bucket : buckets_) {
    bucket.order.clear();
    bucket.nodes.clear();
  }

  filtered_.assign(zones_.size(), 0);

  bool have_priority = false;
  for (std::size_t i = 0; i < zones_.size(); ++i) {
    const StockpileZone& zone_value = zones_[i];
    buckets_[zone_value.priority].order.push_back(static_cast<std::uint32_t>(i));
    // Признак «у зоны есть фильтры» кэшируется на время жизни индекса: три
    // vector::empty() на каждую проверяемую зону в запросе стоили больше, чем
    // весь обход дерева. Фильтры меняются через update() (см. заголовок).
    if (!(zone_value.filters.items.empty() && zone_value.filters.tags.empty() &&
          zone_value.filters.categories.empty())) {
      filtered_[i] = 1;
    }
    if (!have_priority || zone_value.priority > max_priority_) {
      max_priority_ = zone_value.priority;
      have_priority = true;
    }
  }
  if (!have_priority) {
    max_priority_ = 0;
  }

  for (Bucket& bucket : buckets_) {
    if (bucket.order.empty()) {
      continue;
    }
    bucket.nodes.reserve(bucket.order.size() * 2);
    build_node(bucket, 0, static_cast<std::uint32_t>(bucket.order.size()));
  }
  index_dirty_ = false;
}

std::uint32_t StockpileRegistry::build_node(Bucket& bucket, std::uint32_t begin,
                                            std::uint32_t end) const {
  const auto node_index = static_cast<std::uint32_t>(bucket.nodes.size());
  bucket.nodes.push_back(BvhNode{});

  BvhNode node;
  // Границы узла начинаются с первой зоны диапазона: ZoneBounds{} — это
  // валидный тайл (0,0,0), а не «пусто»; засев им растянул бы AABB каждого
  // узла до начала координат и убил отсечение по расстоянию.
  node.bounds = zones_[bucket.order[begin]].bounds;
  for (std::uint32_t i = begin + 1; i < end; ++i) {
    node.bounds = bounds_union(node.bounds, zones_[bucket.order[i]].bounds);
  }

  const std::uint32_t count = end - begin;
  if (count <= kLeafSize) {
    node.begin = begin;
    node.count = count;
    bucket.nodes[node_index] = node;
    return node_index;
  }

  // Медианное разбиение по самой длинной оси; при равных центрах порядок
  // задаёт ZoneId, поэтому дерево (и результат обхода) детерминировано.
  const int axis = longest_axis(node.bounds);
  const auto first = bucket.order.begin() + static_cast<std::ptrdiff_t>(begin);
  const auto last = bucket.order.begin() + static_cast<std::ptrdiff_t>(end);
  std::sort(first, last, [this, axis](std::uint32_t lhs, std::uint32_t rhs) {
    const std::int32_t lc = center_axis(zones_[lhs].bounds, axis);
    const std::int32_t rc = center_axis(zones_[rhs].bounds, axis);
    if (lc != rc) {
      return lc < rc;
    }
    return ids_[lhs] < ids_[rhs];
  });

  const std::uint32_t mid = begin + count / 2;
  node.count = 0;
  node.left = build_node(bucket, begin, mid);
  node.right = build_node(bucket, mid, end);
  bucket.nodes[node_index] = node;
  return node_index;
}

// Поиск ближайшей принимающей зоны внутри одной корзины приоритета.
// Внутри корзины приоритеты равны, поэтому порядок — (расстояние, id):
// обход идёт к более близкому ребёнку и отсекает всё, что дальше текущего
// лучшего расстояния. Расстояния считаются здесь явно, без вызова
// zone_distance_sq: на -O0 вызов на каждый узел/зону дороже самой арифметики,
// а запросов по бюджету задачи — десятки тысяч.
bool StockpileRegistry::query_bucket(const Bucket& bucket, const ZoneItem& item,
                                     std::uint32_t quantity, Vec3i from_pos, ZoneId& best_id,
                                     std::uint64_t& best_dist) const {
  if (bucket.nodes.empty()) {
    return false;
  }

  bool have_best = false;
  std::array<std::uint32_t, kMaxTreeDepth> stack;
  std::size_t top = 0;
  stack[top++] = 0;

  // Указатели вынесены вручную: на -O0 vector::operator[] — это вызов, и на
  // каждый узел/зону он стоит дороже самой проверки.
  const BvhNode* const nodes = bucket.nodes.data();
  const std::uint32_t* const order = bucket.order.data();
  const StockpileZone* const zones = zones_.data();
  const ZoneId* const ids = ids_.data();
  const std::uint8_t* const filtered = filtered_.data();

  while (top > 0) {
    const BvhNode& node = nodes[stack[--top]];

    const ZoneBounds& nb = node.bounds;
    std::int64_t ndx = 0;
    std::int64_t ndy = 0;
    std::int64_t ndz = 0;
    if (from_pos.x < nb.min.x) {
      ndx = static_cast<std::int64_t>(nb.min.x) - from_pos.x;
    } else if (from_pos.x > nb.max.x) {
      ndx = static_cast<std::int64_t>(from_pos.x) - nb.max.x;
    }
    if (from_pos.y < nb.min.y) {
      ndy = static_cast<std::int64_t>(nb.min.y) - from_pos.y;
    } else if (from_pos.y > nb.max.y) {
      ndy = static_cast<std::int64_t>(from_pos.y) - nb.max.y;
    }
    if (from_pos.z < nb.min.z) {
      ndz = static_cast<std::int64_t>(nb.min.z) - from_pos.z;
    } else if (from_pos.z > nb.max.z) {
      ndz = static_cast<std::int64_t>(from_pos.z) - nb.max.z;
    }
    const std::uint64_t node_dist = static_cast<std::uint64_t>(ndx * ndx + ndy * ndy + ndz * ndz);
    if (have_best && node_dist > best_dist) {
      continue;
    }

    if (node.leaf()) {
      const std::uint32_t stop = node.begin + node.count;
      for (std::uint32_t i = node.begin; i < stop; ++i) {
        const std::uint32_t index = order[i];
        const StockpileZone& zone_value = zones[index];
        if (!zone_value.enabled) {
          continue;
        }

        const ZoneBounds& zb = zone_value.bounds;
        std::int64_t zdx = 0;
        std::int64_t zdy = 0;
        std::int64_t zdz = 0;
        if (from_pos.x < zb.min.x) {
          zdx = static_cast<std::int64_t>(zb.min.x) - from_pos.x;
        } else if (from_pos.x > zb.max.x) {
          zdx = static_cast<std::int64_t>(from_pos.x) - zb.max.x;
        }
        if (from_pos.y < zb.min.y) {
          zdy = static_cast<std::int64_t>(zb.min.y) - from_pos.y;
        } else if (from_pos.y > zb.max.y) {
          zdy = static_cast<std::int64_t>(from_pos.y) - zb.max.y;
        }
        if (from_pos.z < zb.min.z) {
          zdz = static_cast<std::int64_t>(zb.min.z) - from_pos.z;
        } else if (from_pos.z > zb.max.z) {
          zdz = static_cast<std::int64_t>(from_pos.z) - zb.max.z;
        }
        const std::uint64_t dist = static_cast<std::uint64_t>(zdx * zdx + zdy * zdy + zdz * zdz);

        if (have_best) {
          if (dist > best_dist) {
            continue;
          }
          // Равное расстояние разыгрывает меньший id, поэтому равенство не
          // отсекается, а кандидат с большим id пропускается.
          if (dist == best_dist && ids[index] >= best_id) {
            continue;
          }
        }

        // Дешёвые проверки раньше фильтров: вместимость — два сравнения,
        // фильтр — проход по спискам. Резервы читаются на лету: индекс от них
        // не устаревает (они не трогают bounds), но место занимают. Для
        // безлимитной зоны сложение не делается — это частый случай.
        if (zone_value.capacity != kUnlimitedCapacity) {
          const std::uint64_t used =
              static_cast<std::uint64_t>(zone_value.stored) + zone_value.reserved;
          if (used + quantity > static_cast<std::uint64_t>(zone_value.capacity)) {
            continue;
          }
        }
        if (filtered[index] != 0 && !zone_value.filters.accepts(item)) {
          continue;
        }

        best_id = ids[index];
        best_dist = dist;
        have_best = true;
      }
      continue;
    }

    // Дальний ребёнок кладётся первым: ближний обработается раньше и сильнее
    // ужмёт best_dist. Ребёнок, чья граница уже дальше лучшего расстояния,
    // в стек не попадает вовсе.
    const ZoneBounds& lb = nodes[node.left].bounds;
    const ZoneBounds& rb = nodes[node.right].bounds;
    std::int64_t ldx = 0;
    std::int64_t ldy = 0;
    std::int64_t ldz = 0;
    if (from_pos.x < lb.min.x) {
      ldx = static_cast<std::int64_t>(lb.min.x) - from_pos.x;
    } else if (from_pos.x > lb.max.x) {
      ldx = static_cast<std::int64_t>(from_pos.x) - lb.max.x;
    }
    if (from_pos.y < lb.min.y) {
      ldy = static_cast<std::int64_t>(lb.min.y) - from_pos.y;
    } else if (from_pos.y > lb.max.y) {
      ldy = static_cast<std::int64_t>(from_pos.y) - lb.max.y;
    }
    if (from_pos.z < lb.min.z) {
      ldz = static_cast<std::int64_t>(lb.min.z) - from_pos.z;
    } else if (from_pos.z > lb.max.z) {
      ldz = static_cast<std::int64_t>(from_pos.z) - lb.max.z;
    }
    const std::uint64_t left_dist = static_cast<std::uint64_t>(ldx * ldx + ldy * ldy + ldz * ldz);

    std::int64_t rdx = 0;
    std::int64_t rdy = 0;
    std::int64_t rdz = 0;
    if (from_pos.x < rb.min.x) {
      rdx = static_cast<std::int64_t>(rb.min.x) - from_pos.x;
    } else if (from_pos.x > rb.max.x) {
      rdx = static_cast<std::int64_t>(from_pos.x) - rb.max.x;
    }
    if (from_pos.y < rb.min.y) {
      rdy = static_cast<std::int64_t>(rb.min.y) - from_pos.y;
    } else if (from_pos.y > rb.max.y) {
      rdy = static_cast<std::int64_t>(from_pos.y) - rb.max.y;
    }
    if (from_pos.z < rb.min.z) {
      rdz = static_cast<std::int64_t>(rb.min.z) - from_pos.z;
    } else if (from_pos.z > rb.max.z) {
      rdz = static_cast<std::int64_t>(from_pos.z) - rb.max.z;
    }
    const std::uint64_t right_dist = static_cast<std::uint64_t>(rdx * rdx + rdy * rdy + rdz * rdz);

    const std::uint64_t limit = have_best ? best_dist : kZoneDistanceInf;
    if (left_dist <= right_dist) {
      if (right_dist <= limit) {
        stack[top++] = node.right;
      }
      if (left_dist <= limit) {
        stack[top++] = node.left;
      }
    } else {
      if (left_dist <= limit) {
        stack[top++] = node.left;
      }
      if (right_dist <= limit) {
        stack[top++] = node.right;
      }
    }
  }
  return have_best;
}

ZoneId StockpileRegistry::find_best(const ZoneItem& item, std::uint32_t quantity,
                                    Vec3i from_pos) const {
  if (zones_.empty() || item.item == kInvalidDef) {
    return kInvalidZoneId;
  }
  ensure_index();

  for (int priority = static_cast<int>(max_priority_); priority >= 0; --priority) {
    const Bucket& bucket = buckets_[static_cast<std::size_t>(priority)];
    if (bucket.nodes.empty()) {
      continue;
    }
    ZoneId best_id = kInvalidZoneId;
    std::uint64_t best_dist = kZoneDistanceInf;
    if (query_bucket(bucket, item, quantity, from_pos, best_id, best_dist)) {
      return best_id;
    }
  }
  return kInvalidZoneId;
}

} // namespace zones
} // namespace nd
