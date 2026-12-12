// tests/integration/test_contracts.cpp — контрактные smoke-тесты (T0.11).
//
// Зона: tests/integration/** (tester, AGENTS.md §2).
//
// Что проверяем на этапе M0:
//   * размеры и выравнивание горячих структур зафиксированы (Tile, ItemStack,
//     GlyphInstance, BeltSegment: 128 слотов);
//   * тривиальные типы конструируются и имеют задокументированные значения
//     по умолчанию;
//   * Archive: round-trip bytes/string, out-of-bounds -> !ok();
//   * Rng: фиксированный сид воспроизводим;
//   * Clock: 1200 тиков в дне, 28 дней в месяце, 12 месяцев в году;
//   * Registry: невалидный/отсутствующий деф отклоняется (kInvalidDef/0).
//
// Тесты не используют реальное время, сеть и гонки: только чистые значения.
// Реальная загрузка JSON-дефов появится в M2 — здесь проверяется контракт
// пустого реестра, а не парсер.

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <type_traits>

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

#include <contracts/combat.hpp>
#include <contracts/core.hpp>
#include <contracts/data.hpp>
#include <contracts/economy.hpp>
#include <contracts/entities.hpp>
#include <contracts/industry.hpp>
#include <contracts/render.hpp>
#include <contracts/sim.hpp>
#include <contracts/world.hpp>
#include <contracts/worldgen.hpp>

// ---------------------------------------------------------------------------
// Размеры — часть формата сохранения и ABI рендера. static_assert здесь
// дублирует контракт намеренно: если контракт поменяют, тест упадёт на
// компиляции, а не в рантайме сохранения.
// ---------------------------------------------------------------------------

static_assert(sizeof(nd::Tile) == 16, "Tile должен оставаться 16 байт");
static_assert(offsetof(nd::Tile, reserved) == 12, "раскладка Tile — часть формата сейва");
static_assert(sizeof(nd::ItemStack) == 12, "ItemStack должен оставаться 12 байт");
static_assert(sizeof(nd::GlyphInstance) == 6, "GlyphInstance ABI — 6 байт");
static_assert(sizeof(nd::RecipeStack) == 8, "RecipeStack должен оставаться 8 байт");
static_assert(sizeof(nd::Needs) == 8, "Needs — ровно один байт на NeedKind");

static_assert(nd::BeltSegment::MAX_LEN == 32, "лента — не больше 32 тайлов");
static_assert(nd::BeltSegment::SLOTS_PER_TILE == 4, "4 слота на тайл ленты");
static_assert(nd::BeltSegment::MAX_LEN * nd::BeltSegment::SLOTS_PER_TILE == 128,
              "сегмент ленты держит 128 стеков");
static_assert(sizeof(nd::BeltSegment::slots) == 128 * sizeof(nd::ItemStack),
              "слоты ленты хранятся плотно, без выравнивающих вставок");

static_assert(std::is_trivially_copyable_v<nd::ItemStack>, "ItemStack копируется лентами");
static_assert(std::is_trivially_copyable_v<nd::GlyphInstance>, "GlyphInstance грузится как байты");
static_assert(std::is_trivially_copyable_v<nd::Tile>, "Tile — плотные массивы");
static_assert(std::is_trivially_copyable_v<nd::Vec3i>, "Vec3i — значение");
static_assert(std::is_trivially_copyable_v<nd::PowerNode>, "PowerNode — значение");

static_assert(nd::kBaseTickHz == 20, "базовый тик — 20 Гц");
static_assert(nd::kInvalidDef == 0, "DefId 0 зарезервирован под «нет дефа»");
static_assert(static_cast<std::uint8_t>(nd::DefKind::Event) <
                  static_cast<std::uint8_t>(nd::DefKind::Count),
              "Count идёт после всех реальных DefKind");

