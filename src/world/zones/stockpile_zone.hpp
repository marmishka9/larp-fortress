#pragma once

// ---------------------------------------------------------------------------
// src/world/zones/stockpile_zone.hpp — складские зоны и фильтры (M4-ZONES-01).
//
// Зона: src/world/zones/** (AGENTS.md §2). Контракты: contracts/core.hpp
// (DefId/TagId/Vec3i), contracts/data.hpp (ItemCategory), contracts/world.hpp
// (тайловые координаты). Заголовок внутренний: контракты складских зон не
// описывают, поэтому API принадлежит модулю world, а не контракту.
//
// Модель (docs/SPEC.md §9):
//   * зона — целочисленный параллелепипед в тайлах (min/max включительно),
//     приоритет 0..255 (больше — важнее), вместимость в единицах предметов
//     (0 = без ограничения), счётчики занятого `stored` и зарезервированного
//     `reserved` (под переноску), а также фильтры;
//   * `volume()` — геометрический объём зоны в тайлах (для UI/валидации),
//     `capacity`/`free_capacity()`/`has_room()` — вместимость в единицах с
//     учётом резервов;
//   * фильтры: списки item (DefId), tag (TagId) и category (ItemCategory).
//     Пустой список в измерении = «любой», значения внутри измерения
//     объединяются по ИЛИ, разные измерения — по И. Пустой фильтр принимает
//     всё. `kInvalidDef` (0) не принимается никогда: это «нет предмета»;
//   * `accepts(item, quantity)` = зона включена, границы валидны, фильтры
//     пропускают и есть место под `quantity` единиц;
//   * `find_best(item, quantity, from_pos)` ранжирует зоны: приоритет (выше
//     лучше), затем расстояние от from_pos до границы зоны (квадрат евклидова
//     расстояния в тайлах, 0 внутри), затем меньший ZoneId. Порядок полный и
//     детерминированный: результат не зависит от порядка добавления зон, от
//     перестроения индекса и от переполнения `stored`/`reserved`.
//   * резервы (M30-ZONES-02): `reserve()` занимает единицы под переноску,
//     `release()` возвращает их, `commit()` переносит резерв в `stored`.
//     Инвариант `stored + reserved <= capacity` (для capacity != 0); резервы
//     читаются выдачей на лету, поэтому не помечают BVH-индекс грязным.
//
// Индекс. Зоны раскладываются по 256 корзинам приоритета; в каждой непустой
// корзине лежит статическое AABB-дерево (BVH) по границам зон. Перестроение
// ленивое: add/remove/update только помечают индекс грязным, первый find_best
// собирает его (O(n log n)). Корзины перебираются от старшего приоритета вниз,
// и поиск в корзине — это «ближайшая по расстоянию»: внутри корзины приоритеты
// равны, поэтому обход идёт от более близкого ребёнка и отсекает поддерево,
// как только его граница дальше лучшего найденного расстояния. Как только
// корзина дала принимающую зону, ответ найден — младшие приоритеты не влияют.
//
// Память и владение: зоны — value-объекты в векторе реестра; указатели из
// zone() валидны до следующего add/remove (вектор может переехать). Изменение
// bounds/priority через mutable zone() НЕ переиндексирует реестр — для этого
// есть update(). В тике ничего не аллоцируется, кроме ленивой сборки индекса
// после add/remove/update. Глобального состояния нет: всё в экземпляре,
// копия реестра независима.
//
// Сборка: cmake --build build/tasks/M4-ZONES-01 --target world_zones
// Тесты:  ctest --test-dir build/tasks/M4-ZONES-01 -R zones
// ---------------------------------------------------------------------------

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

#include "contracts/core.hpp"
#include "contracts/data.hpp"
#include "contracts/world.hpp"

namespace nd {
namespace zones {

// Идентификатор зоны. 0 — валидный первый id; kInvalidZoneId — «нет зоны».
// Id не переиспользуются, пока реестр жив, поэтому старый id после remove
// просто перестаёт существовать, а не указывает на чужую зону.
using ZoneId = std::uint32_t;
inline constexpr ZoneId kInvalidZoneId = std::numeric_limits<ZoneId>::max();

// Вместимость 0 = «без ограничения» (как max_stacks у sim::work::Stockpile).
inline constexpr std::uint32_t kUnlimitedCapacity = 0;

// Приоритет: больше — важнее. Диапазон uint8 целиком.
inline constexpr std::uint8_t kMinZonePriority = 0;
inline constexpr std::uint8_t kMaxZonePriority = 255;

// Расстояние до невалидной границы: такая зона не должна выбираться.
inline constexpr std::uint64_t kZoneDistanceInf = std::numeric_limits<std::uint64_t>::max();

// Тайловый параллелепипед, границы включительно. Невалидна (empty), если
// max < min хотя бы по одной оси: такая зона не принимает ничего.
struct ZoneBounds {
  Vec3i min{};
  Vec3i max{};

