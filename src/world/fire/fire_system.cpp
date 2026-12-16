// ---------------------------------------------------------------------------
// src/world/fire/fire_system.cpp — шаг автомата огня/дыма/тепла (M9-FIRE-02).
//
// Зона: src/world/fire/** (AGENTS.md §2). См. fire_system.hpp — модель.
//
// Реализация без аллокаций в шаге: ячейки живут в одном векторе, индекс
// «тайл -> ячейка» — плотный массив по сетке, соседи читаются напрямую через
// World::at. Удаление ячеек — swap-remove в конце шага, поэтому ссылки внутри
// шага не держим (только индексы и локальные копии значений).
//
// M9-FIRE-02: ветер и его множители считаются один раз на шаг; топливо тайла
// ищется binary search по отсортированному списку (пустой список — одна
// проверка); рассеивание дыма идёт по ограниченной очереди позиций.
// ---------------------------------------------------------------------------

#include "fire_system.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace nd {

namespace {

// 6-соседство: тепло и огонь ходят по осям, диагонали не соединяются.
constexpr int kNeighborOffsets[6][3] = {{1, 0, 0},  {-1, 0, 0}, {0, 1, 0},
                                        {0, -1, 0}, {0, 0, 1},  {0, 0, -1}};

// Вода остужает тайл на 150 °C (1500 dk), но не ниже комнатной температуры.
constexpr float kWaterCoolingDk = 1500.0f;

// Материал «выгорел»: интенсивность падает линейно от 1.0 к 0.25, ниже не
// опускается — тлеющий тайл всё ещё греет и дымит.
constexpr float kMinIntensity = 0.25f;

// Дефолты, выводимые из MaterialDef (у материала в контракте нет
// flammability — берём умеренную долю; content переопределяет set_material()).
constexpr float kDefFlammability = 0.5f;
constexpr float kDefFuel = 60.0f;
constexpr float kDefBurnRate = 6.0f;
constexpr float kDefHeatDkPerS = 500.0f;

// Принудительное воспламенение (факел, магма) негорючего тайла.
constexpr float kForcedFuel = 10.0f;
constexpr float kForcedBurnRate = 2.0f;
constexpr float kForcedHeatDkPerS = 500.0f;

float clampf(float value, float lo, float hi) noexcept {
  return value < lo ? lo : (value > hi ? hi : value);
}

std::uint16_t round_dk(float value) noexcept {
  return static_cast<std::uint16_t>(value + 0.5f);
}

// kInvalidTemperatureDk (0xFFFF, "not tracked") — не 6553,4 K: во всех путях
// (теплопередача, нагрев, тушение, порог воспламенения) он читается как
// комнатная температура, иначе «неотслеживаемый» тайл считался бы сверхгорячим.
std::uint16_t normalize_temperature_dk(std::uint16_t value) noexcept {
  return value == kInvalidTemperatureDk ? kRoomTemperatureDk : value;
}

} // namespace

// ---------------------------------------------------------------------------
// SlotMap — открытая адресация slot -> index+1 (M46-FIRE-01)
// ---------------------------------------------------------------------------

std::size_t FireSystem::SlotMap::hash_key(std::size_t key) noexcept {
  // splitmix64 finalizer: линейные slot'ы сетки хорошо разводятся по таблице.
  std::uint64_t x = static_cast<std::uint64_t>(key) + 0x9E3779B97F4A7C15ull;
  x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
  x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
  x ^= x >> 31;
  return static_cast<std::size_t>(x);
}

void FireSystem::SlotMap::clear() noexcept {
  keys_.clear();
  values_.clear();
  count_ = 0;
}

void FireSystem::SlotMap::reserve(std::size_t expected) {
  std::size_t capacity = 16;
  while (capacity < expected * 2) {
    capacity <<= 1;
  }
  if (keys_.size() >= capacity) {
    return;
  }
  if (count_ != 0) {
    rehash(capacity);
    return;
  }
  keys_.assign(capacity, kEmpty);
  values_.assign(capacity, 0);
}

std::uint32_t FireSystem::SlotMap::find(std::size_t key) const noexcept {
  if (keys_.empty()) {
    return 0;
  }
  const std::size_t mask = keys_.size() - 1;
  std::size_t i = hash_key(key) & mask;
  while (true) {
    if (keys_[i] == kEmpty) {
      return 0;
    }
    if (keys_[i] == key) {
      return values_[i];
    }
    i = (i + 1) & mask;
  }
}

void FireSystem::SlotMap::place(std::size_t key, std::uint32_t value) noexcept {
  const std::size_t mask = keys_.size() - 1;
  std::size_t i = hash_key(key) & mask;
  while (keys_[i] != kEmpty && keys_[i] != key) {
    i = (i + 1) & mask;
  }
  if (keys_[i] == kEmpty) {
    keys_[i] = key;
    ++count_;
  }
  values_[i] = value;
}

void FireSystem::SlotMap::rehash(std::size_t min_capacity) {
  std::size_t capacity = 16;
  while (capacity < min_capacity) {
    capacity <<= 1;
  }
  std::vector<std::size_t> old_keys = std::move(keys_);
  std::vector<std::uint32_t> old_values = std::move(values_);
  keys_.assign(capacity, kEmpty);
  values_.assign(capacity, 0);
  count_ = 0;
  for (std::size_t i = 0; i < old_keys.size(); ++i) {
    if (old_keys[i] != kEmpty) {
      place(old_keys[i], old_values[i]);
    }
  }
}

void FireSystem::SlotMap::put(std::size_t key, std::uint32_t value) {
  if (keys_.empty()) {
    rehash(16);
  } else if ((count_ + 1) * 2 > keys_.size() && find(key) == 0) {
    rehash(keys_.size() * 2);
  }
  place(key, value);
}

bool FireSystem::SlotMap::erase(std::size_t key) noexcept {
  if (keys_.empty()) {
    return false;
  }
  const std::size_t mask = keys_.size() - 1;
  const std::size_t capacity = keys_.size();
  std::size_t i = hash_key(key) & mask;
  while (keys_[i] != kEmpty && keys_[i] != key) {
    i = (i + 1) & mask;
  }
  if (keys_[i] == kEmpty) {
    return false;
  }
  // Backward-shift: без tombstone'ов, иначе после многих испарений поиск
  // деградирует в линейный проход по могилам.
  std::size_t hole = i;
  std::size_t j = (hole + 1) & mask;
  while (keys_[j] != kEmpty) {
    const std::size_t ideal = hash_key(keys_[j]) & mask;
    if (((hole + capacity - ideal) & mask) < ((j + capacity - ideal) & mask)) {
      keys_[hole] = keys_[j];
      values_[hole] = values_[j];
      hole = j;
    }
    j = (j + 1) & mask;
  }
  keys_[hole] = kEmpty;
  values_[hole] = 0;
  --count_;
  return true;
}