namespace {

// Модель часов из комментария nd::Clock: 1 день = 1200 тиков, 28 дней в
// месяце, 12 месяцев в году. Нужна только для проверки инварианта; игровые
// часы двигает sim (M1+).
void advance_ticks(nd::Clock& clock, std::uint64_t ticks) {
  constexpr std::uint64_t kTicksPerDay = 1200;
  constexpr std::uint32_t kDaysPerMonth = 28;
  constexpr std::uint32_t kMonthsPerYear = 12;

  for (std::uint64_t i = 0; i < ticks; ++i) {
    ++clock.tick;
    ++clock.tick_in_day;
    if (clock.tick_in_day == kTicksPerDay) {
      clock.tick_in_day = 0;
      ++clock.day;
      if (clock.day > kDaysPerMonth) {
        clock.day = 1;
        ++clock.month;
        if (clock.month > kMonthsPerYear) {
          clock.month = 1;
          ++clock.year;
        }
      }
    }
  }
}

std::uint64_t rng_digest(std::uint64_t seed) {
  nd::Rng rng{seed};
  std::uint64_t hash = 1469598103934665603ULL;
  for (int i = 0; i < 64; ++i) {
    hash ^= static_cast<std::uint64_t>(rng.next_u32());
    hash *= 1099511628211ULL;
  }
  return hash;
}

} // namespace

// ---------------------------------------------------------------------------
// Конструирование тривиальных типов и значения по умолчанию
// ---------------------------------------------------------------------------

TEST_CASE("contracts: trivial structs are constructible with documented defaults", "[contracts]") {
  const nd::Vec3i tile{};
  REQUIRE(tile.x == 0);
  REQUIRE(tile.y == 0);
  REQUIRE(tile.z == 0);

  const nd::Vec2f sub{};
  REQUIRE(sub.x == 0.0f);
  REQUIRE(sub.y == 0.0f);

  const nd::Tile tile_default{};
  REQUIRE(tile_default.type == 0);
  REQUIRE(tile_default.liquid == 0);
  REQUIRE(tile_default.liquid_level == 0);
  REQUIRE(tile_default.gas == 0);
  REQUIRE(tile_default.light == 0);
  REQUIRE(tile_default.flags == 0);
  REQUIRE(tile_default.material == 0);
  REQUIRE(tile_default.temperature_dk == nd::kRoomTemperatureDk);
  REQUIRE(tile_default.reserved == 0);

  nd::Tile tile_custom{};
  tile_custom.type = 3;
  tile_custom.liquid = 2;
  tile_custom.liquid_level = 7;
  tile_custom.temperature_dk = 4000;
  REQUIRE(tile_custom.type == 3);
  REQUIRE(tile_custom.liquid == 2);
  REQUIRE(tile_custom.liquid_level == 7);
  REQUIRE(tile_custom.temperature_dk == 4000);

  const nd::ItemStack stack{};
  REQUIRE(stack.def == nd::kInvalidDef);
  REQUIRE(stack.material == 0);
  REQUIRE(stack.quality == 0);
  REQUIRE(stack.count == 0);
  REQUIRE(stack.durability == 0);
  REQUIRE(stack.record == 0);

  const nd::GlyphInstance glyph{};
  REQUIRE(glyph.glyph == 0);
  REQUIRE(glyph.fg == 0);
  REQUIRE(glyph.bg == 0);
  REQUIRE(glyph.flags == 0);

  const nd::BeltSegment belt{};
  REQUIRE(belt.length == 0);
  REQUIRE(belt.direction == 0);
  REQUIRE(belt.slots.size() == 128);
  REQUIRE(belt.slots[0].def == 0);
  REQUIRE(belt.slots[127].count == 0);

  const nd::PowerNode node{};
  REQUIRE(node.kind == nd::PowerNodeKind::Generator);
  REQUIRE(node.priority == 3);
  REQUIRE(node.capacity_j == 0.0f);
  REQUIRE(node.max_discharge_w == 0.0f);
  REQUIRE(node.charge_j == 0.0f);

  const nd::Item item{};
  REQUIRE(item.temperature_dk == nd::kRoomTemperatureDk);
  REQUIRE(item.stack == 1);
  REQUIRE(item.container == nd::kNoEntity);

  const nd::ItemRecord record{};
  REQUIRE(record.recipe == 0);
  REQUIRE(record.maker == nd::kNoEntity);
  REQUIRE(record.created_tick == 0);
  REQUIRE(record.origin_site == 0);
}

