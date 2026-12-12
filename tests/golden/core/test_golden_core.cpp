// tests/golden/core/test_golden_core.cpp — golden-сцена ядра (M1-TESTS-01).
//
// Зона: tests/golden/core/** (tester, AGENTS.md §2).
//
// Назначение: зафиксировать воспроизводимость ядра в режиме
// `--workers=1 --fixed-rng --seed=N`. Сцена использует только контрактные
// Clock/Rng и зоны core (Ecs, EventBus), никакого реального времени, сети и
// потоков: результат обязан быть побитово одинаковым между прогонами.
//
// Инварианты (гейт tasks/M1_core.yaml M1-TESTS-01):
//   * один сид -> одинаковый checksum, в том числе между двумя прогонами сцены
//     в одном процессе и между двумя запусками бинарника (helper сравнивает
//     строку `hash=` в tests/tools/core);
//   * разные сиды -> разный checksum;
//   * 1200 тиков = один день, 336 дней = один год (календарь ядра);
//   * события живут один тик: число dispatch = числу тиков, payload-тик
//     доставляется ровно один раз.
//
// Коды возврата: 0 — ок, 1 — инвариант нарушен, 2 — флаг пока не поддержан,
// 64 — ошибка аргументов.
//
// Сцена намеренно не пишет «полный дамп»: checksum — это FNV-подобная свёртка
// состояния, а не эталонный файл. Golden-файлы с полным состоянием ломаются от
// любого безобидного изменения и не проверяют инварианты.

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include "contracts/core.hpp"
#include "contracts/entities.hpp"
#include "contracts/sim.hpp"

#include "ecs.hpp"
#include "rng.hpp"
#include "time.hpp"

