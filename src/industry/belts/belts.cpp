// src/industry/belts/belts.cpp — конвейеры, вставки, маршруты и подземные
// ленты (M6-BELT-01, M6-BELT-02, M6-BELT-03).
//
// Зона: src/industry/belts/** (AGENTS.md §2). Контракт: contracts/industry.hpp.
//
// Устройство:
//   * слоты сегмента — плоский массив 0..length*4-1; индекс растёт по ходу
//     движения, поэтому сдвиг — это проход от конца к началу, где каждый
//     предмет может уехать не дальше, чем на `move` слотов и не дальше, чем
//     на один слот до следующего предмета. Отсюда бесплатно получаются и
//     запрет «перепрыгнуть», и пробка: упёршийся в конец предмет держит всех;
//   * сдвиг целыми слотами: 2 тайла/с * 4 слота = 8 слотов/с, остаток
//     копится в `phase` (принадлежит BeltSystem). Один проход по слотам
//     считает и статистику (stacks/units), поэтому тик не делает второй обход;
//   * переносы по связям выполняются после сдвига всех сегментов: предмет,
//     уехавший на конец ленты, может переехать на следующую в том же тике;
//   * перенос атомарный: `insert_front` пишет приёмник и только после успеха
//     источник очищается. Ни одной ветки, где предмет копируется без очистки
//     или снимается без места в приёмнике;
//   * маршруты (M6-BELT-02): у каждого источника свой список маршрутов,
//     отсортированный по приоритету; полосы приоритета лежат подряд, у
//     каждой свой round-robin курсор. Обход: полосы 1 -> 5, внутри полосы —
//     циклически от курсора. Один перенос на источник за тик, поэтому split,
//     merge и фильтры не могут ни потерять, ни продублировать предмет.
//   * подземные ленты (M6-BELT-03): связь from -> to с транзитным буфером на
//     один ItemStack. Предмет снимается с конца `from` только после того, как
//     лёг в буфер, и выкладывается во вход `to` только если там есть место.
//     Пока груз едет, вход занят; при полном выходе груз ждёт (пробка).
//
// Аллокации в горячем пути: нет. Векторы растут в add_segment / add_route;
// tick не выделяет память.

#include "belts.hpp"

#include <cstddef>
#include <utility>

