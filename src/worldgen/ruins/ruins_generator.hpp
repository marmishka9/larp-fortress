#pragma once

// ---------------------------------------------------------------------------
// src/worldgen/ruins/ruins_generator.hpp — подземные руины
// (задачи M9-RUINS-01 и M3-RUINS-02).
//
// Зона: src/worldgen/ruins/** (AGENTS.md §2).
//
// Генератор добавляет в уже сгенерированный `World` остатки прошлого
// (docs/SPEC.md §2.5): бункеры, лаборатории, склады, серверные и соединяющие их
// тоннели. Работает поверх участка, который обычно подготовил SiteGenerator:
//
//   * комнаты — прямоугольные полости в коренной породе ниже поверхности;
//   * шаблоны комнат — детерминированная внутренняя планировка (колонны/ниши)
//     по назначению комнаты; колонны стоят только строго внутри помещения,
//     поэтому не могут разорвать связность и не пересекают соседние комнаты;
//   * коридоры — Г-образные тоннели, соединяющие комнаты в цепочку (дерево),
//     поэтому висячих комнат нет;
//   * двери — проходимые тайлы на стыке комнаты и коридора;
//   * лестницы — вертикальные шахты между комнатами на разной глубине;
//   * освещение (опционально) — `Tile::light` внутренних тайлов;
//   * лут-контейнеры (с категорией из лут-таблицы), узлы питания/сети и точки
//     спавна враждебного ИИ.
//
// Гарантии:
//   * поверхность не трогается: любой записанный тайл лежит строго ниже
//     `surface_z` (с запасом `ceiling_margin`), тайлы на `surface_z` и выше
//     остаются как были;
//   * после генерации все комнаты достижимы из первой; шаблоны и коридоры
//     прорезаются в фиксированном порядке, а проходной BFS-контроль при
//     необходимости пробивает ремонтный тоннель — висячих комнат не бывает;
//   * лут детерминирован, позиции уникальны и не повторяются, а категория
//     контейнера берётся из стабильной лут-таблицы по назначению комнаты;
//   * детерминизм: всё выводится из `SiteParams::seed` целочисленным
//     SplitMix64, порядок обхода фиксирован, хеш-таблиц с плавающим порядком
//     нет — один seed даёт побайтово одинаковый результат;
//   * выход за границы `World::size` невозможен: каждая запись проверяет
//     `World::in_bounds`.
//
// Контракты (`include/contracts/**`) не меняются: используются `SiteParams`,
// `World` и `Tile` как есть. Идентификаторы `Tile::type` для руин локальны для
// worldgen и лежат выше диапазона SiteTile, чтобы не путаться с породой.
// ---------------------------------------------------------------------------

#include <cstdint>
#include <vector>

#include "contracts/core.hpp"
#include "contracts/world.hpp"
#include "contracts/worldgen.hpp"