// ---------------------------------------------------------------------------
// Настройка
// ---------------------------------------------------------------------------

void FireSystem::set_registry(const Registry& registry) {
  registry_ = registry;
  has_registry_ = true;
  // Выведенные из дефов записи перечитываем; явные (set_material) не трогаем.
  for (MaterialEntry& entry : by_material_) {
    if (!entry.explicit_set) {
      entry.resolved = false;
    }
  }
}

void FireSystem::set_material(DefId material, const MaterialFireProps& props) {
  if (material == kInvalidDef) {
    return;
  }
  if (material >= by_material_.size()) {
    by_material_.resize(static_cast<std::size_t>(material) + 1);
  }
  MaterialEntry& entry = by_material_[material];
  entry.props = props;
  entry.ignition_dk = props.ignition_k > 0.0f ? kelvin_to_dk(props.ignition_k) : 0;
  entry.resolved = true;
  entry.explicit_set = true;
}

const MaterialFireProps* FireSystem::material(DefId material) {
  if (material == kInvalidDef) {
    return nullptr;
  }
  (void)entry_for(material);
  // entry_for() мог вырастить by_material_ — индексируем заново.
  return &by_material_[material].props;
}

FireSystem::MaterialEntry FireSystem::entry_for(DefId material) {
  if (material == kInvalidDef) {
    return MaterialEntry{};
  }
  if (material >= by_material_.size()) {
    by_material_.resize(static_cast<std::size_t>(material) + 1);
  }
  MaterialEntry& entry = by_material_[material];
  if (entry.resolved) {
    return entry;
  }

  // Первое обращение: либо выводим из MaterialDef, либо фиксируем «не горит».
  entry.resolved = true;
  entry.ignition_dk = 0;
  entry.props = MaterialFireProps{};

  const MaterialDef* def = has_registry_ ? registry_.material(material) : nullptr;
  if (def != nullptr && def->ignition_k > 0.0f) {
    entry.props.ignition_k = def->ignition_k;
    entry.props.fuel = kDefFuel;
    entry.props.burn_rate = kDefBurnRate;
    entry.props.heat_dk_per_s = kDefHeatDkPerS;
    entry.props.flammability = kDefFlammability;
    entry.ignition_dk = kelvin_to_dk(static_cast<double>(def->ignition_k));
  }
  return entry;
}

// ---------------------------------------------------------------------------
// Ветер и топливо тайла (M9-FIRE-02)
// ---------------------------------------------------------------------------

float FireSystem::wind_speed() const noexcept {
  return std::sqrt(wind_.x * wind_.x + wind_.y * wind_.y);
}

float FireSystem::spread_wind_factor(int dx, int dy, float dir_x, float dir_y,
                                     float speed_norm) const noexcept {
  if (speed_norm <= 0.0f) {
    return 1.0f;
  }
  const float dot = static_cast<float>(dx) * dir_x + static_cast<float>(dy) * dir_y;
  return clampf(1.0f + options_.wind_spread_gain * dot * speed_norm, options_.wind_min_factor,
                options_.wind_max_factor);
}

float FireSystem::smoke_wind_factor(int dx, int dy, float dir_x, float dir_y,
                                    float speed_norm) const noexcept {
  if (speed_norm <= 0.0f) {
    return 1.0f;
  }
  const float dot = static_cast<float>(dx) * dir_x + static_cast<float>(dy) * dir_y;
  return clampf(1.0f + options_.wind_smoke_gain * dot * speed_norm, 0.0f,
                options_.wind_smoke_max_factor);
}

float FireSystem::lookup_tile_fuel(std::size_t slot) const noexcept {
  if (tile_fuel_.empty()) {
    return kNoTileFuel;
  }
  // O(1) по хеш-индексу: список может быть заполнен на 16k записей, а
  // соседский hot path зовёт эту функцию до 60k раз за тик.
  const std::uint32_t index = tile_fuel_map_.find(slot);
  if (index == 0) {
    return kNoTileFuel;
  }
  return tile_fuel_[index - 1].fuel;
}

bool FireSystem::tile_fuel_zero_at(std::size_t slot) const noexcept {
  const std::size_t word = slot >> 6;
  return word < tile_fuel_zero_bits_.size() &&
         (tile_fuel_zero_bits_[word] & (std::uint64_t{1} << (slot & 63))) != 0;
}

void FireSystem::set_tile_fuel_zero(std::size_t slot, bool zero) noexcept {
  const std::size_t word = slot >> 6;
  if (word >= tile_fuel_zero_bits_.size()) {
    return;
  }
  const std::uint64_t bit = std::uint64_t{1} << (slot & 63);
  if (zero) {
    tile_fuel_zero_bits_[word] |= bit;
  } else {
    tile_fuel_zero_bits_[word] &= ~bit;
  }
}

void FireSystem::set_tile_fuel(const World& world, Vec3i pos, float fuel) {
  if (!world.in_bounds(pos)) {
    return;
  }
  ensure_grid(world);
  const std::size_t slot = linear(pos);
  const std::uint32_t found = tile_fuel_map_.find(slot);

  // NaN тоже снимает переопределение: сравнение с NaN ложно.
  if (!(fuel > kNoTileFuel)) {
    if (found != 0) {
      const std::size_t index = static_cast<std::size_t>(found - 1);
      tile_fuel_map_.erase(slot);
      if (index + 1 != tile_fuel_.size()) {
        tile_fuel_[index] = tile_fuel_.back();
        tile_fuel_map_.put(tile_fuel_[index].slot, static_cast<std::uint32_t>(index + 1));
      }
      tile_fuel_.pop_back();
      set_tile_fuel_zero(slot, false);
    }
    return;
  }
  if (found != 0) {
    tile_fuel_[static_cast<std::size_t>(found - 1)].fuel = fuel;
    set_tile_fuel_zero(slot, fuel == 0.0f);
    return;
  }
  const std::size_t index = tile_fuel_.size();
  tile_fuel_.push_back(TileFuelEntry{slot, fuel});
  tile_fuel_map_.put(slot, static_cast<std::uint32_t>(index + 1));
  set_tile_fuel_zero(slot, fuel == 0.0f);
}

float FireSystem::tile_fuel(const World& world, Vec3i pos) const noexcept {
  if (world.size.x != size_.x || world.size.y != size_.y || world.size.z != size_.z ||
      !in_grid(pos)) {
    return kNoTileFuel;
  }
  return lookup_tile_fuel(linear(pos));
}