namespace {

constexpr std::uint64_t kDefaultSeed = 0x5EED1234ULL;
constexpr int kDefaultTicks = 240;
constexpr int kDefaultEntities = 1000;
constexpr int kMaxTicks = 100000;
constexpr int kMaxEntities = 10000;
constexpr int kMaxWorkers = 1024;
constexpr int kWrap = 128; // координата сцены замыкается в [0, kWrap)

constexpr int kExitOk = 0;
constexpr int kExitFailed = 1;
constexpr int kExitUnsupported = 2;
constexpr int kExitUsage = 64;

struct Options {
  bool fixed_rng = false;
  int workers = 1;
  std::uint64_t seed = kDefaultSeed;
  int ticks = kDefaultTicks;
  int entities = kDefaultEntities;
};

enum class ParseStatus { Ok, Help, UsageError, Unsupported };

const char* usage_text() {
  return "tests_core_golden — golden-сцена ядра «Глубины» (M1)\n"
         "\n"
         "Использование:\n"
         "  tests_core_golden --workers=1 --fixed-rng [--seed=N] [--ticks=N]\n"
         "                    [--entities=N]\n"
         "\n"
         "Опции:\n"
         "  --workers=N    воркеров сцены; на M1 поддержан только 1\n"
         "  --fixed-rng    обязателен: фиксированный сид вместо случайного\n"
         "  --seed=N       сид сцены (по умолчанию 0x5EED1234)\n"
         "  --ticks=N      тиков сцены, 1..100000 (по умолчанию 240)\n"
         "  --entities=N   сущностей сцены, 1..10000 (по умолчанию 1000)\n"
         "  -h, --help     эта справка\n"
         "\n"
         "Коды возврата: 0 — ок, 1 — инвариант нарушен, 2 — флаг не "
         "поддержан, 64 — ошибка аргументов.\n";
}

bool parse_u64(std::string_view text, std::uint64_t& out) {
  if (text.empty()) {
    return false;
  }
  const std::string buffer(text);
  errno = 0;
  char* end = nullptr;
  const unsigned long long value = std::strtoull(buffer.c_str(), &end, 10);
  if (errno != 0 || end == buffer.c_str() || *end != '\0') {
    return false;
  }
  out = static_cast<std::uint64_t>(value);
  return true;
}

bool parse_int(std::string_view text, int& out) {
  if (text.empty()) {
    return false;
  }
  const std::string buffer(text);
  errno = 0;
  char* end = nullptr;
  const long long value = std::strtoll(buffer.c_str(), &end, 10);
  if (errno != 0 || end == buffer.c_str() || *end != '\0') {
    return false;
  }
  if (value < -2147483647LL || value > 2147483647LL) {
    return false;
  }
  out = static_cast<int>(value);
  return true;
}

ParseStatus parse_args(int argc, const char* const* argv, Options& options, std::string& error) {
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg(argv[i]);

    if (arg == "-h" || arg == "--help") {
      return ParseStatus::Help;
    }
    if (arg == "--fixed-rng") {
      options.fixed_rng = true;
      continue;
    }

    std::string_view key = arg;
    std::string_view inline_value;
    bool has_inline = false;
    const std::size_t equal = arg.find('=');
    if (equal != std::string_view::npos) {
      key = arg.substr(0, equal);
      inline_value = arg.substr(equal + 1);
      has_inline = true;
    }

    const auto take_value = [&](std::string_view& out) -> bool {
      if (has_inline) {
        out = inline_value;
        return true;
      }
      if (i + 1 >= argc) {
        error = "опция '" + std::string(key) + "' требует значения";
        return false;
      }
      out = std::string_view(argv[++i]);
      return true;
    };

    std::string_view value;
    if (key == "--workers") {
      if (!take_value(value)) {
        return ParseStatus::UsageError;
      }
      int workers = 0;
      if (!parse_int(value, workers) || workers < 1 || workers > kMaxWorkers) {
        error = "--workers: ожидается 1.." + std::to_string(kMaxWorkers) + ", получено '" +
                std::string(value) + "'";
        return ParseStatus::UsageError;
      }
      options.workers = workers;
    } else if (key == "--seed") {
      if (!take_value(value)) {
        return ParseStatus::UsageError;
      }
      std::uint64_t seed = 0;
      if (!parse_u64(value, seed)) {
        error = "--seed: ожидается беззнаковое целое, получено '" + std::string(value) + "'";
        return ParseStatus::UsageError;
      }
      options.seed = seed;
    } else if (key == "--ticks") {
      if (!take_value(value)) {
        return ParseStatus::UsageError;
      }
      int ticks = 0;
      if (!parse_int(value, ticks) || ticks < 1 || ticks > kMaxTicks) {
        error = "--ticks: ожидается 1.." + std::to_string(kMaxTicks) + ", получено '" +
                std::string(value) + "'";
        return ParseStatus::UsageError;
      }
      options.ticks = ticks;
    } else if (key == "--entities") {
      if (!take_value(value)) {
        return ParseStatus::UsageError;
      }
      int entities = 0;
      if (!parse_int(value, entities) || entities < 1 || entities > kMaxEntities) {
        error = "--entities: ожидается 1.." + std::to_string(kMaxEntities) + ", получено '" +
                std::string(value) + "'";
        return ParseStatus::UsageError;
      }
      options.entities = entities;
    } else {
      error = "неизвестная опция '" + std::string(arg) + "'";
      return ParseStatus::UsageError;
    }
  }

  if (!options.fixed_rng) {
    error = "golden-сценарий требует --fixed-rng (иначе результат не детерминирован)";
    return ParseStatus::UsageError;
  }
  if (options.workers != 1) {
    error = "M1: поддержан только --workers=1; параллельная сцена ядра пока не "
            "детерминирована по аренам";
    return ParseStatus::Unsupported;
  }
  return ParseStatus::Ok;
}

// Свёртка состояния: boost-подобный hash_combine, детерминированный и
// независимый от платформы (только целочисленная арифметика).
void mix(std::uint64_t& hash, std::uint64_t value) {
  hash ^= value + 0x9E3779B97F4A7C15ULL + (hash << 6u) + (hash >> 2u);
}