  constexpr bool empty() const noexcept {
    return max.x < min.x || max.y < min.y || max.z < min.z;
  }

  constexpr bool contains(Vec3i p) const noexcept {
    return p.x >= min.x && p.x <= max.x && p.y >= min.y && p.y <= max.y && p.z >= min.z &&
           p.z <= max.z;
  }

  constexpr bool intersects(const ZoneBounds& other) const noexcept {
    return !empty() && !other.empty() && min.x <= other.max.x && max.x >= other.min.x &&
           min.y <= other.max.y && max.y >= other.min.y && min.z <= other.max.z &&
           max.z >= other.min.z;
  }

  // Число тайлов в зоне; 0 для невалидной границы.
  constexpr std::uint64_t volume() const noexcept {
    if (empty()) {
      return 0;
    }
    const std::uint64_t sx = static_cast<std::uint64_t>(max.x) - static_cast<std::uint64_t>(min.x);
    const std::uint64_t sy = static_cast<std::uint64_t>(max.y) - static_cast<std::uint64_t>(min.y);
    const std::uint64_t sz = static_cast<std::uint64_t>(max.z) - static_cast<std::uint64_t>(min.z);
    return (sx + 1u) * (sy + 1u) * (sz + 1u);
  }

  // Нормализует два угла в min/max по каждой оси.
  static constexpr ZoneBounds from_corners(Vec3i a, Vec3i b) noexcept {
    ZoneBounds box;
    box.min.x = a.x < b.x ? a.x : b.x;
    box.min.y = a.y < b.y ? a.y : b.y;
    box.min.z = a.z < b.z ? a.z : b.z;
    box.max.x = a.x < b.x ? b.x : a.x;
    box.max.y = a.y < b.y ? b.y : a.y;
    box.max.z = a.z < b.z ? b.z : a.z;
    return box;
  }
};

// Наименьшая граница, содержащая обе. Пустая граница трактуется как «нет».
constexpr ZoneBounds bounds_union(const ZoneBounds& a, const ZoneBounds& b) noexcept {
  if (a.empty()) {
    return b;
  }
  if (b.empty()) {
    return a;
  }
  ZoneBounds out;
  out.min.x = a.min.x < b.min.x ? a.min.x : b.min.x;
  out.min.y = a.min.y < b.min.y ? a.min.y : b.min.y;
  out.min.z = a.min.z < b.min.z ? a.min.z : b.min.z;
  out.max.x = a.max.x > b.max.x ? a.max.x : b.max.x;
  out.max.y = a.max.y > b.max.y ? a.max.y : b.max.y;
  out.max.z = a.max.z > b.max.z ? a.max.z : b.max.z;
  return out;
}

// Квадрат евклидова расстояния от точки до ближайшей точки границы, в тайлах.
// Внутри границы — 0; для невалидной границы — kZoneDistanceInf.
constexpr std::uint64_t zone_distance_sq(const ZoneBounds& box, Vec3i p) noexcept {
  if (box.empty()) {
    return kZoneDistanceInf;
  }
  const auto dx_out = static_cast<std::int64_t>(box.min.x) - static_cast<std::int64_t>(p.x);
  const auto dy_out = static_cast<std::int64_t>(box.min.y) - static_cast<std::int64_t>(p.y);
  const auto dz_out = static_cast<std::int64_t>(box.min.z) - static_cast<std::int64_t>(p.z);
  const auto dx_in = static_cast<std::int64_t>(p.x) - static_cast<std::int64_t>(box.max.x);
  const auto dy_in = static_cast<std::int64_t>(p.y) - static_cast<std::int64_t>(box.max.y);
  const auto dz_in = static_cast<std::int64_t>(p.z) - static_cast<std::int64_t>(box.max.z);
  const std::int64_t dx = dx_out > 0 ? dx_out : (dx_in > 0 ? dx_in : 0);
  const std::int64_t dy = dy_out > 0 ? dy_out : (dy_in > 0 ? dy_in : 0);
  const std::int64_t dz = dz_out > 0 ? dz_out : (dz_in > 0 ? dz_in : 0);
  const auto sq = static_cast<std::uint64_t>(dx * dx) + static_cast<std::uint64_t>(dy * dy) +
                  static_cast<std::uint64_t>(dz * dz);
  return sq;
}

// Предмет в терминах фильтра зоны: def, категория и теги. Теги — заимствованное
// представление (span): реестр тегов живёт в data и зоне не принадлежит.
struct ZoneItem {
  DefId item = kInvalidDef;
  ItemCategory category = ItemCategory::Misc;
  std::span<const TagId> tags{};
};

inline ZoneItem make_item(DefId item, ItemCategory category = ItemCategory::Misc,
                          std::span<const TagId> tags = {}) noexcept {
  return ZoneItem{item, category, tags};
}

// Фильтр склада. Пустое измерение = «любой»; несколько измерений — по И;
// значения внутри измерения — по ИЛИ.
struct ZoneFilter {
  std::vector<DefId> items;
  std::vector<TagId> tags;
  std::vector<ItemCategory> categories;