// ---------------------------------------------------------------------------
// Пожарные: тушение и firebreak (M46-FIRE-01)
// ---------------------------------------------------------------------------

bool FireSystem::damp_present_at(std::size_t slot) const noexcept {
  const std::size_t word = slot >> 6;
  return word < damp_bits_.size() && (damp_bits_[word] & (std::uint64_t{1} << (slot & 63))) != 0;
}

void FireSystem::set_damp_present(std::size_t slot, bool present) noexcept {
  const std::size_t word = slot >> 6;
  if (word >= damp_bits_.size()) {
    return;
  }
  const std::uint64_t bit = std::uint64_t{1} << (slot & 63);
  if (present) {
    damp_bits_[word] |= bit;
  } else {
    damp_bits_[word] &= ~bit;
  }
}

float FireSystem::damp_water_at(std::size_t slot) const noexcept {
  if (damp_.empty()) {
    return 0.0f;
  }
  if (!damp_present_at(slot)) {
    return 0.0f;
  }
  // O(1) по хеш-индексу вместо binary search по 16k мокрых тайлов.
  const std::uint32_t index = damp_map_.find(slot);
  if (index == 0) {
    return 0.0f;
  }
  return damp_[index - 1].water;
}

float FireSystem::damp_water(const World& world, Vec3i pos) const noexcept {
  if (world.size.x != size_.x || world.size.y != size_.y || world.size.z != size_.z ||
      !in_grid(pos)) {
    return 0.0f;
  }
  return damp_water_at(linear(pos));
}

void FireSystem::erase_damp_at(std::size_t index) {
  const std::size_t slot = damp_[index].slot;
  damp_map_.erase(slot);
  set_damp_present(slot, false);
  if (index + 1 != damp_.size()) {
    damp_[index] = damp_.back();
    damp_map_.put(damp_[index].slot, static_cast<std::uint32_t>(index + 1));
  }
  damp_.pop_back();
}

void FireSystem::erase_hot_at(std::size_t index) {
  const std::size_t slot = hot_[index].slot;
  const std::uint32_t chunk = hot_[index].chunk;
  hot_map_.erase(slot);
  if (chunk < hot_chunk_counts_.size() && --hot_chunk_counts_[chunk] == 0) {
    const std::uint32_t list_pos = hot_chunk_slots_[chunk];
    if (list_pos != 0) {
      const std::size_t list_index = static_cast<std::size_t>(list_pos - 1);
      const std::uint32_t moved = hot_chunks_.back();
      hot_chunks_[list_index] = moved;
      hot_chunk_slots_[moved] = list_pos;
      hot_chunks_.pop_back();
      hot_chunk_slots_[chunk] = 0;
    }
  }
  if (index + 1 != hot_.size()) {
    hot_[index] = hot_.back();
    hot_map_.put(hot_[index].slot, static_cast<std::uint32_t>(index + 1));
  }
  hot_.pop_back();
}

void FireSystem::add_hot(Vec3i pos, std::size_t slot, Tile* tile) {
  // Переполнение: список не растёт, новые горячие тайлы не остывают. Уже
  // зарегистрированный тайл при этом не дублируется.
  if (hot_.size() >= options_.max_hot_tiles) {
    return;
  }
  if (hot_map_.find(slot) != 0) {
    return;
  }
  if (hot_.empty()) {
    // Первый горячий тайл: резервируем под предел списка, чтобы переполнение
    // в первом же шаге не делало серию rehash/аллокаций в горячем пути.
    const std::size_t reserve_count = std::min(options_.max_hot_tiles, kFireMaxHotTiles);
    hot_.reserve(reserve_count);
    hot_map_.reserve(reserve_count);
  }
  const std::size_t cx = static_cast<std::size_t>(pos.x) >> 4;
  const std::size_t cy = static_cast<std::size_t>(pos.y) >> 4;
  const std::size_t cz = static_cast<std::size_t>(pos.z) >> 4;
  const std::uint32_t chunk =
      static_cast<std::uint32_t>((cz * hot_chunks_y_ + cy) * hot_chunks_x_ + cx);
  if (chunk < hot_chunk_counts_.size()) {
    if (hot_chunk_counts_[chunk]++ == 0) {
      hot_chunks_.push_back(chunk);
      hot_chunk_slots_[chunk] = static_cast<std::uint32_t>(hot_chunks_.size());
    }
  }
  const std::size_t index = hot_.size();
  hot_.push_back(HotEntry{slot, tile, chunk});
  hot_map_.put(slot, static_cast<std::uint32_t>(index + 1));
}

void FireSystem::remove_hot(std::size_t slot) {
  if (hot_.empty()) {
    return;
  }
  const std::uint32_t found = hot_map_.find(slot);
  if (found != 0) {
    erase_hot_at(static_cast<std::size_t>(found - 1));
  }
}

void FireSystem::sync_hot(Vec3i pos, std::size_t slot, Tile& tile) {
  if (normalize_temperature_dk(tile.temperature_dk) > kRoomTemperatureDk) {
    add_hot(pos, slot, &tile);
  } else {
    remove_hot(slot);
  }
}

void FireSystem::cool_hot(World& world, float dt_seconds) {
  if (hot_.empty() || options_.max_hot_tiles == 0 || !(options_.cooldown_dk_per_s > 0.0f) ||
      !(dt_seconds > 0.0f)) {
    return;
  }
  const float drop = options_.cooldown_dk_per_s * dt_seconds;
  const float room = static_cast<float>(kRoomTemperatureDk);
  // dirty-флаг у чанка один, а mark_dirty() дорогой (ensure_storage/LRU):
  // помечаем каждый чанк с hot_-тайлами один раз за шаг.
  for (const std::uint32_t chunk : hot_chunks_) {
    const std::size_t cx = chunk % hot_chunks_x_;
    const std::size_t rest = chunk / hot_chunks_x_;
    const std::size_t cy = rest % hot_chunks_y_;
    const std::size_t cz = rest / hot_chunks_y_;
    mark_tile_dirty(world,
                    Vec3i{static_cast<std::int16_t>(cx * 16), static_cast<std::int16_t>(cy * 16),
                          static_cast<std::int16_t>(cz * 16)});
  }
  std::size_t i = 0;
  while (i < hot_.size()) {
    const std::size_t slot = hot_[i].slot;
    // Горящая (или мёртвая до compact()) ячейка: остывание её не трогает.
    if (!index_.empty() && index_[slot] != 0) {
      ++i;
      continue;
    }
    Tile* tile = hot_[i].tile;
    if (tile == nullptr) {
      erase_hot_at(i);
      continue;
    }
    const std::uint16_t current = tile->temperature_dk;
    // kInvalidTemperatureDk ("not tracked") не convert'им в комнату: просто
    // убираем из горячих, ничего не записывая в тайл.
    if (current == kInvalidTemperatureDk || current <= kRoomTemperatureDk) {
      erase_hot_at(i);
      continue;
    }
    const float cooled = static_cast<float>(current) - drop;
    if (cooled <= room) {
      tile->temperature_dk = kRoomTemperatureDk;
      erase_hot_at(i);
      continue;
    }
    tile->temperature_dk = static_cast<std::uint16_t>(cooled + 0.5f);
    ++i;
  }
}

