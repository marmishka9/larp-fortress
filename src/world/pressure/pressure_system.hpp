#pragma once

// ---------------------------------------------------------------------------
// src/world/pressure/pressure_system.hpp — клеточные жидкости и давление
// (M9-PRESSURE-01, расширено в M9-PRESSURE-02).
//
// Зона: src/world/pressure/** (AGENTS.md §2). Заголовок внутренний: контракт
// world.hpp владеет Tile/Chunk/World, поэтому `PressureSystem` — API модуля
// world. Трубы, насосы, клапаны и баки живут в industry (M6-FLUIDS-01,
// src/industry/fluids) и сюда не входят: здесь только тайлы и гравитация.
//
// Модель (docs/SPEC.md §10.5, docs/PERFORMANCE.md §2 «Жидкости», 4 мс):
//   * 10 Гц (SystemRate::Hz10); update() копит dt и запускает шаги ровно по
//     `PressureOptions::tick_seconds` (0,1 с), tick() — один шаг;
//   * жидкость хранится в тайле: `Tile::liquid` (FluidId, 0 = нет) и
//     `Tile::liquid_level` (0..kLiquidMaxLevel = 7). Уровень — целые единицы
//     объёма, перенос всегда целый, поэтому объём сохраняется точно;
//   * активное множество — тайлы с жидкостью, которые ещё не успокоились.
//     Плотный индекс «тайл -> ячейка» даёт O(1) проверку активности соседа.
//     Чанк без активных ячеек считается спящим (`chunk_sleeping()`), шаг его
//     не обходит; `wake()`/`wake_region()`/`rebuild()` будят его после
//     внешней правки тайлов (прорыв, постройка, загрузка мира);
//   * направления потока:
//       - вниз (гравитация): верхний тайл отдаёт нижнему свободную ёмкость
//         за шаг (не больше `fall_units`). Вверх жидкость не течёт никогда:
//         без насосов (industry) подъёма нет;
//       - в стороны: от большего давления к меньшему. Давление
//         p = level + высота столба той же жидкости над тайлом (сумма её
//         уровней вверх, не дальше kPressureMaxHeadTiles), но не больше
//         kLiquidMaxLevel. Переносится половина разницы давлений, и только
//         если разница не меньше 2 единиц: 1 единица в 8-уровневом кванте —
//         это «поровну», а порог гасит пинг-понг двух тайлов;
//       - по диагоналям (`PressureOptions::diagonal`): 26 соседей; пара со
//         сдвигом по z — тоже «вниз», пара в плоскости z — боковая;
//   * жидкости не смешиваются: перенос разрешён только в пустой тайл или в
//     тайл с тем же FluidId. Чужая жидкость не вытесняется и не затирается;
//   * переливы и затопление — следствие тех же правил: полный тайл отдаёт
//     излишек вниз/в стороны, пустая комната заполняется до общего уровня;
//   * стена (`type == kPressureTileTypeWall` или флаг
//     `kPressureTileFlagBlocking`) жидкость не принимает и не отдаёт;
//     прорыв — это замена стены пустым тайлом и `wake_region()` вокруг.
//     Готовая операция — `breach()`: открывает бокс стен, будит окрестность и
//     возвращает число открытых тайлов (M9-PRESSURE-02);
//   * дверь (`type == kPressureTileTypeDoor` или флаг `kPressureTileFlagDoor`)
//     проходима, но ограничивает пропускную способность: один перенос через
//     дверной тайл несёт не больше `PressureOptions::door_units` единиц
//     (0 — дверь герметична, 1 по умолчанию — «медленный» проход). Ограничение
//     применяется и к переливам, и к гравитации, и к `equalize()`, поэтому
//     затопление через дверь идёт заметно медленнее, чем через пролом;
//   * утечка (`leak()`) убирает единицы из тайла: объём уходит из мира
//     (трещина в корпусе, разгерметизация). Уровень не становится
//     отрицательным, лишний объём не создаётся;
//   * `equalize()` — детерминированное выравнивание одной пары соседних
//     тайлов (половина разницы давлений, с учётом двери и `max_units`);
//     `wet_tiles()` — сколько тайлов мира затоплено (скан O(тайлов), не тик);
//   * давление и уровень никогда не отрицательны: `pressure_at()`/`level_at()`
//     возвращают 0 для сухих и внешних тайлов, а `Tile::liquid_level` всегда
//     0..kLiquidMaxLevel;
//   * устоявшийся тайл (нет переносов `sleep_idle_steps` шагов подряд)
//     усыпляется; 0 отключает сон (нужно бенчмарку и «горячим» сценам).
//
// Память: плотный индекс 4 байта на тайл (256x256x192 ≈ 50 МБ), как у огня и
// газа; ячейки — компактный вектор под активные тайлы. В шаге аллокаций нет
// (вектор только растёт при активации).
//
// Сборка: cmake --build build/tasks/M9-PRESSURE-02 --target world_pressure
// Тесты:  ctest --test-dir build/tasks/M9-PRESSURE-02 -R world_pressure
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <vector>

#include "contracts/core.hpp"
#include "contracts/world.hpp"