// Machine: значения по умолчанию и поведение заглушки при отсутствии входа.
TEST_CASE("contracts: machine defaults and empty consume", "[contracts]") {
  nd::Machine machine{};
  REQUIRE(machine.def == 0);
  REQUIRE(machine.recipe == 0);
  REQUIRE(machine.progress == 0.0f);
  REQUIRE(machine.power_draw_w == 0.0f);
  REQUIRE(machine.heat_w == 0.0f);
  REQUIRE(machine.state == 0);
  REQUIRE(machine.input.empty());
  REQUIRE(machine.output.empty());
  REQUIRE(machine.pending_inputs().empty());

  // Контракт: consume() при отсутствии входа возвращает false и ничего не
  // меняет (на M0 реализация — заглушка; на M3 проверим реальный расход).
  const nd::ItemStack wanted{};
  REQUIRE_FALSE(machine.consume(wanted));
  REQUIRE(machine.input.empty());
}

// ---------------------------------------------------------------------------
// Единицы температуры: хранение — децикельвины, конвертация — на границе.
// ---------------------------------------------------------------------------

TEST_CASE("contracts: temperature helpers round-trip and clamp", "[contracts]") {
  REQUIRE(nd::kMaxTemperatureDk + 1 == nd::kInvalidTemperatureDk);
  REQUIRE(nd::kRoomTemperatureDk < nd::kMaxTemperatureDk);

  REQUIRE(std::fabs(nd::dk_to_kelvin(nd::kRoomTemperatureDk) - 293.2) < 1.0e-9);
  REQUIRE(nd::kelvin_to_dk(293.2) == nd::kRoomTemperatureDk);

  // Невалидные значения не превращаются в «очень горячо».
  REQUIRE(nd::kelvin_to_dk(-1.0) == 0);
  REQUIRE(nd::kelvin_to_dk(0.0) == 0);
  REQUIRE(nd::kelvin_to_dk(std::nan("")) == 0);
  REQUIRE(nd::kelvin_to_dk(1.0e9) == nd::kMaxTemperatureDk);
}

// ---------------------------------------------------------------------------
// Частоты систем: интервал в тиках и Гц — часть расписания симуляции.
// ---------------------------------------------------------------------------

TEST_CASE("contracts: system rates map to documented intervals", "[contracts]") {
  const std::array<nd::SystemRate, 7> rates{
      nd::SystemRate::Hz20,   nd::SystemRate::Hz10, nd::SystemRate::Hz4,    nd::SystemRate::Hz1,
      nd::SystemRate::HzHalf, nd::SystemRate::Hz2,  nd::SystemRate::HzTenth};
  const std::array<std::uint32_t, 7> intervals{1, 2, 5, 20, 40, 10, 200};
  const std::array<float, 7> hertz{20.0f, 10.0f, 4.0f, 1.0f, 0.5f, 2.0f, 0.1f};

  for (std::size_t i = 0; i < rates.size(); ++i) {
    REQUIRE(nd::system_rate_interval_ticks(rates[i]) == intervals[i]);
    REQUIRE(nd::system_rate_hz(rates[i]) == hertz[i]);
  }
}

// ---------------------------------------------------------------------------
// Часы: 20 Гц, 1200 тиков в дне, 28 дней в месяце, 12 месяцев в году.
// ---------------------------------------------------------------------------

TEST_CASE("contracts: clock is 1200 ticks per day", "[contracts]") {
  REQUIRE(nd::kBaseTickHz == 20);
  REQUIRE(nd::kBaseTickHz * 60u == 1200u); // день = 60 секунд на x1

  nd::Clock clock{};
  REQUIRE(clock.tick == 0);
  REQUIRE(clock.tick_in_day == 0);
  REQUIRE(clock.day == 1);
  REQUIRE(clock.month == 1);
  REQUIRE(clock.year == 1);

  advance_ticks(clock, 1199);
  REQUIRE(clock.tick == 1199);
  REQUIRE(clock.tick_in_day == 1199);
  REQUIRE(clock.day == 1);

  advance_ticks(clock, 1);
  REQUIRE(clock.tick == 1200);
  REQUIRE(clock.tick_in_day == 0);
  REQUIRE(clock.day == 2);
  REQUIRE(clock.month == 1);
  REQUIRE(clock.year == 1);

  nd::Clock month_clock{};
  advance_ticks(month_clock, 1200ULL * 28);
  REQUIRE(month_clock.day == 1);
  REQUIRE(month_clock.month == 2);
  REQUIRE(month_clock.year == 1);

  nd::Clock year_clock{};
  advance_ticks(year_clock, 1200ULL * 28 * 12);
  REQUIRE(year_clock.day == 1);
  REQUIRE(year_clock.month == 1);
  REQUIRE(year_clock.year == 2);
}