DouseResult FireSystem::douse_with_result(World& world, Vec3i pos, float units) {
  if (!(units > 0.0f) || !world.in_bounds(pos)) {
    return DouseResult::Invalid;
  }
  ensure_grid(world);
  const float max_water = options_.douse_max_water;
  if (!(max_water > 0.0f)) {
    return DouseResult::Disabled;
  }

  const std::size_t slot = linear(pos);
  const std::uint32_t found = damp_map_.find(slot);
  std::size_t index = 0;
  if (found == 0) {
    if (damp_.size() >= options_.max_damp_tiles) {
      return DouseResult::Full;
    }
    index = damp_.size();
    damp_.push_back(DampEntry{slot, 0.0f});
    damp_map_.put(slot, static_cast<std::uint32_t>(index + 1));
    set_damp_present(slot, true);
  } else {
    index = static_cast<std::size_t>(found - 1);
  }

  // Мокрость не превышает потолка: излишек воды уходит впустую (как вода,
  // вылитая на уже промокшую землю), а не копится бесконечно.
  DampEntry& entry = damp_[index];
  const float added = std::min(units, max_water - entry.water);
  if (!(added > 0.0f)) {
    return DouseResult::Saturated;
  }
  entry.water += added;

  Tile& tile = world.at(pos);
  const std::uint16_t current = normalize_temperature_dk(tile.temperature_dk);
  float cooled = static_cast<float>(current) - options_.douse_cooling_dk_per_unit * added;
  if (cooled < static_cast<float>(kRoomTemperatureDk)) {
    cooled = static_cast<float>(kRoomTemperatureDk);
  }
  tile.temperature_dk = round_dk(cooled);
  mark_tile_dirty(world, pos);

  // Накопленной воды хватило на струю — горящий тайл тушится сразу. Ячейка
  // может быть уже dead (тушение вне шага), поэтому проверяем alive.
  if (options_.douse_extinguish_water > 0.0f && entry.water >= options_.douse_extinguish_water) {
    const std::int32_t cell_slot = index_[slot];
    if (cell_slot != 0 && cells_[static_cast<std::size_t>(cell_slot - 1)].alive) {
      const std::size_t cell_index = static_cast<std::size_t>(cell_slot - 1);
      extinguish(world, cell_index, tile, false);
      // Убираем ячейку из активного множества сразу: иначе index_ держит
      // мёртвую ячейку до следующего tick(), и ignite() до шага молча
      // возвращает false, хотя burning() уже false. remove_cell — O(1).
      remove_cell(cell_index);
      entry.water = std::max(0.0f, entry.water - options_.douse_extinguish_water);
    }
  }
  if (entry.water <= 0.0f) {
    erase_damp_at(index);
  }
  // Политый тайл выше комнаты остывает дальше; если вода (или тушение) уже
  // остудили его до комнаты — убираем из hot_, чтобы не копить мёртвые записи.
  sync_hot(pos, slot, tile);
  return DouseResult::Ok;
}

bool FireSystem::douse(World& world, Vec3i pos, float units) {
  return douse_with_result(world, pos, units) == DouseResult::Ok;
}

void FireSystem::evaporate_damp(float dt_seconds) {
  if (damp_.empty()) {
    return;
  }
  const float rate = options_.damp_evaporation_per_tick;
  if (!(rate > 0.0f) || !(dt_seconds > 0.0f)) {
    return;
  }
  const float drop = rate * dt_seconds;
  // Dense-вектор без порядка: высохший тайл убираем swap-remove'ом O(1),
  // индекс в SlotMap правит erase_damp_at().
  std::size_t i = 0;
  while (i < damp_.size()) {
    const float water = damp_[i].water - drop;
    if (water > 0.0f) {
      damp_[i].water = water;
      ++i;
    } else {
      erase_damp_at(i);
    }
  }
}

// ---------------------------------------------------------------------------
// Запуск
// ---------------------------------------------------------------------------

bool FireSystem::ignite(World& world, Vec3i pos, bool force) {
  if (!world.in_bounds(pos)) {
    return false;
  }
  ensure_grid(world);
  const std::size_t slot = linear(pos);
  if (index_[slot] != 0) {
    return false;
  }
  // Мокрый тайл — firebreak: без force ручное воспламенение не проходит.
  if (!force && damp_water_at(slot) > 0.0f) {
    return false;
  }

  Tile& tile = world.at(pos);
  MaterialEntry entry = entry_for(static_cast<DefId>(tile.material));
  if (!entry.flammable()) {
    if (!force) {
      return false;
    }
    MaterialFireProps props;
    props.fuel = kForcedFuel;
    props.burn_rate = kForcedBurnRate;
    props.heat_dk_per_s = kForcedHeatDkPerS;
    entry.props = props;
    entry.ignition_dk = 0;
    entry.resolved = true;
  }
  return ignite_cell(world, pos, entry, normalize_temperature_dk(tile.temperature_dk));
}

void FireSystem::update(World& world, float dt_seconds) {
  // NaN-safe: любое неположительное или NaN dt просто игнорируется.
  if (!(dt_seconds > 0.0f)) {
    return;
  }
  const float step_seconds =
      options_.tick_seconds > 0.0f ? options_.tick_seconds : kFireTickSeconds;
  accumulator_ += dt_seconds;

  int steps = 0;
  // Допуск гасит накопленную float-ошибку (0.1f + 0.2f + ...), чтобы шаг не
  // съедался округлением.
  while (accumulator_ + 1e-5f >= step_seconds) {
    step_once(world, step_seconds);
    accumulator_ -= step_seconds;
    if (++steps >= kFireMaxStepsPerUpdate) {
      accumulator_ = 0.0f; // догонять паузу бесконечными шагами нельзя
      break;
    }
  }
}

