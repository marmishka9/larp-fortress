#pragma once

// ---------------------------------------------------------------------------
// src/industry/belts/belts.hpp — конвейеры, вставки, маршрутизация сети и
// подземные ленты (M6-BELT-01, M6-BELT-02, M6-BELT-03).
//
// Зона: src/industry/belts/** (AGENTS.md §2). Контракт: contracts/industry.hpp.
//
// Модель (docs/SPEC.md §10.3):
//   * тайл ленты — 4 слота, сегмент — до 32 тайлов (128 слотов), как в
//     контракте; слот хранит целый ItemStack (качество, износ, история);
//   * предметы идут от start к концу сегмента и сдвигаются целыми слотами:
//     перепрыгнуть друг друга они не могут, ничего не «телепортируется»;
//   * скорость 2 тайла/с = 8 слотов/с. Дробный остаток хранит вызывающая
//     система (`BeltSystem`): у `BeltSegment` в контракте нет поля фазы;
//   * заполненный конец ленты = пробка: предметы стоят, приёмник не
//     принимает, пока его входной слот занят;
//   * вставка — 1 перенос/с (cooldown из контрактного `Inserter`), фильтр по
//     item и tag_mask, перенос атомарный: сначала проверяется место в
//     приёмнике и только потом предмет снимается с источника. Поэтому при
//     полном приёмнике предмет остаётся на источнике — нет потерь и дублей;
//   * маршрут (`Route`, M6-BELT-02) — «связь с фильтром и приоритетом»:
//     маршруты источника рассматриваются по приоритету (1 — высший), внутри
//     полосы — round-robin; предмет уходит на первый маршрут, который его
//     пропускает (filter_item/tag_mask) и чей вход свободен. Если не подошёл
//     ни один — предмет остаётся на источнике (пробка, потерь нет);
//   * подземная лента (M6-BELT-03) — пара «вход/выход»: предмет уходит со
//     входа, едет под землёй 1..4 тайла и появляется на выходе. Пока предмет
//     в пути, вход занят; если выход забит — груз ждёт на выходе (пробка), а
//     не пропадает. Максимум один ItemStack в пути на пару, поэтому перенос
//     атомарен: ни потерь, ни дублей;
//   * слияние (merge) — несколько связей/подземных лент в один сегмент:
//     первый занявший вход забирает предмет, остальные ждут. Потерь нет;
//   * 50 Вт на вставку — константа; учёт энергии делает зона power
//     (M6-POWER-01), belts работают и без сети.
//
// Контрактный член `BeltSegment::update(float)` определён заглушкой в
// src/industry/industry.cpp — это чужая зона, и без поля фазы он не может
// сдвигать предметы с дробной скоростью. Поведение «BeltSegment::update»
// реализовано здесь: `advance` + `BeltSystem`. См. contract_request в отчёте
// M6-BELT-01.
//
// Владение: `BeltSystem` владеет копиями сегментов. Указатели из `segment()`
// остаются валидными до следующего `add_segment` (вектор может переехать);
// `tick` их не инвалидирует.
// ---------------------------------------------------------------------------

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "contracts/industry.hpp"