// ---------------------------------------------------------------------------
// Rng: фиксированный сид воспроизводим, диапазоны соблюдаются.
// ---------------------------------------------------------------------------

TEST_CASE("contracts: rng with a fixed seed is reproducible", "[contracts]") {
  nd::Rng first{123456789ULL};
  nd::Rng second{123456789ULL};

  std::array<std::uint32_t, 32> first_sequence{};
  std::array<std::uint32_t, 32> second_sequence{};
  for (std::size_t i = 0; i < first_sequence.size(); ++i) {
    first_sequence[i] = first.next_u32();
    second_sequence[i] = second.next_u32();
  }

  REQUIRE(first_sequence == second_sequence);
  REQUIRE(first.state == second.state);

  // Другой сид даёт другой поток (фиксированные сиды — не flaky).
  nd::Rng other{987654321ULL};
  REQUIRE(other.next_u32() != first_sequence[0]);

  nd::Rng digest_a{7};
  nd::Rng digest_b{7};
  REQUIRE(rng_digest(7) == rng_digest(7));
  REQUIRE(rng_digest(7) != rng_digest(8));
  REQUIRE(digest_a.state == digest_b.state);
}

TEST_CASE("contracts: rng float and range stay inside bounds", "[contracts]") {
  nd::Rng rng{42};
  for (int i = 0; i < 1000; ++i) {
    const float value = rng.next_float();
    REQUIRE(value >= 0.0f);
    REQUIRE(value < 1.0f);

    const int ranged = rng.range(3, 7);
    REQUIRE(ranged >= 3);
    REQUIRE(ranged <= 7);
  }

  // Контракт: диапазон inclusive с обеих сторон; hi <= lo даёт lo.
  REQUIRE(rng.range(5, 5) == 5);
  REQUIRE(rng.range(9, 2) == 9);
}

// ---------------------------------------------------------------------------
// Archive: единственный примитив сериализации.
// ---------------------------------------------------------------------------

TEST_CASE("contracts: archive round-trips bytes and strings", "[contracts]") {
  REQUIRE(nd::kArchiveEndianTag == 0x01020304u);

  nd::Archive writer;
  writer.writing = true;

  std::uint32_t tag = nd::kArchiveEndianTag;
  writer.field(tag);

  std::string text = "material:steel";
  writer.string(text);

  std::array<std::uint8_t, 5> raw{1, 2, 3, 4, 5};
  writer.bytes(raw.data(), raw.size());

  REQUIRE(writer.ok());
  REQUIRE(writer.position == writer.storage.size());
  REQUIRE_FALSE(writer.storage.empty());

  nd::Archive reader;
  reader.writing = false;
  reader.storage = writer.storage;
  reader.position = 0;

  std::uint32_t tag_read = 0;
  reader.field(tag_read);
  std::string text_read;
  reader.string(text_read);
  std::array<std::uint8_t, 5> raw_read{};
  reader.bytes(raw_read.data(), raw_read.size());

  REQUIRE(reader.ok());
  REQUIRE(reader.position == reader.storage.size());
  REQUIRE(tag_read == nd::kArchiveEndianTag);
  REQUIRE(text_read == text);
  REQUIRE(raw_read == raw);
}

TEST_CASE("contracts: archive round-trips an empty string", "[contracts]") {
  nd::Archive writer;
  writer.writing = true;
  std::string empty;
  writer.string(empty);
  REQUIRE(writer.ok());

  nd::Archive reader;
  reader.writing = false;
  reader.storage = writer.storage;
  reader.position = 0;
  std::string read = "непустая строка";
  reader.string(read);
  REQUIRE(reader.ok());
  REQUIRE(read.empty());
}

