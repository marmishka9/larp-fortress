// tests/golden/test_golden_smoke.cpp — скелет golden-сценария (T0.11).
//
// Зона: tests/golden/** (tester, AGENTS.md §2).
//
// Назначение на M0 — проверить сам каркас golden-тестов, а не игру:
//   * флаги `--workers=1 --fixed-rng --seed=N --ticks=N` проводятся до сцены;
//   * ошибки флагов возвращают коды 64 (usage) / 2 (не поддержано на M0);
//   * одинаковый сид даёт побитово одинаковый результат (детерминизм);
//   * другой сид — другой результат;
//   * часы сцены соблюдают инвариант 1200 тиков в дне.
//
// Реальная golden-сцена «1000 жителей / 20k предметов на лентах» появится в
// M1 (docs/PERFORMANCE.md §6); здесь вместо неё — детерминированная
// решётка, которая использует только контрактный Rng и Clock.
//
// Никакого реального времени, сети и потоков: `--workers` на M0 принимает
// только 1, иначе результат перестал бы быть детерминированным.
//
// Коды возврата: 0 — ок, 1 — инвариант нарушен, 2 — флаг пока не поддержан,
// 64 — ошибка аргументов.

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

#include "contracts/core.hpp"

namespace {

constexpr std::uint64_t kDefaultSeed = 0x5EED1234ULL;
constexpr int kDefaultTicks = 240;
constexpr int kMaxTicks = 100000;
constexpr int kMaxWorkers = 1024;

constexpr int kExitOk = 0;
constexpr int kExitFailed = 1;
constexpr int kExitUnsupported = 2;
constexpr int kExitUsage = 64;

constexpr std::uint64_t kTicksPerDay = 1200;
constexpr std::uint32_t kDaysPerMonth = 28;

constexpr int kGridWidth = 32;
constexpr int kGridHeight = 32;
constexpr int kUpdatesPerTick = 8;

struct Options {
  bool fixed_rng = false;
  int workers = 1;
  std::uint64_t seed = kDefaultSeed;
  int ticks = kDefaultTicks;
};

enum class ParseStatus { Ok, Help, UsageError, Unsupported };

const char* usage_text() {
  return "golden_smoke — скелет golden-сценария «Глубины» (M0)\n"
         "\n"
         "Использование:\n"
         "  neon_golden_smoke --workers=1 --fixed-rng [--seed=N] [--ticks=N]\n"
         "\n"
         "Опции:\n"
         "  --workers=N    воркеров симуляции; на M0 поддержан только 1\n"
         "  --fixed-rng    обязателен: фиксированный сид вместо случайного\n"
         "  --seed=N       сид сцены (по умолчанию 0x5EED1234)\n"
         "  --ticks=N      тиков симуляции, 1..100000 (по умолчанию 240)\n"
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
    } else {
      error = "неизвестная опция '" + std::string(arg) + "'";
      return ParseStatus::UsageError;
    }
  }

  if (!options.fixed_rng) {
    error = "M0: golden-сценарий требует --fixed-rng (иначе результат не детерминирован)";
    return ParseStatus::UsageError;
  }
  if (options.workers != 1) {
    error = "M0: поддержан только --workers=1; параллельная golden-сцена появится в M1";
    return ParseStatus::Unsupported;
  }
  return ParseStatus::Ok;
}

struct SceneResult {
  std::uint64_t hash = 0;
  std::uint64_t events = 0;
  nd::Tick tick = 0;
  std::uint32_t tick_in_day = 0;
  std::uint32_t day = 0;
  std::uint32_t month = 0;
  std::uint32_t year = 0;
};

// Детерминированная микро-сцена: Rng двигает ячейки решётки, Clock идёт по
// контрактным 1200 тикам в дне. Никаких аллокаций в тике, никакого времени.
SceneResult run_scene(std::uint64_t seed, int ticks) {
  nd::Rng rng{seed == 0 ? kDefaultSeed : seed};
  nd::Clock clock{};
  std::vector<std::uint8_t> grid(static_cast<std::size_t>(kGridWidth * kGridHeight), 0);

  std::uint64_t hash = 1469598103934665603ULL; // FNV-1a offset basis

  for (int tick_index = 0; tick_index < ticks; ++tick_index) {
    ++clock.tick;
    ++clock.tick_in_day;
    if (clock.tick_in_day == kTicksPerDay) {
      clock.tick_in_day = 0;
      ++clock.day;
      if (clock.day > kDaysPerMonth) {
        clock.day = 1;
        ++clock.month;
        if (clock.month > 12) {
          clock.month = 1;
          ++clock.year;
        }
      }
    }

    for (int update = 0; update < kUpdatesPerTick; ++update) {
      const int x = rng.range(0, kGridWidth - 1);
      const int y = rng.range(0, kGridHeight - 1);
      std::uint8_t& cell = grid[static_cast<std::size_t>(y * kGridWidth + x)];
      cell = static_cast<std::uint8_t>(cell + 1u + (rng.next_u32() & 3u));
    }

    for (const std::uint8_t value : grid) {
      hash ^= static_cast<std::uint64_t>(value);
      hash *= 1099511628211ULL;
    }
  }

  SceneResult result;
  result.hash = hash;
  result.events = static_cast<std::uint64_t>(ticks);
  result.tick = clock.tick;
  result.tick_in_day = clock.tick_in_day;
  result.day = clock.day;
  result.month = clock.month;
  result.year = clock.year;
  return result;
}