// Приёмник TickBegin: считает доставки и свёртку payload-тиков. Живёт дольше
// подписки; dispatch() вызывает handler на своём потоке.
struct EventSink {
  std::uint64_t count = 0;
  std::uint64_t sum = 0;
  std::uint64_t hash = 1469598103934665603ULL;
};

void on_tick_begin(void* owner, const void* payload, std::size_t size) {
  auto* sink = static_cast<EventSink*>(owner);
  ++sink->count;
  if (payload == nullptr || size != sizeof(nd::Tick)) {
    return;
  }
  nd::Tick tick = 0;
  // Payload гарантированно выровнен на max_align_t; копируем байтами, чтобы не
  // зависеть от выравнивания const void*.
  std::memcpy(&tick, payload, sizeof(tick));
  sink->sum += tick;
  mix(sink->hash, tick);
}

struct SceneResult {
  std::uint64_t hash = 0;
  std::uint64_t event_hash = 0;
  std::uint64_t events = 0;
  nd::Tick tick = 0;
  std::uint32_t tick_in_day = 0;
  std::uint32_t day = 0;
  std::uint32_t month = 0;
  std::uint32_t year = 0;
};

// Детерминированная сцена: 1000 сущностей, per-entity Rng, тик часов, событие
// TickBegin на тик и checksum состояния в порядке создания (порядок view EnTT
// не гарантирован, поэтому он в checksum не входит).
SceneResult run_scene(std::uint64_t seed, int ticks, int entity_count) {
  nd::ecs::Ecs ecs;
  std::vector<nd::EntityId> ids;
  std::vector<nd::Rng> rngs;
  ids.reserve(static_cast<std::size_t>(entity_count));
  rngs.reserve(static_cast<std::size_t>(entity_count));

  for (int i = 0; i < entity_count; ++i) {
    const nd::EntityId entity = ecs.create();

    nd::Position position{};
    position.tile.x = static_cast<std::int16_t>(i % kWrap);
    position.tile.y = static_cast<std::int16_t>((i * 7) % kWrap);
    ecs.emplace<nd::Position>(entity, position);

    nd::Needs needs{};
    needs.hunger = static_cast<std::uint8_t>(255 - (i % 200));
    needs.thirst = static_cast<std::uint8_t>(255 - (i % 120));
    ecs.emplace<nd::Needs>(entity, needs);

    nd::Mood mood{};
    mood.stress = static_cast<std::int16_t>(i % 100);
    mood.mood = static_cast<std::int16_t>((i % 201) - 100);
    ecs.emplace<nd::Mood>(entity, mood);

    ids.push_back(entity);
    // Фаза + 1: phase 0 оставлена корневому сиду, чтобы потоки не совпали.
    rngs.push_back(nd::split_rng(seed, static_cast<std::uint64_t>(i) + 1u));
  }

  nd::EventBus bus;
  EventSink sink;
  bus.subscribe(nd::EventId::TickBegin, &sink, &on_tick_begin);

  nd::Clock clock{};
  std::uint64_t hash = 1469598103934665603ULL;

  for (int t = 0; t < ticks; ++t) {
    nd::advance(clock, 1);
    bus.publish(nd::EventId::TickBegin, clock.tick);

    for (std::size_t i = 0; i < ids.size(); ++i) {
      const nd::EntityId entity = ids[i];
      nd::Rng& rng = rngs[i];
      nd::Position& position = ecs.get<nd::Position>(entity);
      nd::Needs& needs = ecs.get<nd::Needs>(entity);
      nd::Mood& mood = ecs.get<nd::Mood>(entity);

      int next_x = static_cast<int>(position.tile.x) + rng.range(-1, 1);
      int next_y = static_cast<int>(position.tile.y) + rng.range(-1, 1);
      if (next_x < 0) {
        next_x = kWrap - 1;
      } else if (next_x >= kWrap) {
        next_x = 0;
      }
      if (next_y < 0) {
        next_y = kWrap - 1;
      } else if (next_y >= kWrap) {
        next_y = 0;
      }
      position.tile.x = static_cast<std::int16_t>(next_x);
      position.tile.y = static_cast<std::int16_t>(next_y);

      const int hunger = static_cast<int>(needs.hunger) - 1;
      needs.hunger = static_cast<std::uint8_t>(hunger < 0 ? 255 : hunger);
      needs.thirst = static_cast<std::uint8_t>(rng.range(0, 255));

      int stress = static_cast<int>(mood.stress) + rng.range(-1, 1);
      if (stress < 0) {
        stress = 0;
      } else if (stress > 100) {
        stress = 100;
      }
      mood.stress = static_cast<std::int16_t>(stress);
      mood.mood = static_cast<std::int16_t>(rng.range(-100, 100));
    }

    bus.dispatch();

    // Checksum порядка создания: дескрипторы, позиции, потребности, настроение
    // и время. Любое расхождение в поведении ядра меняет hash.
    for (const nd::EntityId entity : ids) {
      const nd::Position& position = ecs.get<nd::Position>(entity);
      const nd::Needs& needs = ecs.get<nd::Needs>(entity);
      const nd::Mood& mood = ecs.get<nd::Mood>(entity);
      mix(hash, nd::ecs::entity_value(entity));
      mix(hash, static_cast<std::uint64_t>(static_cast<std::uint16_t>(position.tile.x)));
      mix(hash, static_cast<std::uint64_t>(static_cast<std::uint16_t>(position.tile.y)));
      mix(hash, needs.hunger);
      mix(hash, needs.thirst);
      mix(hash, static_cast<std::uint64_t>(static_cast<std::uint16_t>(mood.stress)));
      mix(hash, static_cast<std::uint64_t>(static_cast<std::uint16_t>(mood.mood + 100)));
    }
    mix(hash, clock.tick);
  }

  SceneResult result;
  result.hash = hash;
  result.event_hash = sink.hash;
  result.events = sink.count;
  result.tick = clock.tick;
  result.tick_in_day = clock.tick_in_day;
  result.day = clock.day;
  result.month = clock.month;
  result.year = clock.year;
  return result;
}