  bool empty() const noexcept {
    return items.empty() && tags.empty() && categories.empty();
  }

  // Пропускает ли фильтр предмет. kInvalidDef не проходит никогда.
  bool accepts(const ZoneItem& item) const noexcept;
};

// Одна складская зона. Значения полей — данные, инварианты держат методы.
// Внимание: ZoneBounds{} — это валидный тайл (0,0,0), а не «пусто»; зоне
// всегда задавайте границы явно, невалидны только перевёрнутые (max < min).
struct StockpileZone {
  ZoneBounds bounds{};
  std::uint8_t priority = 0;                   // больше — важнее
  std::uint32_t capacity = kUnlimitedCapacity; // единицы; 0 = без ограничения
  std::uint32_t stored = 0;                    // занято единиц
  std::uint32_t reserved = 0;                  // зарезервировано под переноску
  ZoneFilter filters{};
  bool enabled = true;

  bool valid() const noexcept {
    return !bounds.empty();
  }

  // Геометрический объём в тайлах (0 для невалидных границ).
  std::uint64_t volume() const noexcept {
    return bounds.volume();
  }

  bool in_bounds(Vec3i p) const noexcept {
    return bounds.contains(p);
  }

  // Есть ли место под `quantity` единиц сверх stored и reserved.
  bool has_room(std::uint32_t quantity) const noexcept {
    if (capacity == kUnlimitedCapacity) {
      return true;
    }
    const std::uint64_t used =
        static_cast<std::uint64_t>(stored) + static_cast<std::uint64_t>(reserved);
    return used + static_cast<std::uint64_t>(quantity) <= static_cast<std::uint64_t>(capacity);
  }

  // Свободно единиц с учётом резервов; UINT32_MAX при неограниченной
  // вместимости.
  std::uint32_t free_capacity() const noexcept;

  // Принимает ли зона `quantity` единиц предмета прямо сейчас.
  bool accepts(const ZoneItem& item, std::uint32_t quantity = 1) const noexcept;
};

// Реестр складских зон: добавление/удаление, запросы и выбор лучшей зоны.
// Копируется по значению; копия независима (кэш индекса копируется вместе с
// зонами). Не потокобезопасен.
class StockpileRegistry {
public:
  StockpileRegistry() = default;

  // --- состав --------------------------------------------------------------
  // Невалидные границы (max < min) отвергаются: возвращается kInvalidZoneId.
  // Id выдаются по возрастанию и не переиспользуются до clear().
  ZoneId add(StockpileZone zone);

  // Полная замена зоны (границы/приоритет/фильтры/вместимость). Переиндексирует
  // реестр. false — нет такой зоны или новые границы невалидны.
  bool update(ZoneId id, const StockpileZone& zone);

  bool remove(ZoneId id);
  void clear();

  std::size_t size() const noexcept {
    return zones_.size();
  }
  bool empty() const noexcept {
    return zones_.empty();
  }
  bool contains(ZoneId id) const noexcept;

  // Доступ по индексу (порядок — строго по возрастанию ZoneId) для UI, сейва
  // и тестов. index должен быть < size().
  ZoneId id_at(std::size_t index) const noexcept {
    return ids_[index];
  }
  const StockpileZone& zone_at(std::size_t index) const noexcept {
    return zones_[index];
  }