// Самопроверка парсера: не зависит от того, с какими аргументами запущен
// процесс, поэтому ctest проверяет и happy path, и отказы.
void check_parser(bool& ok) {
  std::string error;
  Options probe;

  const auto expect_ok = [&](const char* label, int argc, const char* const* argv,
                             ParseStatus expected) {
    probe = Options{};
    error.clear();
    const ParseStatus actual = parse_args(argc, argv, probe, error);
    if (actual != expected) {
      std::fprintf(stderr, "golden: FAIL: парсер '%s' вернул не ожидаемый статус\n", label);
      ok = false;
    }
  };

  {
    const char* args[] = {"golden"};
    expect_ok("без --fixed-rng", 1, args, ParseStatus::UsageError);
  }
  {
    const char* args[] = {"golden", "--fixed-rng", "--workers=2"};
    expect_ok("workers=2", 3, args, ParseStatus::Unsupported);
  }
  {
    const char* args[] = {"golden", "--fixed-rng", "--workers=0"};
    expect_ok("workers=0", 3, args, ParseStatus::UsageError);
  }
  {
    const char* args[] = {"golden", "--fixed-rng", "--seed=abc"};
    expect_ok("seed=abc", 3, args, ParseStatus::UsageError);
  }
  {
    const char* args[] = {"golden", "--fixed-rng", "--ticks=0"};
    expect_ok("ticks=0", 3, args, ParseStatus::UsageError);
  }
  {
    const char* args[] = {"golden", "--fixed-rng", "--nope"};
    expect_ok("неизвестная опция", 3, args, ParseStatus::UsageError);
  }
  {
    const char* args[] = {"golden", "-h"};
    expect_ok("-h", 2, args, ParseStatus::Help);
  }

  // Значения через отдельный аргумент тоже принимаются.
  {
    const char* args[] = {"golden", "--workers=1", "--fixed-rng", "--seed", "77", "--ticks", "5"};
    probe = Options{};
    error.clear();
    const ParseStatus status = parse_args(7, args, probe, error);
    if (status != ParseStatus::Ok || probe.seed != 77 || probe.ticks != 5 || probe.workers != 1 ||
        !probe.fixed_rng) {
      std::fprintf(stderr, "golden: FAIL: парсер не провёл значения --seed/--ticks\n");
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
    std::fprintf(stderr, "golden: %s\n\n%s", error.c_str(), usage_text());
    return kExitUsage;
  }
  if (status == ParseStatus::Unsupported) {
    std::fprintf(stderr, "golden: %s\n", error.c_str());
    return kExitUnsupported;
  }

  bool ok = true;
  const auto expect = [&ok](bool condition, const char* message) {
    if (!condition) {
      std::fprintf(stderr, "golden: FAIL: %s\n", message);
      ok = false;
    }
  };

  check_parser(ok);

  // Детерминизм: один сид — один результат, даже между двумя запусками сцены.
  const SceneResult first = run_scene(options.seed, options.ticks);
  const SceneResult second = run_scene(options.seed, options.ticks);
  expect(first.hash == second.hash, "одинаковый сид дал разный хеш");
  expect(first.tick == second.tick, "одинаковый сид дал разное время");
  expect(first.events == static_cast<std::uint64_t>(options.ticks), "число событий != числу тиков");

  const SceneResult other = run_scene(options.seed ^ 0x9E3779B97F4A7C15ULL, options.ticks);
  expect(first.hash != other.hash, "разные сиды дали одинаковый хеш");

  // Часы: 1200 тиков — ровно один день; day начинается с 1.
  const SceneResult one_day = run_scene(options.seed, 1200);
  expect(one_day.tick == 1200, "1200 тиков не дошли до tick=1200");
  expect(one_day.tick_in_day == 0, "после 1200 тиков tick_in_day должен быть 0");
  expect(one_day.day == 2, "после одного дня day должен стать 2");
  expect(one_day.month == 1, "после одного дня месяц не должен меняться");

  const SceneResult two_days = run_scene(options.seed, 2400);
  expect(two_days.day == 3, "после двух дней day должен стать 3");

  if (!ok) {
    std::fprintf(stderr, "golden: FAILED\n");
    return kExitFailed;
  }

  std::printf("golden_smoke: ok workers=%d fixed_rng=%d seed=%llu ticks=%d hash=%016llx\n",
              options.workers, options.fixed_rng ? 1 : 0,
              static_cast<unsigned long long>(options.seed), options.ticks,
              static_cast<unsigned long long>(first.hash));
  return kExitOk;
}