namespace nd {
namespace belts {

// --- Константы модели ------------------------------------------------------

inline constexpr float kSpeedTilesPerSec = 2.0f;                              // docs/SPEC.md §10.3
inline constexpr int kSlotsPerTile = BeltSegment::SLOTS_PER_TILE;             // 4
inline constexpr int kMaxSegmentSlots = BeltSegment::MAX_LEN * kSlotsPerTile; // 128
inline constexpr float kSpeedSlotsPerSec = kSpeedTilesPerSec * static_cast<float>(kSlotsPerTile);
inline constexpr float kTickSeconds = 1.0f / 20.0f; // 20 Гц — базовая частота
inline constexpr float kTransferSeconds = 1.0f;     // 1 перенос/с у вставки
inline constexpr float kInserterPowerW = 50.0f;     // учёт — зона power

// Допуск сравнения cooldown с нулём: 1.0f - 20 * 0.05f не даёт ровно 0 из-за
// округления float. Допуск (0.1 мс) много меньше шага тика (50 мс), поэтому
// «1 перенос/с» на 20 Гц остаётся ровно один перенос в 20 тиков.
inline constexpr float kCooldownEpsilon = 1e-4f;

// Предикат «у предмета есть тег из маски». Регистр тегов живёт в data, поэтому
// belts не знает про Registry: система передаёт функцию и контекст. Тег с
// номером >= 64 в маску не влезает и не матчится.
using TagMatcher = bool (*)(void* context, DefId item, std::uint64_t tag_mask);

// --- Слоты и сегмент -------------------------------------------------------

// Слотов в сегменте: length (1..MAX_LEN) * 4; защитно зажимается.
int segment_slots(const BeltSegment& segment) noexcept;

// Занятый слот: def != 0 и count != 0. Слот с def != 0 и count == 0 —
// повреждённые данные, такой предмет не переносится.
bool occupied(const ItemStack& stack) noexcept;

ItemStack make_stack(DefId def, DefId material, std::uint8_t count, std::uint8_t quality = 0,
                     std::uint16_t durability = 0, std::uint32_t record = 0) noexcept;

// Индекс самого дальнего (по ходу движения) занятого слота; -1 — лента пуста.
int front_index(const BeltSegment& segment) noexcept;

// Предмет у конца ленты без изъятия (false — сегмент пуст).
bool front_stack(const BeltSegment& segment, ItemStack& out) noexcept;

// Снять предмет у конца ленты. Источник очищается, поэтому перенос через
// take_front+insert_front не может ни потерять, ни продублировать предмет.
bool take_front(BeltSegment& segment, ItemStack& out) noexcept;

// Положить предмет во входной слот (индекс 0). false — вход занят (пробка).
bool insert_front(BeltSegment& segment, const ItemStack& stack) noexcept;

// --- Сдвиг ----------------------------------------------------------------

// Результат сдвига/пересчёта: сколько слотов реально сдвинулось и что лежит
// на сегменте после этого.
struct ShiftResult {
  std::uint32_t moved_stacks = 0; // сдвинулось за вызов
  std::uint32_t stacks = 0;       // занятых слотов
  std::uint64_t units = 0;        // единиц предметов
};

// Сдвиг на `dt_seconds` со скоростью 2 тайла/с. `phase` — дробный остаток в
// слотах, хранится вызывающей стороной (BeltSystem), диапазон [0, 1) после
// вызова. Предметы не покидают сегмент: упёршийся в конец образует пробку.
ShiftResult advance(BeltSegment& segment, float& phase, float dt_seconds) noexcept;

// Пересчёт статистики сегмента без движения (dt = 0).
ShiftResult recount(const BeltSegment& segment) noexcept;

// --- Вставки --------------------------------------------------------------

// Фильтр вставки: filter_item (0 = любой) и tag_mask (0 = любой тег).
// Пустой/повреждённый слот не принимается. Маска без TagMatcher не
// пропускает ничего: без источника тегов проверить фильтр нельзя.
bool inserter_accepts(const Inserter& inserter, const ItemStack& stack, TagMatcher matcher,
                      void* context) noexcept;

// Тик cooldown: вычитает dt, возвращает true, когда перенос разрешён.
bool inserter_tick(Inserter& inserter, float dt_seconds) noexcept;

// Тик вставки «лента -> лента»: cooldown, фильтр и атомарный перенос одного
// ItemStack. true — предмет действительно переехал. При полном приёмнике
// (занят вход) предмет остаётся на источнике, cooldown не сбрасывается.
bool inserter_update(Inserter& inserter, float dt_seconds, BeltSegment& from, BeltSegment& to,
                     TagMatcher matcher, void* context) noexcept;

// Тик вставки «лента -> контейнер/станок» (`dst` — буфер, `capacity` —
// предельное число стеков). false — приёмник полон или фильтр не пропустил.
bool inserter_update(Inserter& inserter, float dt_seconds, BeltSegment& from,
                     std::vector<ItemStack>& dst, std::size_t capacity, TagMatcher matcher,
                     void* context) noexcept;

// --- Подземные ленты -------------------------------------------------------

// Сдвиг тайла на `steps` по направлению: 0 = +x, 1 = +y, 2 = -x, 3 = -y
// (та же конвенция, что у BeltSegment::direction и рендера). Направление вне
// 0..3 оставляет тайл на месте, чтобы испорченные данные не «телепортировали»
// вход/выход.
Vec3i step_tile(Vec3i pos, std::uint8_t direction, int steps = 1) noexcept;

// Подземная лента: вход и выход. Предмет входит в `entrance`, едет под землёй
// и появляется в `exit`. Дальность — 1..4 тайла (docs/SPEC.md §10.3),
// направление задаёт ось и знак. `cargo`/`progress`/`carrying` — состояние
// транзита: в пути не больше одного ItemStack, поэтому предмет не может ни
// потеряться, ни размножиться.
struct UndergroundBelt {
  static constexpr int kMaxDistanceTiles = 4;