void FireSystem::tick(World& world) {
  const float step_seconds =
      options_.tick_seconds > 0.0f ? options_.tick_seconds : kFireTickSeconds;
  step_once(world, step_seconds);
}

void FireSystem::mark_tile_dirty(World& world, Vec3i pos) {
  if (!in_step_) {
    world.mark_dirty(pos);
    return;
  }
  const std::size_t cx = static_cast<std::size_t>(pos.x) >> 4;
  const std::size_t cy = static_cast<std::size_t>(pos.y) >> 4;
  const std::size_t cz = static_cast<std::size_t>(pos.z) >> 4;
  const std::size_t chunk = (cz * hot_chunks_y_ + cy) * hot_chunks_x_ + cx;
  const std::size_t word = chunk >> 6;
  const std::uint64_t bit = std::uint64_t{1} << (chunk & 63);
  if (word < dirty_bits_.size() && (dirty_bits_[word] & bit) == 0) {
    dirty_bits_[word] |= bit;
    world.mark_dirty(pos);
  }
}

void FireSystem::step_once(World& world, float dt_seconds) {
  // Пустой шаг не трогает сетку: ensure_grid() не выделяет index_ до первого
  // ignite()/douse()/set_tile_fuel() (M47-FIRE-01), ticks_ при этом растёт.
  if (cells_.empty() && damp_.empty() && hot_.empty() && tile_fuel_.empty() &&
      fading_smoke_.empty()) {
    ++ticks_;
    return;
  }
  ensure_grid(world);
  ++ticks_;
  if (!dirty_bits_.empty()) {
    std::fill(dirty_bits_.begin(), dirty_bits_.end(), std::uint64_t{0});
  }
  in_step_ = true;

  // Дым рассеивается независимо от того, остались ли горящие ячейки: после
  // выгорания пожар закончился, а концентрация должна успеть скатиться.
  decay_smoke(world);
  // Мокрость пожарных сохнет даже без огня: firebreak — временная мера.
  evaporate_damp(dt_seconds);
  // Горячие негорящие тайлы остывают к комнате; горящие ячейки пропускаются.
  cool_hot(world, dt_seconds);

  if (cells_.empty()) {
    in_step_ = false;
    return;
  }

  // Ветер на этот шаг: направление и нормированная скорость считаются один
  // раз, а не на каждого соседа. При нулевом ветре множители равны 1.0f, и
  // поведение совпадает с M9-FIRE-01.
  const float wind_speed_mps = std::sqrt(wind_.x * wind_.x + wind_.y * wind_.y);
  const float full_speed = options_.wind_full_speed_mps;
  float wind_speed_norm = 0.0f;
  float wind_dir_x = 0.0f;
  float wind_dir_y = 0.0f;
  if (wind_speed_mps > 0.0f && full_speed > 0.0f) {
    wind_speed_norm = clampf(wind_speed_mps / full_speed, 0.0f, 1.0f);
    wind_dir_x = wind_.x / wind_speed_mps;
    wind_dir_y = wind_.y / wind_speed_mps;
  }

  // Новые ячейки (воспламенение соседей) обрабатываются со следующего шага:
  // снимок размера отделяет «уже горящие» от «только что зажжённых».
  const std::size_t snapshot = cells_.size();
  for (std::size_t i = 0; i < snapshot; ++i) {
    if (!cells_[i].alive) {
      continue;
    }
    const Vec3i pos = cells_[i].pos;
    Tile& tile = world.at(pos);

    // Вода тушит первой: мокрый тайл не горит и не копит тепло.
    if (liquid_extinguishes(tile)) {
      extinguish(world, i, tile, true);
      continue;
    }

    const float intensity = cells_[i].intensity;

    // Топливо убывает пропорционально интенсивности и скорости горения.
    const float fuel = cells_[i].fuel - cells_[i].burn_rate * intensity * dt_seconds;
    if (fuel <= 0.0f) {
      cells_[i].fuel = 0.0f;
      burnout(world, i, tile);
      continue;
    }
    const float fuel_max = cells_[i].fuel_max > 0.0f ? cells_[i].fuel_max : 1.0f;
    cells_[i].fuel = fuel;
    cells_[i].intensity =
        kMinIntensity + (1.0f - kMinIntensity) * clampf(fuel / fuel_max, 0.0f, 1.0f);

    // Тепло в самом тайле и дым. Параметры взяты при воспламенении (ячейка),
    // поэтому смена таблицы материалов не «перезапускает» пожар.
    raise_temperature(tile, cells_[i].heat_dk_per_s * cells_[i].intensity * dt_seconds);
    if (add_smoke(tile, options_.smoke_per_tick)) {
      mark_tile_dirty(world, pos);
    }

    // Ожог: первый раз сразу, дальше — по интервалу, пока тайл горячий.
    // 0 в burn_hazard_repeat_ticks сохраняет старое поведение «один раз».
    if (tile.temperature_dk >= options_.burn_hazard_dk) {
      if (!cells_[i].hazard_reported) {
        cells_[i].hazard_reported = true;
        cells_[i].hazard_cooldown = options_.burn_hazard_repeat_ticks;
        push_event(FireEvent{pos, FireEventKind::BurnHazard, tile.temperature_dk, cells_[i].fuel});
      } else if (options_.burn_hazard_repeat_ticks > 0) {
        if (cells_[i].hazard_cooldown > 0) {
          --cells_[i].hazard_cooldown;
        }
        if (cells_[i].hazard_cooldown == 0) {
          cells_[i].hazard_cooldown = options_.burn_hazard_repeat_ticks;
          push_event(
              FireEvent{pos, FireEventKind::BurnHazard, tile.temperature_dk, cells_[i].fuel});
        }
      }
    }
    mark_tile_dirty(world, pos);

    // Соседи: дым, тепло, воспламенение.
    const std::uint16_t source_dk = normalize_temperature_dk(tile.temperature_dk);
    for (const auto& offset : kNeighborOffsets) {
      const int nx = static_cast<int>(pos.x) + offset[0];
      const int ny = static_cast<int>(pos.y) + offset[1];
      const int nz = static_cast<int>(pos.z) + offset[2];
      if (nx < 0 || ny < 0 || nz < 0 || nx >= size_.x || ny >= size_.y || nz >= size_.z) {
        continue;
      }
      const Vec3i next{static_cast<std::int16_t>(nx), static_cast<std::int16_t>(ny),
                       static_cast<std::int16_t>(nz)};
      const std::size_t neighbour_slot = linear(next);
      // Горящий сосед уже имеет собственный источник тепла и дыма: не тратим
      // на него ни чтение тайла, ни теплопередачу (иначе O(6 * активных) на
      // плотном пожаре читает одни и те же тайлы дважды за шаг).
      if (index_[neighbour_slot] != 0) {
        continue;
      }
      Tile& neighbour = world.at(next);

      // Стены/камень (`Tile::flags` бит 0) непроницаемы: сквозь них не идут ни
      // дым, ни тепло, ни воспламенение — как у gas/pressure-модулей.
      if (blocking(neighbour)) {
        continue;
      }

      // Ветер задаёт горизонтальное направление, конвекция — вертикальное:
      // дым поднимается (z+) и слабее опускается (z-), M46-FIRE-01.
      const bool horizontal = offset[2] == 0;
      const float smoke_factor =
          horizontal
              ? smoke_wind_factor(offset[0], offset[1], wind_dir_x, wind_dir_y, wind_speed_norm)
              : (offset[2] > 0 ? std::max(0.0f, options_.smoke_rise_factor)
                               : std::max(0.0f, options_.smoke_sink_factor));
      const int smoke_amount =
          static_cast<int>(static_cast<float>(options_.smoke_spread) * smoke_factor + 0.5f);
      bool changed =
          add_smoke(neighbour, static_cast<std::uint8_t>(smoke_amount > 255 ? 255 : smoke_amount));
      if (conduct(neighbour, source_dk)) {
        changed = true;
        // Прогретый сосед попадает в hot_ (O(1)); при переполнении списка
        // добавление не делается вовсе — лишний поиск в горячем пути не нужен.
        if (hot_.size() < options_.max_hot_tiles) {
          sync_hot(next, neighbour_slot, neighbour);
        }
      }
      if (changed) {
        mark_tile_dirty(world, next);
      }

      // Отсекаем то, что не может загореться, до чтения материала/топлива:
      // вода, пустой материал (kInvalidDef = 0 — entry_for не горюч), мокрый
      // firebreak и тайл без топлива (`set_tile_fuel(..., 0)`). Порядок
      // проверок не меняет исход (все ветки ведут в continue), зато горячий
      // путь соседей не делает лишних hash-поисков и копий MaterialEntry.
      if (liquid_extinguishes(neighbour)) {
        continue;
      }
      if (neighbour.material == kInvalidDef) {
        continue;
      }
      // Мокрый сосед — firebreak: douse() не даёт огню перепрыгнуть. В damp_
      // только записи с water > 0, поэтому хватает бита присутствия (без
      // hash-поиска в цикле соседей).
      if (!damp_.empty() && damp_present_at(neighbour_slot)) {
        continue;
      }
      if (!tile_fuel_.empty() && tile_fuel_zero_at(neighbour_slot)) {
        continue;
      }

      // kInvalidTemperatureDk ("not tracked") нормализуется в комнатную, как в
      // conduct()/raise_temperature(): иначе 0xFFFF читался бы как 6553,4 K,
      // проходил любой порог и поджигал горючего соседа без прогрева.
      const std::uint16_t neighbour_dk = normalize_temperature_dk(neighbour.temperature_dk);
      const MaterialEntry next_entry = entry_for(static_cast<DefId>(neighbour.material));
      if (!next_entry.flammable() || neighbour_dk < next_entry.ignition_dk) {
        continue;
      }
      float chance = clampf(next_entry.props.flammability * options_.spread_chance, 0.0f, 1.0f);
      // Перегрев над порогом: красный тайл зажигается охотнее, чем едва
      // дошедший до ignition_k. Надбавка асимптотическая (g/(1+g)), поэтому
      // при flammability < 1 шанс не насыщается единицей и огонь может
      // заглохнуть; при gain/range <= 0 — прежнее поведение.
      if (options_.ignition_heat_gain > 0.0f && options_.ignition_heat_range_dk > 0.0f &&
          next_entry.ignition_dk != 0 && neighbour_dk > next_entry.ignition_dk) {
        const std::uint16_t overshoot =
            static_cast<std::uint16_t>(neighbour_dk - next_entry.ignition_dk);
        const float norm =
            clampf(static_cast<float>(overshoot) / options_.ignition_heat_range_dk, 0.0f, 1.0f);
        const float strength = options_.ignition_heat_gain * norm;
        if (strength > 0.0f) {
          const float effect = strength / (1.0f + strength);
          chance += (1.0f - chance) * effect;
        }
      }
      if (!(chance > 0.0f)) {
        continue;
      }
      if (horizontal) {
        chance *= spread_wind_factor(offset[0], offset[1], wind_dir_x, wind_dir_y, wind_speed_norm);
      } else if (offset[2] > 0) {
        // Конвекция вверх: та же асимптотика — 0.5 при gain 1 даёт 0.75, а не 1.
        const float up_gain = options_.convective_up_gain;
        if (up_gain > 0.0f) {
          const float effect = up_gain / (1.0f + up_gain);
          chance += (1.0f - chance) * effect;
        }
      } else {
        // Вниз огонь идёт тяжелее; 0 — не идёт вовсе, 1 — как в M9.
        chance *= std::max(0.0f, options_.convective_down_factor);
      }
      // Вероятность — доля [0, 1]: выше единицы бросок всё равно не нужен,
      // а NaN/отрицательные значения отсекаются до сравнения.
      chance = clampf(chance, 0.0f, 1.0f);
      if (!(chance > 0.0f)) {
        continue;
      }
      if (chance < 1.0f && rng_.next_float() >= chance) {
        continue;
      }
      ignite_cell(world, next, next_entry, neighbour_dk);
    }
  }

  compact();
  in_step_ = false;
}