namespace nd {

// Значения Tile::type, которые пишет генератор руин. Начинаются с 20, чтобы
// не пересекаться с SiteTile (0..8); проходимые типы перечислены в
// ruins_tile_is_passable().
enum class RuinsTile : std::uint8_t {
  Room = 20,       // внутренность комнаты (полость)
  Corridor = 21,   // горизонтальный тоннель
  Door = 22,       // дверной проём (проходим)
  Stairs = 23,     // лестничная шахта (проходима)
  Wall = 24,       // обшивка/крепь вокруг комнаты (непроходима)
  Loot = 25,       // лут-контейнер на полу (проходим)
  PowerNode = 26,  // узел питания/сети (проходим)
  SpawnPoint = 27, // точка спавна враждебного ИИ (проходима)
};

// Назначение комнаты — влияет на лут/спавн в будущих системах и на отчётность.
enum class RuinsRoomKind : std::uint8_t {
  Bunker = 0,
  Laboratory = 1,
  Warehouse = 2,
  Server = 3,
  Tunnel = 4,
};

inline constexpr int kRuinsRoomKindCount = 5;

// Внутренняя планировка комнаты. Шаблон применяется до прокладки коридоров,
// поэтому тоннели всегда прорезают перегородки. Колонны ставятся только строго
// внутри помещения, не на периметре и не в центре: периметровое кольцо
// проходимых тайлов и центр комнаты остаются связными, а шаблон не может
// разорвать путь или замуровать лестницу.
enum class RuinsRoomTemplate : std::uint8_t {
  Open = 0,    // пустой зал
  Pillars = 1, // сетка колонн с проходами
  Alcoves = 2, // ниши по диагональным углам
};

inline constexpr int kRuinsRoomTemplateCount = 3;

// Категория содержимого лут-контейнера. Конкретный предмет выбирает
// data/economy по категории; worldgen лишь детерминированно раскладывает
// категории по комнатам, без дублей внутри комнаты.
enum class RuinsLootKind : std::uint8_t {
  Supplies = 0,
  Medicine = 1,
  Ammo = 2,
  Electronics = 3,
  Tools = 4,
  Data = 5,
};

inline constexpr int kRuinsLootKindCount = 6;

// Прямоугольная комната в тайловых координатах.
struct RuinsRoom {
  Vec3i min{};    // включительно
  Vec3i max{};    // включительно
  Vec3i center{}; // тайл на полу в середине комнаты
  std::int16_t floor_z = 0;
  RuinsRoomKind kind = RuinsRoomKind::Bunker;
  RuinsRoomTemplate room_template = RuinsRoomTemplate::Open;
  std::uint16_t index = 0;
};

// Соединение двух комнат. `vertical` истинно, когда между комнатами на разной
// глубине пробита лестничная шахта.
struct RuinsCorridor {
  Vec3i from{};
  Vec3i to{};
  bool vertical = false;
};

// Итог генерации: описание того, что размещено в мире. Позиции можно
// использовать для сущностей (лут, узлы, спавн), не пересканируя тайлы.
struct RuinsLayout {
  bool generated = false;
  std::vector<RuinsRoom> rooms;
  std::vector<RuinsCorridor> corridors;
  std::vector<Vec3i> doors;
  std::vector<Vec3i> stairs;
  std::vector<Vec3i> loot;
  std::vector<RuinsLootKind> loot_kinds; // параллельно loot: категория каждого контейнера
  std::vector<Vec3i> power_nodes;
  std::vector<Vec3i> spawn_points;
  std::vector<Vec3i> lights; // позиции ламп под потолком комнат
};

// Параметры генерации сверх зафиксированных SiteParams. Значения по умолчанию
// масштабируются от размера участка в default_ruins_config().
struct RuinsConfig {
  int min_rooms = 3;       // сколько комнат минимум
  int max_rooms = 6;       // сколько комнат максимум
  int min_room_size = 4;   // горизонтальный размер комнаты, минимум
  int max_room_size = 8;   // горизонтальный размер комнаты, максимум
  int room_height = 4;     // высота комнаты в тайлах
  int corridor_height = 2; // высота коридора в тайлах
  int cell_gap = 2;        // запас между ячейками размещения комнат
  int ceiling_margin = 2;  // скала между поверхностью и верхом комнаты
  int floor_margin = 1;    // скала под самой нижней комнатой
  int loot_per_room = 2;   // лут-контейнеров на комнату
  int spawn_per_room = 1;  // точек спавна враждебного ИИ на комнату
  bool place_lighting = true;
  bool place_room_templates = true; // применять внутренние шаблоны комнат
  std::uint8_t light_level = 200;
};

// Детерминированный генератор руин. Один экземпляр — один участок.
class RuinsGenerator {
public:
  explicit RuinsGenerator(SiteParams params);
  RuinsGenerator(SiteParams params, RuinsConfig config);

  // Вырезает руины в `world` и возвращает их описание. `world.size`
  // выставляется равным `params.size`; тайлы на `surface_z` и выше не
  // меняются.
  RuinsLayout generate(World& world) const;

  const SiteParams& params() const noexcept {
    return params_;
  }
  const RuinsConfig& config() const noexcept {
    return config_;
  }

private:
  SiteParams params_;
  RuinsConfig config_;
};

// Настройки по умолчанию, отмасштабированные от размера и высоты поверхности:
// маленький тестовый участок получает меньше комнат и ниже потолки.
RuinsConfig default_ruins_config(const SiteParams& params) noexcept;

// Стабильный шаблон планировки для назначения комнаты. Не зависит от seed,
// чтобы назначение и планировка не расходились: лаборатория всегда открытая,
// серверная — с нишами, бункер/склад — с колоннами.
RuinsRoomTemplate ruins_room_template_for(RuinsRoomKind kind) noexcept;

// Категория лут-контейнера из таблицы комнаты. `ordinal` — порядковый номер
// контейнера внутри комнаты; для ordinal < kRuinsLootKindCount категории не
// повторяются.
RuinsLootKind ruins_loot_kind_for(RuinsRoomKind kind, int ordinal) noexcept;

// Удобные свободные входы.
RuinsLayout generate_ruins(World& world, const SiteParams& params);
RuinsLayout generate_ruins(World& world, const SiteParams& params, const RuinsConfig& config);

// Проходим ли тайл руин для пешего перемещения/поиска пути.
constexpr bool ruins_tile_is_passable(RuinsTile type) noexcept {
  switch (type) {
  case RuinsTile::Room:
  case RuinsTile::Corridor:
  case RuinsTile::Door:
  case RuinsTile::Stairs:
  case RuinsTile::Loot:
  case RuinsTile::PowerNode:
  case RuinsTile::SpawnPoint:
    return true;
  case RuinsTile::Wall:
    return false;
  }
  return false;
}

// То же по сырому значению Tile::type.
constexpr bool ruins_type_is_passable(std::uint8_t type) noexcept {
  return ruins_tile_is_passable(static_cast<RuinsTile>(type));
}

// Является ли значение Tile::type одним из идентификаторов руин.
constexpr bool ruins_type_is_ruin(std::uint8_t type) noexcept {
  return type >= static_cast<std::uint8_t>(RuinsTile::Room) &&
         type <= static_cast<std::uint8_t>(RuinsTile::SpawnPoint);
}

} // namespace nd