  Vec3i entrance{};
  Vec3i exit{};
  std::uint8_t direction = 0; // 0 +x, 1 +y, 2 -x, 3 -y
  ItemStack cargo{};          // груз в пути (при carrying)
  float progress = 0.0f;      // 0..1 пройденная доля пути
  bool carrying = false;
};

// Расстояние вход -> выход в тайлах (1..kMaxDistanceTiles) или -1, если пара
// не aligned по оси/знаку направления, лежит на разных z или дальше предела.
int underground_distance(const UndergroundBelt& belt) noexcept;

// underground_distance >= 0.
bool underground_valid(const UndergroundBelt& belt) noexcept;

// Положить предмет на вход. false — пара уже везёт груз (вход занят) или
// предмет пустой. Вход и выход при этом не меняются.
bool underground_insert(UndergroundBelt& belt, const ItemStack& stack) noexcept;

// Шаг транзита. Возвращает true, если груз доехал и лёг во входной слот
// `exit`. Пока `exit` полон, груз остаётся в пути с progress == 1 (пробка), а
// не снимается: потерь нет. Повторный вызов после освобождения выхода выложит
// груз.
bool underground_update(UndergroundBelt& belt, float dt_seconds, BeltSegment& exit) noexcept;

// Полный тик пары «лента -> подземная лента -> лента»: доставляет груз, затем,
// если пара свободна, забирает предмет с конца `from`. true — груз выложен в
// `to` на этом вызове. Предмет снимается с источника только после того, как
// лёг в транзит, и выкладывается в приёмник только если там есть место —
// перенос атомарный.
bool underground_transfer(UndergroundBelt& belt, float dt_seconds, BeltSegment& from,
                          BeltSegment& to) noexcept;

// --- Маршруты сети ---------------------------------------------------------

// Маршрут (M6-BELT-02): «предмет с конца `from` переезжает на вход `to`»,
// если фильтр его пропускает. Обычная связь (`add_link`) — это маршрут без
// фильтра с приоритетом 3, поэтому старые сети ведут себя как раньше.
//
// Фильтр повторяет фильтр вставки: `filter_item` (0 = любой предмет) и
// `tag_mask` (0 = любой тег). Маска без `TagMatcher` не пропускает ничего:
// проверить теги нечем.
//
// `priority` — 1 (высший) .. 5 (низший). Маршруты с меньшим числом
// рассматриваются раньше; внутри одной полосы приоритета выходы чередуются
// (round-robin). `enabled=false` маршрут не участвует, но остаётся в сети.
struct Route {
  static constexpr std::uint8_t kHighestPriority = 1;
  static constexpr std::uint8_t kLowestPriority = 5;
  static constexpr std::uint8_t kPriorityLevels = kLowestPriority; // полос 1..5
  static constexpr std::uint8_t kDefaultPriority = 3;              // HaulRequest

  std::uint32_t from = 0;
  std::uint32_t to = 0;
  DefId filter_item = kInvalidDef; // 0 = любой предмет
  std::uint64_t tag_mask = 0;      // 0 = любой тег
  std::uint8_t priority = kDefaultPriority;
  bool enabled = true;
};

// Приоритет в допустимом диапазоне 1..5.
bool valid_priority(std::uint8_t priority) noexcept;

// Пропускает ли маршрут этот предмет (занятый слот + filter_item + tag_mask).
// `enabled` здесь не проверяется: выключенные маршруты отсекает BeltSystem.
bool route_accepts(const Route& route, const ItemStack& stack, TagMatcher matcher,
                   void* context) noexcept;

// --- Сеть лент ------------------------------------------------------------

// Набор сегментов + связи между ними + статистика. Тик — 20 Гц.
//
// Связи: `add_link(from, to)` — «предмет с конца `from` переезжает на вход
// `to`». Несколько связей из одного сегмента — split (курсор чередует
// выходы), несколько связей в один сегмент — merge (первый занявший вход
// забирает предмет, остальные ждут; потерь нет).
//
// Маршруты (`add_route`) — то же плюс фильтр по предмету/тегу и приоритет.
// `add_link(from, to)` эквивалентен `add_route(from, to)` без фильтра с
// приоритетом 3.
class BeltSystem {
public:
  using Route = belts::Route; // BeltSystem::Route — тот же тип, что belts::Route
  static constexpr std::uint8_t kDefaultPriority = Route::kDefaultPriority;

