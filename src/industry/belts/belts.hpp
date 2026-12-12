#pragma once

// ---------------------------------------------------------------------------
// src/industry/belts/belts.hpp — конвейеры и вставки (M6-BELT-01).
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

// --- Сеть лент ------------------------------------------------------------

// Набор сегментов + связи между ними + статистика. Тик — 20 Гц.
//
// Связи: `add_link(from, to)` — «предмет с конца `from` переезжает на вход
// `to`». Несколько связей из одного сегмента — split (курсор чередует
// выходы), несколько связей в один сегмент — merge (первый занявший вход
// забирает предмет, остальные ждут; потерь нет).
class BeltSystem {
public:
  struct Stats {
    std::uint32_t segments = 0;     // сегментов в системе
    std::uint32_t stacks = 0;       // занятых слотов (на последнем тике)
    std::uint64_t units = 0;        // единиц предметов (на последнем тике)
    std::uint32_t moved_stacks = 0; // сдвинулось за последний тик
    std::uint64_t transfers = 0;    // успешных переносов по связям всего
    std::uint64_t ticks = 0;        // тиков выполнено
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

  // Связь from -> to. false — индексы вне диапазона или from == to.
  bool add_link(std::uint32_t from, std::uint32_t to);
  std::size_t link_count() const noexcept;

  // Сдвиг всех сегментов, затем переносы по связям (по одному на источник).
  void tick(float dt_seconds = kTickSeconds);

  const Stats& stats() const noexcept {
    return stats_;
  }

  // Полный пересчёт stacks/units (после правок через segment()) — без сдвига.
  void recount() noexcept;

private:
  struct Outgoing {
    std::uint32_t from = 0;
    std::vector<std::uint32_t> to; // несколько выходов = split
    std::uint32_t cursor = 0;      // чередование выходов
  };

  std::vector<BeltSegment> segments_;
  std::vector<float> phases_;
  std::vector<Outgoing> outgoing_;
  Stats stats_{};
};

} // namespace belts
} // namespace nd