// ---------------------------------------------------------------------------
// Состояние
// ---------------------------------------------------------------------------

bool FireSystem::burning(Vec3i pos) const noexcept {
  if (index_.empty() || !in_grid(pos)) {
    return false;
  }
  const std::int32_t slot = index_[linear(pos)];
  // dead-ячейка ждёт compact() до конца шага; после douse() вне шага она уже
  // не горит, хотя индекс ещё не снят.
  return slot != 0 && cells_[static_cast<std::size_t>(slot - 1)].alive;
}

float FireSystem::fuel_at(Vec3i pos) const noexcept {
  if (index_.empty() || !in_grid(pos)) {
    return -1.0f;
  }
  const std::int32_t slot = index_[linear(pos)];
  if (slot == 0 || !cells_[static_cast<std::size_t>(slot - 1)].alive) {
    return -1.0f;
  }
  return cells_[static_cast<std::size_t>(slot - 1)].fuel;
}

float FireSystem::intensity_at(Vec3i pos) const noexcept {
  if (index_.empty() || !in_grid(pos)) {
    return -1.0f;
  }
  const std::int32_t slot = index_[linear(pos)];
  if (slot == 0 || !cells_[static_cast<std::size_t>(slot - 1)].alive) {
    return -1.0f;
  }
  return cells_[static_cast<std::size_t>(slot - 1)].intensity;
}