namespace nd {

// Максимальный уровень жидкости в тайле (Tile::liquid_level: 0..7).
inline constexpr int kLiquidMaxLevel = 7;

// Один шаг автомата — 0,1 с (SystemRate::Hz10 = 2 базовых тика 20 Гц).
inline constexpr float kPressureTickSeconds = 0.1f;

// Максимум шагов за один update(): защита от «спирали» на огромном dt
// (пауза, отладчик, загрузка). Остаток dt сбрасывается.
inline constexpr int kPressureMaxStepsPerUpdate = 8;

// Насколько высоко ищем столб жидкости над тайлом (в тайлах). Глубже давление
// всё равно упирается в kLiquidMaxLevel, а скан должен быть O(1).
inline constexpr int kPressureMaxHeadTiles = 8;

// Потолок «единиц столба» над тайлом (для хранения в uint16).
inline constexpr int kPressureMaxHeadUnits = kLiquidMaxLevel * kPressureMaxHeadTiles;

// Конвенция битов Tile::flags не заморожена в contracts/world.hpp; модули
// держат одну локальную трактовку (path/work/combat/gas делают так же).
// Здесь она нужна, чтобы жидкость не входила в стены.
inline constexpr std::uint8_t kPressureTileTypeWall = 2;
inline constexpr std::uint16_t kPressureTileFlagBlocking = 1u << 0;

// Дверь — проходимый тайл с ограниченной пропускной способностью. Бит совпадает
// с конвенцией path (src/world/path/path_cost.hpp: bit 1 — door), тип — с
// типом door из руин/стройки; модуль дублирует значения, потому что контракт
// world.hpp ещё не морозил биты flags.
inline constexpr std::uint8_t kPressureTileTypeDoor = 5;
inline constexpr std::uint16_t kPressureTileFlagDoor = 1u << 1;

// Настройки автомата. Меняются между тиками, в тике только читаются.
struct PressureOptions {
  float tick_seconds = kPressureTickSeconds; // шаг автомата, с
  bool diagonal = false;                     // 26 соседей вместо 6
  std::uint8_t sleep_idle_steps = 3;         // 0 = не усыплять никогда
  std::uint8_t fall_units = kLiquidMaxLevel; // единиц вниз за шаг (0 = максимум)
  // Единиц за один перенос через дверной тайл. 0 — дверь герметична
  // (жидкость не проходит совсем), >kLiquidMaxLevel трактуется как максимум.
  std::uint8_t door_units = 1;
};

// Счётчики одного мира. Переживают тики, сбрасываются reset().
struct PressureStats {
  std::uint64_t ticks = 0;
  std::uint64_t transfers = 0;   // переносов тайл -> тайл
  std::uint64_t units_moved = 0; // единиц объёма перенесено
  std::uint64_t floods = 0;      // пустой тайл впервые получил жидкость
  std::uint64_t drains = 0;      // тайл высох полностью

  std::uint64_t door_transfers = 0; // переносов, прошедших через дверной тайл
  std::uint64_t leaked_units = 0;   // единиц объёма убрано leak()
  std::uint64_t breaches = 0;       // тайлов открыто breach()
};

// Автомат жидкостей на тайлах. Не копируется и не переносится: ячейки и
// плотный индекс держат индексы, а вызовы мутируют состояние.
class PressureSystem {
public:
  PressureSystem() = default;
  ~PressureSystem() = default;
  PressureSystem(const PressureSystem&) = delete;
  PressureSystem& operator=(const PressureSystem&) = delete;
  PressureSystem(PressureSystem&&) = delete;
  PressureSystem& operator=(PressureSystem&&) = delete;

  // --- настройка -----------------------------------------------------------
  void set_options(const PressureOptions& options) noexcept {
    options_ = options;
  }
  const PressureOptions& options() const noexcept {
    return options_;
  }

  // --- прямая запись -------------------------------------------------------
  // Ставит fluid/level в тайл и будит его. level <= 0 (или fluid == 0,
  // kInvalidDef) очищает тайл. fluid > 0xFF в Tile::liquid не помещается —
  // возвращается false. Вне сетки — false.
  bool fill(World& world, Vec3i pos, DefId fluid, int level);

  // Будит один тайл: добавляет его в активное множество, если в нём жидкость.
  // true — тайл был спящим и теперь активен; false — уже активен или сух.
  bool wake(World& world, Vec3i pos);

  // Будит все тайлы с жидкостью в боксе [min, max] включительно. Вызывать
  // после внешней правки тайлов (прорыв, снос стены, постройка). Возвращает
  // число разбуженных тайлов. Стоимость O(объёма бокса).
  std::uint32_t wake_region(World& world, Vec3i min, Vec3i max);

  // Перестраивает активное множество по всей сетке (загрузка мира).
  // Возвращает число активных тайлов.
  std::uint32_t rebuild(World& world);

  // --- пробоина, утечка, выравнивание (M9-PRESSURE-02) ---------------------
  // Пробоина: превращает стены/блоки в боксе [min, max] включительно в пустые
  // тайлы и будит окрестность (бокс + 1 тайл), чтобы жидкость потекла в дыру.
  // Жидкость в открываемых тайлах не трогается. Возвращает число открытых
  // тайлов; 0 — стены в боксе не было (или бокс вне сетки).
  std::uint32_t breach(World& world, Vec3i min, Vec3i max);