TEST_CASE("contracts: archive rejects out-of-bounds reads", "[contracts]") {
  // bounds() — предварительная проверка, не меняет состояние.
  nd::Archive probe;
  probe.writing = false;
  probe.storage.assign(4, std::byte{0});
  probe.position = 1;
  REQUIRE(probe.bounds(3));
  REQUIRE_FALSE(probe.bounds(4));
  REQUIRE(probe.bounds(0));

  nd::Archive writer_probe;
  writer_probe.writing = true;
  REQUIRE(writer_probe.bounds(0));
  REQUIRE_FALSE(writer_probe.bounds(1)); // в буфер ещё ничего не записано

  // Чтение uint32 из двух байт — ошибка, залипающая в failed/ok().
  nd::Archive short_reader;
  short_reader.writing = false;
  short_reader.storage.assign(2, std::byte{0xAB});
  short_reader.position = 0;
  std::uint32_t value = 0;
  short_reader.field(value);
  REQUIRE_FALSE(short_reader.ok());
  REQUIRE(short_reader.failed);

  // Ошибка залипает: следующее чтение не «лечит» архив.
  std::uint8_t byte = 0;
  short_reader.bytes(&byte, 1);
  REQUIRE_FALSE(short_reader.ok());

  // Пустой архив не отдаёт ни байта.
  nd::Archive empty_reader;
  empty_reader.writing = false;
  empty_reader.bytes(&byte, 1);
  REQUIRE_FALSE(empty_reader.ok());

  // Строка с длиной, для которой нет данных, тоже ошибка: value очищается.
  nd::Archive length_writer;
  length_writer.writing = true;
  std::uint32_t declared_length = 8;
  length_writer.field(declared_length);

  nd::Archive truncated_reader;
  truncated_reader.writing = false;
  truncated_reader.storage = length_writer.storage;
  truncated_reader.position = 0;
  std::string truncated_text = "мусор";
  truncated_reader.string(truncated_text);
  REQUIRE_FALSE(truncated_reader.ok());
  REQUIRE(truncated_text.empty());
}

// ---------------------------------------------------------------------------
// Registry: невалидный/отсутствующий деф отклоняется.
// ---------------------------------------------------------------------------

TEST_CASE("contracts: invalid def lookups are rejected", "[contracts]") {
  const nd::Registry registry{};

  REQUIRE(registry.find("material:does_not_exist") == nd::kInvalidDef);
  REQUIRE(registry.find(nd::DefKind::Item, "does_not_exist") == nd::kInvalidDef);
  REQUIRE(registry.find(nd::DefKind::Count, "material:steel") == nd::kInvalidDef);

  REQUIRE(registry.item(1) == nullptr);
  REQUIRE(registry.material(nd::kInvalidDef) == nullptr);
  REQUIRE(registry.recipe(1) == nullptr);
  REQUIRE(registry.tag("tag:does_not_exist") == nullptr);
  REQUIRE_FALSE(registry.def(nd::DefKind::Item, 1).has_value());

  struct KindPrefix {
    nd::DefKind kind;
    const char* prefix;
  };
  const std::array<KindPrefix, 4> explicit_prefixes{{
      {nd::DefKind::Material, "material"},
      {nd::DefKind::Item, "item"},
      {nd::DefKind::Event, "event"},
      {nd::DefKind::Plant, "plant"},
  }};

  for (const KindPrefix& entry : explicit_prefixes) {
    REQUIRE(nd::is_valid_def_kind(entry.kind));
    REQUIRE(std::string(nd::def_kind_prefix(entry.kind)) == entry.prefix);
  }

  for (std::uint8_t i = 0; i < static_cast<std::uint8_t>(nd::DefKind::Count); ++i) {
    const auto kind = static_cast<nd::DefKind>(i);
    REQUIRE(nd::is_valid_def_kind(kind));
    REQUIRE(*(nd::def_kind_prefix(kind)) != '\0');
  }

  REQUIRE_FALSE(nd::is_valid_def_kind(nd::DefKind::Count));
  REQUIRE(std::string(nd::def_kind_prefix(nd::DefKind::Count)).empty());
}