// Самопроверка парсера: не зависит от аргументов процесса, поэтому ctest
// проверяет и happy path, и отказы.
void check_parser(bool& ok) {
  std::string error;
  Options probe;

  const auto expect_status = [&](const char* label, int argc, const char* const* argv,
                                 ParseStatus expected) {
    probe = Options{};
    error.clear();
    const ParseStatus actual = parse_args(argc, argv, probe, error);
    if (actual != expected) {
      std::fprintf(stderr, "core_golden: FAIL: парсер '%s' вернул не ожидаемый статус\n", label);
      ok = false;
    }
  };

  {
    const char* args[] = {"golden"};
    expect_status("без --fixed-rng", 1, args, ParseStatus::UsageError);
  }
  {
    const char* args[] = {"golden", "--fixed-rng", "--workers=2"};
    expect_status("workers=2", 3, args, ParseStatus::Unsupported);
  }
  {
    const char* args[] = {"golden", "--fixed-rng", "--workers=0"};
    expect_status("workers=0", 3, args, ParseStatus::UsageError);
  }
  {
    const char* args[] = {"golden", "--fixed-rng", "--seed=abc"};
    expect_status("seed=abc", 3, args, ParseStatus::UsageError);
  }
  {
    const char* args[] = {"golden", "--fixed-rng", "--ticks=0"};
    expect_status("ticks=0", 3, args, ParseStatus::UsageError);
  }
  {
    const char* args[] = {"golden", "--fixed-rng", "--entities=0"};
    expect_status("entities=0", 3, args, ParseStatus::UsageError);
  }
  {
    const char* args[] = {"golden", "--fixed-rng", "--nope"};
    expect_status("неизвестная опция", 3, args, ParseStatus::UsageError);
  }
  {
    const char* args[] = {"golden", "-h"};
    expect_status("-h", 2, args, ParseStatus::Help);
  }

  // Значения через отдельный аргумент тоже принимаются.
  {
    const char* args[] = {"golden",  "--workers=1", "--fixed-rng", "--seed", "77",
                          "--ticks", "5",           "--entities",  "3"};
    probe = Options{};
    error.clear();
    const ParseStatus status = parse_args(9, args, probe, error);
    if (status != ParseStatus::Ok || probe.seed != 77 || probe.ticks != 5 || probe.entities != 3 ||
        probe.workers != 1 || !probe.fixed_rng) {
      std::fprintf(stderr, "core_golden: FAIL: парсер не провёл значения опций\n");
      ok = false;
    }
  }
}

} // namespace