  // Утечка: убирает до `units` единиц из тайла — объём уходит из мира. Уровень
  // не становится отрицательным, тайл просыпается (соседи подтекают). Для
  // сухого тайла и units <= 0 возвращает 0.
  int leak(World& world, Vec3i pos, int units);

  // Выравнивание одной пары тайлов (соседних или нет — важно только давление).
  // Переносит половину разницы уровней, не больше `max_units` (<= 0 — без
  // ограничения), не больше свободной ёмкости и не меньше 2 единиц разницы.
  // Дверь ограничивает перенос `door_units` так же, как в тике. Возвращает
  // фактически перенесённые единицы (0 — пара не выравнивается: стена, разные
  // жидкости, сушь, герметичная дверь).
  int equalize(World& world, Vec3i a, Vec3i b, int max_units = 0);

  // Сколько тайлов мира содержат жидкость (затопление). Скан O(тайлов), не для
  // тика: вызывать из отчётов, тестов и оверлея.
  std::uint32_t wet_tiles(const World& world) const;

  // --- запуск --------------------------------------------------------------
  // Копит dt и запускает шаги по options().tick_seconds (10 Гц по умолчанию).
  void update(World& world, float dt_seconds);

  // Один шаг автомата (детерминизм в тестах и при фиксированном шаге sim).
  void tick(World& world);

  // --- состояние -----------------------------------------------------------
  bool active(Vec3i pos) const noexcept;
  std::uint32_t active_tiles() const noexcept {
    return static_cast<std::uint32_t>(cells_.size());
  }
  std::uint32_t awake_chunks() const noexcept {
    return awake_chunks_;
  }
  // Чанк спит, если в нём нет активных жидкостных тайлов (вне сетки — тоже).
  bool chunk_sleeping(ChunkPos pos) const noexcept;

  int level_at(const World& world, Vec3i pos) const noexcept;
  // Высота столба той же жидкости над тайлом в единицах уровня (0..56).
  int head_at(const World& world, Vec3i pos) const noexcept;
  // min(kLiquidMaxLevel, level + head). 0 для сухого тайла.
  int pressure_at(const World& world, Vec3i pos) const noexcept;

  const PressureStats& stats() const noexcept {
    return stats_;
  }

  // Сбрасывает активное множество, индекс, чанки, аккумулятор и статистику.
  // Настройки сохраняются — это «новый мир».
  void reset();

private:
  // Одна активная ячейка. Уровень/жидкость дублируются из тайла, чтобы шаг
  // не читал свой тайл без нужды; pressure обновляется в начале обхода.
  struct Cell {
    Vec3i pos{};
    std::uint16_t pressure = 0;
    std::uint8_t fluid = 0;
    std::uint8_t level = 0;
    std::uint8_t idle = 0; // шагов без переносов подряд
  };

  void step_once(World& world);
  void ensure_grid(const World& world);

  bool in_grid(Vec3i p) const noexcept;
  std::size_t linear(Vec3i p) const noexcept;
  ChunkPos chunk_of(Vec3i p) const noexcept;
  std::size_t chunk_linear(ChunkPos p) const noexcept;

  int head_above(const World& world, Vec3i pos, std::uint8_t fluid) const noexcept;
  int pressure_of(const World& world, Vec3i pos, const Tile& tile) const noexcept;
  static bool passable(const Tile& tile) noexcept;
  static bool door(const Tile& tile) noexcept;
  // Предел единиц за один перенос через дверной тайл; 0 — дверь герметична.
  int door_cap() const noexcept;

  std::int32_t activate(World& world, Vec3i p);
  void deactivate(std::size_t cell_index);
  std::int32_t cell_of(Vec3i p) const noexcept;

  // Перенос units единиц из from в to с проверкой ёмкости, жидкости и стен.
  // from_cell/to_cell — индексы ячеек в cells_ или -1, если тайл не активен
  // (тогда to активируется после изменения).
  void pour(World& world, Vec3i from_pos, Tile& from, std::int32_t from_cell, Vec3i to_pos,
            Tile& to, std::int32_t to_cell, int units);

  PressureOptions options_{};

  // Активное множество и плотный индекс: index_[linear(p)] == cell index + 1,
  // 0 = тайл не активен.
  std::vector<Cell> cells_;
  std::vector<std::int32_t> index_;
  Vec3i size_{};

  // Сон по чанкам. chunk_counts_ — активные ячейки в чанке; awake_chunks_ —
  // сколько чанков непусты. Сам World::Chunk не трогаем: флаг sleeping общий
  // для огня/газа/температуры и принадлежит планировщику.
  std::vector<std::uint16_t> chunk_counts_;
  std::uint16_t chunks_x_ = 0;
  std::uint16_t chunks_y_ = 0;
  std::uint16_t chunks_z_ = 0;
  std::uint32_t awake_chunks_ = 0;

  float accumulator_ = 0.0f;
  PressureStats stats_{};
};

} // namespace nd