  struct Stats {
    std::uint32_t segments = 0;               // сегментов в системе
    std::uint32_t stacks = 0;                 // занятых слотов (на последнем тике)
    std::uint64_t units = 0;                  // единиц предметов (на последнем тике)
    std::uint32_t moved_stacks = 0;           // сдвинулось за последний тик
    std::uint64_t transfers = 0;              // успешных переносов по связям всего
    std::uint64_t underground_deliveries = 0; // выдач из-под земли всего
    std::uint64_t ticks = 0;                  // тиков выполнено
  };

  BeltSystem() = default;
  explicit BeltSystem(std::size_t segment_capacity);

  // Копия сегмента; возвращает его индекс. false-пути нет: индекс — size_t.
  std::uint32_t add_segment(const BeltSegment& segment);

  BeltSegment* segment(std::uint32_t index) noexcept;
  const BeltSegment* segment(std::uint32_t index) const noexcept;
  std::size_t segment_count() const noexcept {
    return segments_.size();
  }

  // Связь from -> to без фильтра, приоритет 3. false — индексы вне диапазона
  // или from == to.
  bool add_link(std::uint32_t from, std::uint32_t to);

  // Маршрут from -> to с фильтром и приоритетом. false — индексы вне
  // диапазона, from == to или priority вне 1..5. Порядок вызовов сохраняется
  // внутри одной полосы приоритета (split чередует выходы именно в нём).
  bool add_route(std::uint32_t from, std::uint32_t to, DefId filter_item = kInvalidDef,
                 std::uint64_t tag_mask = 0, std::uint8_t priority = kDefaultPriority);

  // Включить/выключить все маршруты from -> to. false — таких маршрутов нет.
  bool set_route_enabled(std::uint32_t from, std::uint32_t to, bool enabled);

  // Удалить все маршруты (связи add_link — тоже маршруты).
  void clear_routes();

  // Подземная связь from -> to: предмет уходит с конца `from`, едет под
  // землёй и появляется во входном слоте `to`. Геометрия проверяется по
  // сегментам: `to.start` обязан лежать на оси направления `from` на 1..4
  // тайла за его концом (вход = последний тайл from + 1). false — индексы вне
  // диапазона, from == to, пустой/битый сегмент или недопустимая дальность.
  bool add_underground(std::uint32_t from, std::uint32_t to);

  // Сколько подземных связей и состояние одной из них (nullptr — вне
  // диапазона). Нужно для отладки/тестов: груз в пути не лежит на сегментах,
  // поэтому не входит в stats().stacks/units, пока не выложен.
  std::size_t underground_count() const noexcept {
    return underground_.size();
  }
  const UndergroundBelt* underground(std::size_t index) const noexcept;

  // Источник тегов для `tag_mask` маршрутов. nullptr — маршруты с маской
  // ничего не принимают (как вставки без TagMatcher).
  void set_tag_matcher(TagMatcher matcher, void* context) noexcept;

  // Сколько всего маршрутов/связей (route_count — то же число, новее по имени).
  std::size_t link_count() const noexcept;
  std::size_t route_count() const noexcept;

  // Сдвиг всех сегментов, затем переносы по связям: не больше одного
  // предмета с источника за тик.
  void tick(float dt_seconds = kTickSeconds);

  const Stats& stats() const noexcept {
    return stats_;
  }

  // Полный пересчёт stacks/units (после правок через segment()) — без сдвига.
  void recount() noexcept;

private:
  // Полоса приоритета внутри Group::routes: маршруты полосы лежат подряд.
  struct Band {
    std::uint32_t begin = 0;
    std::uint32_t count = 0;
  };

  // Маршруты одного источника, отсортированные по priority (стабильно).
  struct Group {
    std::uint32_t from = 0;
    std::vector<Route> routes;
    std::array<Band, Route::kPriorityLevels> bands{};
    std::array<std::uint32_t, Route::kPriorityLevels> cursors{}; // round-robin
  };

  Group& group_for(std::uint32_t from);
  static void rebuild_bands(Group& group) noexcept;

  // Подземная связь: индексы сегментов + транзитное состояние пары.
  struct UndergroundLink {
    std::uint32_t from = 0;
    std::uint32_t to = 0;
    UndergroundBelt belt;
  };

  std::vector<BeltSegment> segments_;
  std::vector<float> phases_;
  std::vector<Group> groups_;
  std::vector<UndergroundLink> underground_;
  TagMatcher tag_matcher_ = nullptr;
  void* tag_context_ = nullptr;
  Stats stats_{};
};

} // namespace belts
} // namespace nd