int main(int argc, char** argv) {
  Options options;
  std::string error;
  const ParseStatus status = parse_args(argc, argv, options, error);

  if (status == ParseStatus::Help) {
    std::printf("%s", usage_text());
    return kExitOk;
  }
  if (status == ParseStatus::UsageError) {
    std::fprintf(stderr, "core_golden: %s\n\n%s", error.c_str(), usage_text());
    return kExitUsage;
  }
  if (status == ParseStatus::Unsupported) {
    std::fprintf(stderr, "core_golden: %s\n", error.c_str());
    return kExitUnsupported;
  }

  bool ok = true;
  const auto expect = [&ok](bool condition, const char* message) {
    if (!condition) {
      std::fprintf(stderr, "core_golden: FAIL: %s\n", message);
      ok = false;
    }
  };

  check_parser(ok);

  // Детерминизм: один сид — один checksum, в том числе между двумя прогонами
  // сцены в одном процессе.
  const SceneResult first = run_scene(options.seed, options.ticks, options.entities);
  const SceneResult second = run_scene(options.seed, options.ticks, options.entities);
  expect(first.hash == second.hash, "одинаковый сид дал разный checksum состояния");
  expect(first.event_hash == second.event_hash, "одинаковый сид дал разный checksum событий");
  expect(first.events == second.events, "одинаковый сид дал разное число событий");

  // Разные сиды — разные потоки RNG и разный checksum.
  const SceneResult other =
      run_scene(options.seed ^ 0x9E3779B97F4A7C15ULL, options.ticks, options.entities);
  expect(first.hash != other.hash, "разные сиды дали одинаковый checksum");

  // События живут ровно тик: по одной доставке TickBegin на тик.
  expect(first.events == static_cast<std::uint64_t>(options.ticks),
         "число доставленных событий != числу тиков");
  expect(first.tick == static_cast<nd::Tick>(options.ticks), "часы не прошли ticks тиков");

  // Часы: 1200 тиков — ровно один день, day начинается с 1.
  const SceneResult one_day = run_scene(options.seed, 1200, 4);
  expect(one_day.tick == 1200, "1200 тиков не дошли до tick=1200");
  expect(one_day.tick_in_day == 0u, "после 1200 тиков tick_in_day должен быть 0");
  expect(one_day.day == 2u, "после одного дня day должен стать 2");
  expect(one_day.month == 1u, "после одного дня месяц не должен меняться");

  // Год: 336 дней по 1200 тиков — прямой проход часов без сцены.
  nd::Clock calendar{};
  nd::advance(calendar, nd::ticks_per_year);
  expect(calendar.year == 2u, "через 336 дней год должен стать 2");
  expect(calendar.month == 1u, "через год месяц должен вернуться к 1");
  expect(calendar.day == 1u, "через год день должен вернуться к 1");
  expect(calendar.tick_in_day == 0u, "через год tick_in_day должен быть 0");

  if (!ok) {
    std::fprintf(stderr, "core_golden: FAILED\n");
    return kExitFailed;
  }

  std::printf("core_golden: ok workers=%d fixed_rng=%d seed=%llu ticks=%d entities=%d "
              "hash=%016llx events_hash=%016llx events=%llu date=%s\n",
              options.workers, options.fixed_rng ? 1 : 0,
              static_cast<unsigned long long>(options.seed), options.ticks, options.entities,
              static_cast<unsigned long long>(first.hash),
              static_cast<unsigned long long>(first.event_hash),
              static_cast<unsigned long long>(first.events), nd::date_string(calendar).c_str());
  return kExitOk;
}