  // Заимствованный указатель или nullptr. Валиден до следующего add/remove.
  // `enabled`, `capacity`, `stored` и `reserved` читаются запросом на лету;
  // `bounds`, `priority` и `filters` захватываются в индекс, поэтому меняются
  // только через update() — иначе find_best увидит устаревший индекс.
  // Резервы не трогают bounds, поэтому индекс от них не устаревает.
  const StockpileZone* zone(ZoneId id) const noexcept;
  StockpileZone* zone(ZoneId id) noexcept;

  // --- запросы -------------------------------------------------------------
  // Принимает ли зона `quantity` единиц предмета (enabled + фильтры + место).
  bool accepts(ZoneId id, const ZoneItem& item, std::uint32_t quantity = 1) const noexcept;

  // Лучшая зона: приоритет выше, затем расстояние меньше, затем id меньше.
  // kInvalidZoneId — нет ни одной принимающей зоны. Ранжирование полное, поэтому
  // ответ детерминирован.
  ZoneId find_best(const ZoneItem& item, std::uint32_t quantity, Vec3i from_pos) const;

  // Суммарный геометрический объём всех зон в тайлах.
  std::uint64_t total_volume() const noexcept;

  // Положить `units` единиц в зону с учётом вместимости. false — нет зоны/места.
  bool store(ZoneId id, std::uint32_t units) noexcept;

  // --- резервы (M30-ZONES-02) ----------------------------------------------
  // Зарезервировать `units` единиц под переноску. Проверяет, что зона есть,
  // включена и принимает ещё `units` сверх stored+reserved. false — нет зоны,
  // зона выключена, нет места или счётчик переполнился; состояние не меняется.
  bool reserve(ZoneId id, std::uint32_t units) noexcept;

  // Снять `units` единиц резерва. false — нет зоны или units > reserved;
  // состояние не меняется (reserved не уходит ниже нуля).
  bool release(ZoneId id, std::uint32_t units) noexcept;

  // Перенести `units` единиц из резерва в stored. false — нет зоны,
  // units > reserved или результат не помещается в stored/capacity; состояние
  // не меняется. Инвариант stored+reserved <= capacity при этом сохраняется.
  bool commit(ZoneId id, std::uint32_t units) noexcept;

  // Зарезервировано единиц; 0 для неизвестной зоны.
  std::uint32_t reserved(ZoneId id) const noexcept;

  // Свободно единиц с учётом stored и reserved; 0 для неизвестной зоны,
  // UINT32_MAX для неограниченной вместимости.
  std::uint32_t free_capacity(ZoneId id) const noexcept;

private:
  struct BvhNode {
    ZoneBounds bounds{};
    std::uint32_t begin = 0; // лист: первый индекс в order
    std::uint32_t count = 0; // лист: число зон; 0 = внутренний узел
    std::uint32_t left = 0;  // внутренний: левый ребёнок
    std::uint32_t right = 0; // внутренний: правый ребёнок

    bool leaf() const noexcept {
      return count > 0;
    }
  };

  // Одна корзина приоритета: свой BVH и свой порядок зон. Внутри корзины все
  // зоны равноприоритетные, поэтому поиск — чисто «ближайшая по расстоянию»,
  // и отсечение по расстоянию работает без поправки на приоритет.
  struct Bucket {
    std::vector<std::uint32_t> order; // индексы в zones_; порядок задаёт BVH
    std::vector<BvhNode> nodes;       // 0 — корень; пусто = нет зон
  };

  bool index_of(ZoneId id, std::size_t& out) const noexcept;

  void mark_dirty() const noexcept {
    index_dirty_ = true;
  }
  void ensure_index() const;
  void rebuild_index() const;
  std::uint32_t build_node(Bucket& bucket, std::uint32_t begin, std::uint32_t end) const;
  bool query_bucket(const Bucket& bucket, const ZoneItem& item, std::uint32_t quantity,
                    Vec3i from_pos, ZoneId& best_id, std::uint64_t& best_dist) const;

  std::vector<StockpileZone> zones_;
  std::vector<ZoneId> ids_; // параллельно zones_, строго возрастает
  ZoneId next_id_ = 0;

  // Кэш запросов: 256 корзин приоритета, в каждой лениво построенный BVH.
  mutable std::vector<Bucket> buckets_ =
      std::vector<Bucket>(static_cast<std::size_t>(kMaxZonePriority) + 1);
  // Признак «есть фильтры», параллельно zones_; заполняется в rebuild_index.
  mutable std::vector<std::uint8_t> filtered_;
  mutable std::uint8_t max_priority_ = 0;
  mutable bool index_dirty_ = true;
};

} // namespace zones
} // namespace nd
