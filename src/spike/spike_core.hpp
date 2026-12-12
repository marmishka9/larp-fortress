#pragma once

// ---------------------------------------------------------------------------
// src/spike/spike_core.hpp — состояние тонкого сквозного среза (M1.5).
//
// Зона: src/spike/** (SPK-CORE-01). Спайк намеренно живёт отдельно от
// src/<module>/**: это проверка того, что core-модули (ecs/rng/time) стыкуются
// в один запускаемый цикл. После гейта его можно выбросить или влить в модули.
//
// Модель:
//   * сетка 32x32x32, Tile = {type, material}, по одному байту на поле;
//   * пол — один слой твёрдых тайлов на z = kFloorZ, остальное пусто;
//   * три жителя (EnTT-сущности) с Position, Needs, Mood стоят над полом,
//     детерминированно ходят в пределах kRoamMin..kRoamMax по x/y;
//   * тик — 20 Гц (kBaseTickHz), headless: без реального sleep;
//   * frame() — вид сверху 32x32: для каждой колонки (x, y) сканируем z сверху
//     вниз и печатаем '@' (сущность), '#' (тайл) или '.' (пусто);
//   * save/load — бинарный формат с версией, сеткой и сущностями.
//
// Глобального состояния нет: вся изменяемая часть живёт в World, RNG и часы
// передаются по ссылке. Одинаковый seed даёт одинаковое состояние и кадры.
// ---------------------------------------------------------------------------

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

#include "contracts/core.hpp"
#include "contracts/entities.hpp"
#include "contracts/sim.hpp"
#include "ecs/ecs.hpp"
#include "rng/rng.hpp"
#include "time/time.hpp"

namespace nd::spike {

inline constexpr int kGridSize = 32;
inline constexpr int kGridArea = kGridSize * kGridSize;
inline constexpr int kTileCount = kGridArea * kGridSize;
inline constexpr int kEntityCount = 3;

// Пол: единственный слой твёрдых тайлов. Копание любого тайла пола делает
// колонку пустой, и это видно в ASCII-кадре.
inline constexpr std::int16_t kFloorZ = 10;

// Жители ходят только в этом квадрате, чтобы не заслонять символом '@'
// выкопанный тайл (10, 10, 10) при смоук-прогоне.
inline constexpr std::int16_t kRoamMin = 2;
inline constexpr std::int16_t kRoamMax = 8;

inline constexpr std::uint32_t kSaveVersion = 1;

// Магия файла сохранения: ровно 8 байт перед версией.
inline constexpr std::array<char, 8> kSaveMagic{'N', 'D', 'S', 'P', 'K', '0', '0', '1'};

enum class TileType : std::uint8_t {
  Empty = 0,
  Solid = 1,
};

struct Tile {
  TileType type = TileType::Empty;
  std::uint8_t material = 0; // 0 для пустого тайла, 1..3 для пола
};
static_assert(sizeof(Tile) == 2, "Tile входит в формат save как два байта");

// Снимок сущности для save/load и тестов. EntityId намеренно не сохраняется:
// EnTT-версии живут только в реестре и пересоздаются при загрузке.
struct EntitySnapshot {
  Vec3i tile{};
  Needs needs{};
  Mood mood{};
};

// Мир спайка. Копирование запрещено (реестр EnTT — единственный владелец
// пулов), перемещение разрешено. Создание мира — только по seed.
class World {
public:
  explicit World(std::uint64_t seed);

  World(const World&) = delete;
  World& operator=(const World&) = delete;
  World(World&&) noexcept = default;
  World& operator=(World&&) noexcept = default;

  static bool in_bounds(Vec3i tile) noexcept;
  static int index_of(Vec3i tile) noexcept;

  const Tile& tile_at(Vec3i tile) const noexcept;

  // Превращает твёрдый тайл в пустой. Возвращает true, если что-то изменилось
  // (пустой тайл или координата вне сетки — false).
  bool dig(Vec3i tile) noexcept;

  // Продвигает симуляцию на `ticks` тиков по 20 Гц. Реального sleep нет:
  // headless-прогон не зависит от wall-clock.
  void step(Tick ticks);

  Tick tick() const noexcept {
    return clock_.tick;
  }
  const Clock& clock() const noexcept {
    return clock_;
  }
  std::uint64_t seed() const noexcept {
    return seed_;
  }

  std::array<EntitySnapshot, kEntityCount> entity_snapshots() const;

  // ASCII-кадр 32x32 (строки по 32 символа + '\n'). Символы: '#', '.', '@'.
  std::string frame() const;

  // Бинарный round-trip: magic + версия + сетка + сущности (+ часы и RNG,
  // чтобы продолжение после `--load` было детерминированным).
  bool save(const std::string& path) const;
  bool load(const std::string& path);

private:
  void tick_once();

  std::array<Tile, kTileCount> tiles_{};
  ecs::Ecs ecs_{};
  std::array<EntityId, kEntityCount> ids_{};
  Clock clock_{};
  Rng rng_{};
  std::uint64_t seed_ = 0;
};

} // namespace nd::spike