namespace nd {
namespace belts {

namespace {

// Общий фильтр маршрута и вставки: занятый слот, filter_item (0 = любой
// предмет), tag_mask (0 = любой тег; без TagMatcher проверить нечем).
bool filter_accepts(DefId filter_item, std::uint64_t tag_mask, const ItemStack& stack,
                    TagMatcher matcher, void* context) noexcept {
  if (!occupied(stack)) {
    return false;
  }
  if (filter_item != kInvalidDef && stack.def != filter_item) {
    return false;
  }
  if (tag_mask != 0) {
    if (matcher == nullptr) {
      return false; // маска без источника тегов: проверить нечем
    }
    if (!matcher(context, stack.def, tag_mask)) {
      return false;
    }
  }
  return true;
}

} // namespace

int segment_slots(const BeltSegment& segment) noexcept {
  const int length = segment.length > BeltSegment::MAX_LEN ? BeltSegment::MAX_LEN : segment.length;
  return length * kSlotsPerTile;
}

bool occupied(const ItemStack& stack) noexcept {
  return stack.def != kInvalidDef && stack.count != 0;
}

ItemStack make_stack(DefId def, DefId material, std::uint8_t count, std::uint8_t quality,
                     std::uint16_t durability, std::uint32_t record) noexcept {
  ItemStack stack;
  stack.def = def;
  stack.material = material;
  stack.quality = quality;
  stack.durability = durability;
  stack.record = record;
  stack.count = count;
  return stack;
}

int front_index(const BeltSegment& segment) noexcept {
  const int slots = segment_slots(segment);
  for (int i = slots - 1; i >= 0; --i) {
    if (occupied(segment.slots[static_cast<std::size_t>(i)])) {
      return i;
    }
  }
  return -1;
}

bool front_stack(const BeltSegment& segment, ItemStack& out) noexcept {
  const int index = front_index(segment);
  if (index < 0) {
    return false;
  }
  out = segment.slots[static_cast<std::size_t>(index)];
  return true;
}

bool take_front(BeltSegment& segment, ItemStack& out) noexcept {
  const int index = front_index(segment);
  if (index < 0) {
    return false;
  }
  const std::size_t slot = static_cast<std::size_t>(index);
  out = segment.slots[slot];
  segment.slots[slot] = ItemStack{};
  return true;
}

bool insert_front(BeltSegment& segment, const ItemStack& stack) noexcept {
  if (!occupied(stack) || segment_slots(segment) <= 0) {
    return false;
  }
  ItemStack& slot = segment.slots[0];
  if (occupied(slot)) {
    return false; // вход занят: пробка, предмет остаётся у отправителя
  }
  slot = stack;
  return true;
}

ShiftResult advance(BeltSegment& segment, float& phase, float dt_seconds) noexcept {
  ShiftResult result;
  const int slots = segment_slots(segment);
  if (slots <= 0) {
    phase = 0.0f;
    return result;
  }

  // Отрицательное время и NaN в тик не попадают; защищаемся, чтобы не
  // уехать назад и не залипнуть с NaN в фазе навсегда.
  if (!(dt_seconds > 0.0f)) {
    dt_seconds = 0.0f;
  }
  phase += dt_seconds * kSpeedSlotsPerSec;
  if (!(phase > 0.0f)) { // NaN от испорченного dt
    phase = 0.0f;
  }
  const float max_phase = static_cast<float>(slots);
  if (phase > max_phase) {
    phase = max_phase; // лента не длиннее slots, больше не «накопить» полезно
  }
  int move = static_cast<int>(phase);
  if (move > slots) {
    move = slots;
  }
  if (move > 0) {
    phase -= static_cast<float>(move);
  }

  // `block` — позиция предмета впереди после его сдвига (slots = за концом).
  // Идём от конца к началу: то, что впереди, уже окончательно стоит на месте.
  int block = slots;
  std::uint32_t moved = 0;
  std::uint32_t stacks = 0;
  std::uint64_t units = 0;

  for (int i = slots - 1; i >= 0; --i) {
    const std::size_t slot = static_cast<std::size_t>(i);
    const ItemStack& stack = segment.slots[slot];
    if (!occupied(stack)) {
      continue;
    }
    ++stacks;
    units += stack.count;

    int target = i + move;
    if (target > block - 1) {
      target = block - 1; // не дальше, чем за предметом впереди
    }
    if (target < i) {
      target = i; // назад не двигаем (на случай переполнения block)
    }
    if (target > i) {
      segment.slots[static_cast<std::size_t>(target)] = stack;
      segment.slots[slot] = ItemStack{};
      ++moved;
    }
    block = target;
  }

  result.moved_stacks = moved;
  result.stacks = stacks;
  result.units = units;
  return result;
}

ShiftResult recount(const BeltSegment& segment) noexcept {
  // Второй проход по слотам без записи: используется для статистики после
  // правок извне (BeltSystem::segment) и при добавлении сегмента.
  ShiftResult result;
  const int slots = segment_slots(segment);
  for (int i = 0; i < slots; ++i) {
    const ItemStack& stack = segment.slots[static_cast<std::size_t>(i)];
    if (!occupied(stack)) {
      continue;
    }
    ++result.stacks;
    result.units += stack.count;
  }
  return result;
}

bool inserter_accepts(const Inserter& inserter, const ItemStack& stack, TagMatcher matcher,
                      void* context) noexcept {
  return filter_accepts(inserter.filter_item, inserter.tag_mask, stack, matcher, context);
}

bool valid_priority(std::uint8_t priority) noexcept {
  return priority >= Route::kHighestPriority && priority <= Route::kLowestPriority;
}

bool route_accepts(const Route& route, const ItemStack& stack, TagMatcher matcher,
                   void* context) noexcept {
  return filter_accepts(route.filter_item, route.tag_mask, stack, matcher, context);
}

bool inserter_tick(Inserter& inserter, float dt_seconds) noexcept {
  if (inserter.cooldown > 0.0f && dt_seconds > 0.0f) {
    inserter.cooldown -= dt_seconds;
    if (inserter.cooldown < 0.0f) {
      inserter.cooldown = 0.0f;
    }
  }
  return inserter.cooldown <= kCooldownEpsilon;
}

bool inserter_update(Inserter& inserter, float dt_seconds, BeltSegment& from, BeltSegment& to,
                     TagMatcher matcher, void* context) noexcept {
  if (!inserter_tick(inserter, dt_seconds)) {
    return false;
  }
  const int index = front_index(from);
  if (index < 0) {
    return false;
  }
  const std::size_t slot = static_cast<std::size_t>(index);
  const ItemStack stack = from.slots[slot];
  if (!inserter_accepts(inserter, stack, matcher, context)) {
    return false;
  }
  if (!insert_front(to, stack)) {
    return false; // приёмник занят: предмет остаётся на источнике
  }
  from.slots[slot] = ItemStack{}; // снимаем только после успешной укладки
  inserter.cooldown = kTransferSeconds;
  return true;
}

bool inserter_update(Inserter& inserter, float dt_seconds, BeltSegment& from,
                     std::vector<ItemStack>& dst, std::size_t capacity, TagMatcher matcher,
                     void* context) noexcept {
  if (!inserter_tick(inserter, dt_seconds)) {
    return false;
  }
  const int index = front_index(from);
  if (index < 0) {
    return false;
  }
  const std::size_t slot = static_cast<std::size_t>(index);
  const ItemStack stack = from.slots[slot];
  if (!inserter_accepts(inserter, stack, matcher, context)) {
    return false;
  }
  if (dst.size() >= capacity) {
    return false; // контейнер/станок полон
  }
  dst.push_back(stack);
  from.slots[slot] = ItemStack{};
  inserter.cooldown = kTransferSeconds;
  return true;
}

// --- Подземные ленты -------------------------------------------------------

Vec3i step_tile(Vec3i pos, std::uint8_t direction, int steps) noexcept {
  switch (direction) {
  case 0:
    pos.x = static_cast<std::int16_t>(static_cast<int>(pos.x) + steps);
    break;
  case 1:
    pos.y = static_cast<std::int16_t>(static_cast<int>(pos.y) + steps);
    break;
  case 2:
    pos.x = static_cast<std::int16_t>(static_cast<int>(pos.x) - steps);
    break;
  case 3:
    pos.y = static_cast<std::int16_t>(static_cast<int>(pos.y) - steps);
    break;
  default:
    break; // направление вне 0..3: не двигаем
  }
  return pos;
}

int underground_distance(const UndergroundBelt& belt) noexcept {
  if (belt.direction > 3 || belt.exit.z != belt.entrance.z) {
    return -1;
  }
  const int dx = static_cast<int>(belt.exit.x) - static_cast<int>(belt.entrance.x);
  const int dy = static_cast<int>(belt.exit.y) - static_cast<int>(belt.entrance.y);
  int steps = -1;
  switch (belt.direction) {
  case 0:
    if (dy == 0) {
      steps = dx;
    }
    break;
  case 1:
    if (dx == 0) {
      steps = dy;
    }
    break;
  case 2:
    if (dy == 0) {
      steps = -dx;
    }
    break;
  case 3:
    if (dx == 0) {
      steps = -dy;
    }
    break;
  default:
    break;
  }
  if (steps < 1 || steps > UndergroundBelt::kMaxDistanceTiles) {
    return -1;
  }
  return steps;
}

bool underground_valid(const UndergroundBelt& belt) noexcept {
  return underground_distance(belt) >= 0;
}

bool underground_insert(UndergroundBelt& belt, const ItemStack& stack) noexcept {
  if (belt.carrying || !occupied(stack)) {
    return false;
  }
  belt.cargo = stack;
  belt.progress = 0.0f;
  belt.carrying = true;
  return true;
}

bool underground_update(UndergroundBelt& belt, float dt_seconds, BeltSegment& exit) noexcept {
  if (!belt.carrying) {
    return false;
  }
  const int distance = underground_distance(belt);
  if (distance < 0) {
    return false; // битая пара: груз стоит, но не теряется
  }
  const float transit_seconds = static_cast<float>(distance) / kSpeedTilesPerSec;
  if (!(dt_seconds > 0.0f)) {
    dt_seconds = 0.0f;
  }
  belt.progress += transit_seconds > 0.0f ? dt_seconds / transit_seconds : 1.0f;
  if (belt.progress < 1.0f) {
    return false;
  }
  belt.progress = 1.0f; // выход занят — ждём на выходе, не снимая груз
  if (!insert_front(exit, belt.cargo)) {
    return false;
  }
  belt.cargo = ItemStack{};
  belt.progress = 0.0f;
  belt.carrying = false;
  return true;
}

bool underground_transfer(UndergroundBelt& belt, float dt_seconds, BeltSegment& from,
                          BeltSegment& to) noexcept {
  const bool delivered = underground_update(belt, dt_seconds, to);
  if (&from == &to || belt.carrying) {
    return delivered;
  }
  const int index = front_index(from);
  if (index >= 0) {
    const std::size_t slot = static_cast<std::size_t>(index);
    const ItemStack stack = from.slots[slot];
    if (underground_insert(belt, stack)) {
      from.slots[slot] = ItemStack{}; // снимаем только после успешной укладки
    }
  }
  return delivered;
}

// --- BeltSystem -----------------------------------------------------------

BeltSystem::BeltSystem(std::size_t segment_capacity) {
  segments_.reserve(segment_capacity);
  phases_.reserve(segment_capacity);
  groups_.reserve(segment_capacity);
  underground_.reserve(segment_capacity);
}

std::uint32_t BeltSystem::add_segment(const BeltSegment& segment) {
  const std::uint32_t index = static_cast<std::uint32_t>(segments_.size());
  segments_.push_back(segment);
  phases_.push_back(0.0f);
  stats_.segments = static_cast<std::uint32_t>(segments_.size());

  const ShiftResult counts = belts::recount(segment);
  stats_.stacks += counts.stacks;
  stats_.units += counts.units;
  return index;
}

BeltSegment* BeltSystem::segment(std::uint32_t index) noexcept {
  return index < segments_.size() ? &segments_[index] : nullptr;
}

const BeltSegment* BeltSystem::segment(std::uint32_t index) const noexcept {
  return index < segments_.size() ? &segments_[index] : nullptr;
}

BeltSystem::Group& BeltSystem::group_for(std::uint32_t from) {
  for (Group& group : groups_) {
    if (group.from == from) {
      return group;
    }
  }
  Group created;
  created.from = from;
  groups_.push_back(std::move(created));
  return groups_.back();
}

void BeltSystem::rebuild_bands(Group& group) noexcept {
  // Маршруты отсортированы по priority, поэтому полоса — непрерывный отрезок.
  std::size_t index = 0;
  for (std::uint8_t band = 0; band < Route::kPriorityLevels; ++band) {
    const std::uint8_t priority = static_cast<std::uint8_t>(band + 1);
    const std::size_t begin = index;
    while (index < group.routes.size() && group.routes[index].priority == priority) {
      ++index;
    }
    group.bands[band].begin = static_cast<std::uint32_t>(begin);
    group.bands[band].count = static_cast<std::uint32_t>(index - begin);
    if (group.cursors[band] >= group.bands[band].count) {
      group.cursors[band] = 0; // полоса сузилась — курсор по кругу
    }
  }
}

bool BeltSystem::add_link(std::uint32_t from, std::uint32_t to) {
  return add_route(from, to, kInvalidDef, 0, kDefaultPriority);
}

bool BeltSystem::add_route(std::uint32_t from, std::uint32_t to, DefId filter_item,
                           std::uint64_t tag_mask, std::uint8_t priority) {
  if (from == to || from >= segments_.size() || to >= segments_.size()) {
    return false;
  }
  if (!valid_priority(priority)) {
    return false;
  }
  Route route;
  route.from = from;
  route.to = to;
  route.filter_item = filter_item;
  route.tag_mask = tag_mask;
  route.priority = priority;
  route.enabled = true;

  Group& group = group_for(from);
  // Вставка перед первым маршрутом строго худшего приоритета: внутри полосы
  // сохраняется порядок вызовов, то есть прежний порядок split-выходов.
  std::size_t position = group.routes.size();
  for (std::size_t i = 0; i < group.routes.size(); ++i) {
    if (group.routes[i].priority > priority) {
      position = i;
      break;
    }
  }
  group.routes.insert(group.routes.begin() + static_cast<std::ptrdiff_t>(position), route);
  rebuild_bands(group);
  return true;
}

bool BeltSystem::set_route_enabled(std::uint32_t from, std::uint32_t to, bool enabled) {
  for (Group& group : groups_) {
    if (group.from != from) {
      continue;
    }
    bool touched = false;
    for (Route& route : group.routes) {
      if (route.to == to) {
        route.enabled = enabled;
        touched = true;
      }
    }
    return touched;
  }
  return false;
}

void BeltSystem::clear_routes() {
  groups_.clear();
}

bool BeltSystem::add_underground(std::uint32_t from, std::uint32_t to) {
  if (from == to || from >= segments_.size() || to >= segments_.size()) {
    return false;
  }
  const BeltSegment& source = segments_[from];
  const BeltSegment& destination = segments_[to];
  if (segment_slots(source) <= 0) {
    return false; // пустой/битый сегмент: входа нет
  }
  if (source.direction > 3) {
    return false;
  }

  // Вход — тайл сразу за концом источника; выход — первый тайл приёмника.
  const int length = source.length > BeltSegment::MAX_LEN ? BeltSegment::MAX_LEN : source.length;
  const int last_tile = length - 1;
  const Vec3i entrance = step_tile(source.start, source.direction, last_tile + 1);

  UndergroundBelt belt;
  belt.entrance = entrance;
  belt.exit = destination.start;
  belt.direction = source.direction;
  if (!underground_valid(belt)) {
    return false; // не по оси, дальше 4 тайлов или другой z
  }

  UndergroundLink link;
  link.from = from;
  link.to = to;
  link.belt = belt;
  underground_.push_back(link);
  return true;
}

const UndergroundBelt* BeltSystem::underground(std::size_t index) const noexcept {
  return index < underground_.size() ? &underground_[index].belt : nullptr;
}

void BeltSystem::set_tag_matcher(TagMatcher matcher, void* context) noexcept {
  tag_matcher_ = matcher;
  tag_context_ = context;
}

std::size_t BeltSystem::route_count() const noexcept {
  std::size_t count = 0;
  for (const Group& group : groups_) {
    count += group.routes.size();
  }
  return count;
}

std::size_t BeltSystem::link_count() const noexcept {
  return route_count();
}

void BeltSystem::tick(float dt_seconds) {
  std::uint32_t moved = 0;
  std::uint32_t stacks = 0;
  std::uint64_t units = 0;

  for (std::size_t i = 0; i < segments_.size(); ++i) {
    const ShiftResult shifted = advance(segments_[i], phases_[i], dt_seconds);
    moved += shifted.moved_stacks;
    stacks += shifted.stacks;
    units += shifted.units;
  }

  stats_.moved_stacks = moved;
  stats_.stacks = stacks;
  stats_.units = units;

  // Подземные ленты тикают до обычных маршрутов: у источника с подземной
  // связью она имеет приоритет. Груз в пути не лежит на сегментах, поэтому в
  // stats().stacks/units попадает только после выдачи на выход.
  for (UndergroundLink& link : underground_) {
    if (underground_transfer(link.belt, dt_seconds, segments_[link.from], segments_[link.to])) {
      ++stats_.underground_deliveries;
    }
  }

  // Один перенос на источник за тик. Полосы приоритета идут от 1 к 5, внутри
  // полосы выходы чередуются курсором. Первый маршрут, который пропустил
  // предмет и нашёл свободный вход, забирает его; иначе предмет остаётся на
  // источнике (пробка). Merge: первый успевший занимает вход, остальные ждут.
  for (Group& group : groups_) {
    if (group.routes.empty()) {
      continue;
    }
    BeltSegment& from = segments_[group.from];
    const int index = front_index(from);
    if (index < 0) {
      continue; // предмет ещё не доехал до конца ленты
    }
    const std::size_t slot = static_cast<std::size_t>(index);
    const ItemStack stack = from.slots[slot];

    bool transferred = false;
    for (std::uint8_t band = 0; band < Route::kPriorityLevels && !transferred; ++band) {
      const Band& range = group.bands[band];
      if (range.count == 0) {
        continue;
      }
      std::uint32_t& cursor = group.cursors[band];
      for (std::uint32_t k = 0; k < range.count; ++k) {
        const std::uint32_t choice = range.begin + (cursor + k) % range.count;
        const Route& route = group.routes[choice];
        if (!route.enabled || !route_accepts(route, stack, tag_matcher_, tag_context_)) {
          continue;
        }
        if (!insert_front(segments_[route.to], stack)) {
          continue; // вход занят — пробка, пробуем следующий маршрут
        }
        from.slots[slot] = ItemStack{};
        cursor = (cursor + k + 1) % range.count;
        ++stats_.transfers;
        transferred = true;
        break;
      }
    }
  }

  ++stats_.ticks;
  stats_.segments = static_cast<std::uint32_t>(segments_.size());
}

void BeltSystem::recount() noexcept {
  std::uint32_t stacks = 0;
  std::uint64_t units = 0;
  for (const BeltSegment& segment_ref : segments_) {
    const ShiftResult counts = belts::recount(segment_ref);
    stacks += counts.stacks;
    units += counts.units;
  }
  stats_.stacks = stacks;
  stats_.units = units;
  stats_.segments = static_cast<std::uint32_t>(segments_.size());
}

} // namespace belts
} // namespace nd