void FireSystem::reset() {
  cells_.clear();
  index_.clear();
  size_ = {};
  tile_fuel_.clear();
  tile_fuel_map_.clear();
  tile_fuel_zero_bits_.clear();
  damp_.clear();
  damp_map_.clear();
  damp_bits_.clear();
  hot_.clear();
  hot_map_.clear();
  hot_chunks_.clear();
  hot_chunk_counts_.clear();
  hot_chunk_slots_.clear();
  hot_chunks_x_ = 0;
  hot_chunks_y_ = 0;
  hot_chunks_z_ = 0;
  dirty_bits_.clear();
  in_step_ = false;
  fading_smoke_.clear();
  events_.clear();
  dropped_events_ = 0;
  accumulator_ = 0.0f;
  ticks_ = 0;
  ignitions_ = 0;
  burnouts_ = 0;
  extinguishments_ = 0;
}

// ---------------------------------------------------------------------------
// Внутренние шаги
// ---------------------------------------------------------------------------

void FireSystem::ensure_grid(const World& world) {
  if (size_.x == world.size.x && size_.y == world.size.y && size_.z == world.size.z) {
    return;
  }
  size_ = world.size;
  cells_.clear();
  // Индекс линейный, поэтому переопределения топлива, мокрость и очередь дыма
  // при смене сетки невалидны — сбрасываем вместе с ячейками.
  tile_fuel_.clear();
  tile_fuel_map_.clear();
  damp_.clear();
  damp_map_.clear();
  hot_.clear();
  hot_map_.clear();
  hot_chunks_.clear();
  fading_smoke_.clear();
  hot_chunks_x_ = size_.x > 0 ? (static_cast<std::size_t>(size_.x) + 15) / 16 : 0;
  hot_chunks_y_ = size_.y > 0 ? (static_cast<std::size_t>(size_.y) + 15) / 16 : 0;
  hot_chunks_z_ = size_.z > 0 ? (static_cast<std::size_t>(size_.z) + 15) / 16 : 0;
  const std::size_t hot_chunks = hot_chunks_x_ * hot_chunks_y_ * hot_chunks_z_;
  hot_chunk_counts_.assign(hot_chunks, 0);
  hot_chunk_slots_.assign(hot_chunks, 0);
  std::size_t count = 0;
  if (size_.x > 0 && size_.y > 0 && size_.z > 0) {
    count = static_cast<std::size_t>(size_.x) * static_cast<std::size_t>(size_.y) *
            static_cast<std::size_t>(size_.z);
  }
  const std::size_t bit_words = (count + 63) / 64;
  tile_fuel_zero_bits_.assign(bit_words, 0);
  damp_bits_.assign(bit_words, 0);
  dirty_bits_.assign((hot_chunks + 63) / 64, 0);
  in_step_ = false;
  index_.assign(count, 0);
}

bool FireSystem::in_grid(Vec3i p) const noexcept {
  return p.x >= 0 && p.y >= 0 && p.z >= 0 && p.x < size_.x && p.y < size_.y && p.z < size_.z;
}

std::size_t FireSystem::linear(Vec3i p) const noexcept {
  return (static_cast<std::size_t>(p.z) * static_cast<std::size_t>(size_.y) +
          static_cast<std::size_t>(p.y)) *
             static_cast<std::size_t>(size_.x) +
         static_cast<std::size_t>(p.x);
}

bool FireSystem::liquid_extinguishes(const Tile& tile) const noexcept {
  if (tile.liquid == 0 || tile.liquid_level < options_.extinguish_liquid_level) {
    return false;
  }
  return water_fluid_ == kInvalidDef || static_cast<DefId>(tile.liquid) == water_fluid_;
}

bool FireSystem::add_smoke(Tile& tile, std::uint8_t amount) const noexcept {
  // Tile::gas — uint8; DefId > 255 не помещается, значит дым выключен.
  if (smoke_gas_ == kInvalidDef || smoke_gas_ > 0xFF || amount == 0) {
    return false;
  }
  const auto smoke = static_cast<std::uint8_t>(smoke_gas_);
  // Чужой газ не перезаписываем: смешением газов владеет gas-модуль.
  if (tile.gas != 0 && tile.gas != smoke) {
    return false;
  }
  const int raised = static_cast<int>(tile.gas_conc) + static_cast<int>(amount);
  const auto capped = static_cast<std::uint8_t>(raised > 255 ? 255 : raised);
  if (tile.gas == smoke && tile.gas_conc == capped) {
    return false;
  }
  tile.gas = smoke;
  tile.gas_conc = capped;
  return true;
}

bool FireSystem::conduct(Tile& tile, std::uint16_t source_dk) const noexcept {
  const std::uint16_t current = normalize_temperature_dk(tile.temperature_dk);
  const float delta =
      (static_cast<float>(source_dk) - static_cast<float>(current)) * options_.conduction;
  if (delta < 1.0f) {
    return false;
  }
  const float heated =
      clampf(static_cast<float>(current) + delta, static_cast<float>(kRoomTemperatureDk),
             static_cast<float>(kMaxTemperatureDk));
  const auto value = round_dk(heated);
  if (value == tile.temperature_dk) {
    return false;
  }
  tile.temperature_dk = value;
  return true;
}

void FireSystem::raise_temperature(Tile& tile, float delta_dk) const noexcept {
  const std::uint16_t current = normalize_temperature_dk(tile.temperature_dk);
  const float heated =
      clampf(static_cast<float>(current) + delta_dk, static_cast<float>(kRoomTemperatureDk),
             static_cast<float>(kMaxTemperatureDk));
  tile.temperature_dk = round_dk(heated);
}

bool FireSystem::blocking(const Tile& tile) const noexcept {
  return (tile.flags & kFireTileFlagBlocking) != 0;
}

void FireSystem::schedule_smoke_fade(Vec3i pos) {
  const std::uint8_t fade = options_.smoke_fade_per_tick;
  // Smoke must be a real GasId that fits Tile::gas (uint8).
  if (smoke_gas_ == kInvalidDef || smoke_gas_ > 0xFF || fade == 0) {
    return;
  }
  if (fading_smoke_.size() >= kFireMaxFadingSmoke) {
    return;
  }
  fading_smoke_.push_back(pos);
  for (const auto& offset : kNeighborOffsets) {
    if (fading_smoke_.size() >= kFireMaxFadingSmoke) {
      return;
    }
    const int nx = static_cast<int>(pos.x) + offset[0];
    const int ny = static_cast<int>(pos.y) + offset[1];
    const int nz = static_cast<int>(pos.z) + offset[2];
    if (nx < 0 || ny < 0 || nz < 0 || nx >= size_.x || ny >= size_.y || nz >= size_.z) {
      continue;
    }
    fading_smoke_.push_back(Vec3i{static_cast<std::int16_t>(nx), static_cast<std::int16_t>(ny),
                                  static_cast<std::int16_t>(nz)});
  }
}

void FireSystem::decay_smoke(World& world) {
  const std::uint8_t fade = options_.smoke_fade_per_tick;
  if (fading_smoke_.empty()) {
    return;
  }
  // Дым выключен/сменили газ — очередь больше не нужна: чужие тайлы чистить
  // нельзя, поэтому просто забываем позиции.
  if (smoke_gas_ == kInvalidDef || smoke_gas_ > 0xFF || fade == 0 || index_.empty()) {
    fading_smoke_.clear();
    return;
  }
  const auto smoke = static_cast<std::uint8_t>(smoke_gas_);

  std::size_t i = 0;
  while (i < fading_smoke_.size()) {
    const Vec3i pos = fading_smoke_[i];
    if (!in_grid(pos)) {
      fading_smoke_[i] = fading_smoke_.back();
      fading_smoke_.pop_back();
      continue;
    }
    // Снова горит — дым пишет сам огонь, рассеивать здесь нечего.
    if (index_[linear(pos)] != 0) {
      fading_smoke_[i] = fading_smoke_.back();
      fading_smoke_.pop_back();
      continue;
    }
    Tile& tile = world.at(pos);
    if (tile.gas != smoke || tile.gas_conc == 0) {
      fading_smoke_[i] = fading_smoke_.back();
      fading_smoke_.pop_back();
      continue;
    }
    if (tile.gas_conc <= fade) {
      tile.gas_conc = 0;
      tile.gas = 0;
      mark_tile_dirty(world, pos);
      fading_smoke_[i] = fading_smoke_.back();
      fading_smoke_.pop_back();
      continue;
    }
    tile.gas_conc = static_cast<std::uint8_t>(tile.gas_conc - fade);
    mark_tile_dirty(world, pos);
    ++i;
  }
}

void FireSystem::extinguish(World& world, std::size_t cell_index, Tile& tile, bool consume_liquid) {
  const Vec3i pos = cells_[cell_index].pos;
  cells_[cell_index].alive = false;

  // Вода испаряется: одна единица уровня за тушение. douse() уже списал воду
  // из своей мокрости, поэтому для него consume_liquid = false.
  if (consume_liquid && tile.liquid_level > 0) {
    --tile.liquid_level;
  }
  // Тушение остужает тайл.
  const std::uint16_t current = normalize_temperature_dk(tile.temperature_dk);
  float cooled = static_cast<float>(current) - kWaterCoolingDk;
  if (cooled < static_cast<float>(kRoomTemperatureDk)) {
    cooled = static_cast<float>(kRoomTemperatureDk);
  }
  tile.temperature_dk = round_dk(cooled);
  sync_hot(pos, linear(pos), tile);

  mark_tile_dirty(world, pos);
  ++extinguishments_;
  schedule_smoke_fade(pos);
  push_event(FireEvent{pos, FireEventKind::Extinguished, tile.temperature_dk, 0.0f});
}

void FireSystem::burnout(World& world, std::size_t cell_index, Tile& tile) {
  const Vec3i pos = cells_[cell_index].pos;
  cells_[cell_index].alive = false;
  ++burnouts_;

  const bool structural = tile.material != 0;
  if (options_.consume_on_burnout) {
    tile.material = 0;
    tile.type = 0;
    mark_tile_dirty(world, pos);
  }
  sync_hot(pos, linear(pos), tile);
  push_event(FireEvent{pos, FireEventKind::BurnedOut, tile.temperature_dk, 0.0f});
  if (structural && options_.collapse_on_burnout) {
    push_event(FireEvent{pos, FireEventKind::Collapsed, tile.temperature_dk, 0.0f});
  }
  // Дым очага и его соседей рассеивается, когда огонь ушёл.
  schedule_smoke_fade(pos);
}

bool FireSystem::ignite_cell(World& world, Vec3i pos, const MaterialEntry& entry,
                             std::uint16_t temperature_dk) {
  const std::size_t slot = linear(pos);
  if (index_[slot] != 0) {
    return false;
  }
  // Загоревшийся тайл больше не «горячий негорящий»: его тепло ведёт ячейка,
  // а остывание не должно трогать горящие ячейки.
  remove_hot(slot);

  FireCell cell;
  cell.pos = pos;
  // Явное топливо тайла (set_tile_fuel) перекрывает и материал, и force:
  // 0 — «топлива нет», тайл гаснет на первом шаге.
  const float override_fuel = lookup_tile_fuel(slot);
  const float material_fuel = entry.props.fuel > 0.0f ? entry.props.fuel : kForcedFuel;
  cell.fuel = override_fuel > kNoTileFuel ? override_fuel : material_fuel;
  cell.fuel_max = cell.fuel;
  cell.intensity = 1.0f;
  cell.burn_rate = entry.props.burn_rate;
  cell.heat_dk_per_s = entry.props.heat_dk_per_s;
  cells_.push_back(cell);
  index_[slot] = static_cast<std::int32_t>(cells_.size());
  ++ignitions_;

  mark_tile_dirty(world, pos);
  push_event(FireEvent{pos, FireEventKind::Ignited, temperature_dk, cell.fuel});
  return true;
}

void FireSystem::compact() {
  // Swap-remove в обратном порядке: всё, что выше i, уже живо и не двигается
  // повторно; cell_index в index_ правится в remove_cell().
  for (std::size_t i = cells_.size(); i-- > 0;) {
    if (!cells_[i].alive) {
      remove_cell(i);
    }
  }
}

void FireSystem::remove_cell(std::size_t cell_index) {
  index_[linear(cells_[cell_index].pos)] = 0;
  if (cell_index + 1 != cells_.size()) {
    cells_[cell_index] = cells_.back();
    index_[linear(cells_[cell_index].pos)] = static_cast<std::int32_t>(cell_index + 1);
  }
  cells_.pop_back();
}

void FireSystem::push_event(const FireEvent& event) {
  if (events_.size() >= kFireMaxQueuedEvents) {
    ++dropped_events_;
    return;
  }
  events_.push_back(event);
}

} // namespace nd
