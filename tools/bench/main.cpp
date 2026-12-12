// «Глубина» — headless-бенчмарк, каркас (задача T0.10).
//
// Зона: tools/bench/** (perf, AGENTS.md §2).
//
// Что делает:
//   * гоняет сцену заданное число тиков и снимает настенное время каждого;
//   * считает p50/p95/p99 (nearest-rank), min/max/mean/stdev, суммарное время;
//   * снимает RSS (текущий/пиковый) и CPU-время процесса кроссплатформенно;
//   * пишет result.json и ticks.csv в <repo>/bench/results/<timestamp>/;
//   * возвращает 1, если p95 превышает --budget-ms.
//
// Честность измерений:
//   * сцены paths и fluids — заглушки: печатают "not implemented", возвращают
//     код 2 и НЕ пишут никаких метрик (никаких выдуманных чисел);
//   * у реализованных сцен есть checksum() — он читает все данные после
//     прогрева, поэтому компилятор не может выбросить работу тика как мёртвую;
//   * сэмплирование RSS идёт ВНЕ интервала тика, поэтому не искажает p50/p95.
//
// Контракты игры (include/contracts/**) каркасу не нужны: только std.
//
// Коды возврата (см. --help): 0 — ок, 1 — бюджет превышен, 2 — сцена не
// реализована, 3 — ошибка записи результатов, 64 — ошибка аргументов.

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <locale>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <psapi.h>
#include <windows.h>
#else
#include <sys/resource.h>
#endif

#if defined(__APPLE__)
#include <mach/mach.h>
#include <mach/task_info.h>
#endif

#if defined(__linux__)
#include <unistd.h>
#endif

namespace nd {
namespace bench {
namespace {

// --- константы ------------------------------------------------------------

constexpr const char* kToolVersion = "0.1.0";

constexpr int kExitOk = 0;
constexpr int kExitBudgetExceeded = 1;
constexpr int kExitNotImplemented = 2;
constexpr int kExitIo = 3;
constexpr int kExitUsage = 64;

// Частота симуляции из docs/PERFORMANCE.md §2: 20 Гц.
constexpr double kTickSeconds = 1.0 / 20.0;

constexpr long long kMaxTicks = 10'000'000;
constexpr int kMaxWorkers = 1024;

#if defined(NEON_BENCH_DEFAULT_RESULTS_DIR)
constexpr const char* kDefaultResultsDir = NEON_BENCH_DEFAULT_RESULTS_DIR;
#else
constexpr const char* kDefaultResultsDir = "bench/results";
#endif

const char* usage_text() {
  return "bench — headless-бенчмарк «Глубины» (каркас T0.10)\n"
         "\n"
         "Использование:\n"
         "  bench --scene <name> --ticks N [--budget-ms X] [--workers N]\n"
         "        [--warmup N] [--out-dir DIR]\n"
         "\n"
         "Сцены:\n"
         "  smoke      1000 dummy-сущностей, интеграция позиций, только std\n"
         "  ecs_1000   итерация 1000 элементов ECS-подобного массива\n"
         "  paths      заглушка (код 2): 200 запросов/с, burst 1000, admission\n"
         "  fluids     заглушка (код 2): прорыв в 100k тайлов, потолок 60k\n"
         "\n"
         "Опции:\n"
         "  --scene <name>   сцена (обязательно)\n"
         "  --ticks N        число измеряемых тиков, N >= 1 (обязательно)\n"
         "  --budget-ms X    бюджет p95 в мс; при превышении код 1\n"
         "  --workers N      потоков для сцен с параллельным тиком (по умолчанию 1)\n"
         "  --warmup N       прогревочных тиков перед замером (по умолчанию 0)\n"
         "  --out-dir DIR    каталог результатов (по умолчанию bench/results)\n"
         "  -h, --help       эта справка\n"
         "\n"
         "Выход: <out-dir>/<timestamp>/result.json и ticks.csv\n"
         "\n"
         "Коды возврата:\n"
         "  0   успех\n"
         "  1   превышен бюджет p95\n"
         "  2   сцена ещё не реализована\n"
         "  3   ошибка записи результатов\n"
         "  64  ошибка аргументов\n";
}

// --- разбор аргументов ----------------------------------------------------

bool parse_ll(std::string_view text, long long& out) {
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
  out = value;
  return true;
}

bool parse_double(std::string_view text, double& out) {
  if (text.empty()) {
    return false;
  }
  const std::string buffer(text);
  errno = 0;
  char* end = nullptr;
  const double value = std::strtod(buffer.c_str(), &end);
  if (errno != 0 || end == buffer.c_str() || *end != '\0' || !std::isfinite(value)) {
    return false;
  }
  out = value;
  return true;
}

struct Options {
  std::string scene;
  long long ticks = 0;
  std::optional<double> budget_ms;
  int workers = 1;
  long long warmup = 0;
  std::filesystem::path out_root;
};

bool parse_args(int argc, char** argv, Options& options, std::string& error, bool& help) {
  bool ticks_set = false;

  for (int i = 1; i < argc; ++i) {
    const std::string_view arg(argv[i]);
    if (arg == "-h" || arg == "--help") {
      help = true;
      continue;
    }

    std::string_view key = arg;
    std::string inline_text;
    bool has_inline = false;
    if (arg.rfind("--", 0) == 0) {
      const std::size_t eq = arg.find('=');
      if (eq != std::string_view::npos) {
        key = arg.substr(0, eq);
        inline_text = std::string(arg.substr(eq + 1));
        has_inline = true;
      }
    }

    const auto take_value = [&](std::string& out) -> bool {
      if (has_inline) {
        out = inline_text;
        return true;
      }
      if (i + 1 >= argc) {
        error = "опция '" + std::string(key) + "' требует значения";
        return false;
      }
      out = argv[++i];
      return true;
    };

    std::string value;
    if (key == "--scene") {
      if (!take_value(value)) {
        return false;
      }
      options.scene = value;
    } else if (key == "--ticks") {
      if (!take_value(value)) {
        return false;
      }
      long long ticks = 0;
      if (!parse_ll(value, ticks) || ticks < 1 || ticks > kMaxTicks) {
        error = std::string("--ticks: ожидается 1..") + std::to_string(kMaxTicks) + ", получено '" +
                value + "'";
        return false;
      }
      options.ticks = ticks;
      ticks_set = true;
    } else if (key == "--budget-ms") {
      if (!take_value(value)) {
        return false;
      }
      double budget = 0.0;
      if (!parse_double(value, budget) || budget <= 0.0) {
        error = "--budget-ms: ожидается положительное число, получено '" + value + "'";
        return false;
      }
      options.budget_ms = budget;
    } else if (key == "--workers") {
      if (!take_value(value)) {
        return false;
      }
      long long workers = 0;
      if (!parse_ll(value, workers) || workers < 1 || workers > kMaxWorkers) {
        error = std::string("--workers: ожидается 1..") + std::to_string(kMaxWorkers) +
                ", получено '" + value + "'";
        return false;
      }
      options.workers = static_cast<int>(workers);
    } else if (key == "--warmup") {
      if (!take_value(value)) {
        return false;
      }
      long long warmup = 0;
      if (!parse_ll(value, warmup) || warmup < 0 || warmup > kMaxTicks) {
        error =
            "--warmup: ожидается 0.." + std::to_string(kMaxTicks) + ", получено '" + value + "'";
        return false;
      }
      options.warmup = warmup;
    } else if (key == "--out-dir") {
      if (!take_value(value)) {
        return false;
      }
      if (value.empty()) {
        error = "--out-dir: пустой путь";
        return false;
      }
      options.out_root = std::filesystem::path(value);
    } else {
      error = "неизвестная опция '" + std::string(arg) + "'";
      return false;
    }
  }

  if (help) {
    return true;
  }
  if (options.scene.empty()) {
    error = "не указана сцена (--scene)";
    return false;
  }
  if (!ticks_set) {
    error = "не указано число тиков (--ticks)";
    return false;
  }
  if (options.out_root.empty()) {
    options.out_root = std::filesystem::path(kDefaultResultsDir);
  }
  return true;
}

// --- статистика -----------------------------------------------------------

struct Stats {
  double min_ms = 0.0;
  double max_ms = 0.0;
  double mean_ms = 0.0;
  double stdev_ms = 0.0;
  double p50_ms = 0.0;
  double p95_ms = 0.0;
  double p99_ms = 0.0;
  double total_ms = 0.0;
};

// Nearest-rank перцентиль по уже отсортированному массиву.
double percentile_sorted(const std::vector<double>& sorted, double percent) {
  if (sorted.empty()) {
    return 0.0;
  }
  const double rank = std::ceil(percent / 100.0 * static_cast<double>(sorted.size()));
  std::size_t index = rank < 1.0 ? 0 : static_cast<std::size_t>(rank) - 1;
  if (index >= sorted.size()) {
    index = sorted.size() - 1;
  }
  return sorted[index];
}

Stats compute_stats(const std::vector<double>& samples) {
  Stats stats;
  if (samples.empty()) {
    return stats;
  }

  std::vector<double> sorted(samples);
  std::sort(sorted.begin(), sorted.end());

  double sum = 0.0;
  for (double value : sorted) {
    sum += value;
  }

  stats.min_ms = sorted.front();
  stats.max_ms = sorted.back();
  stats.mean_ms = sum / static_cast<double>(sorted.size());
  stats.total_ms = sum;

  double variance = 0.0;
  for (double value : sorted) {
    const double delta = value - stats.mean_ms;
    variance += delta * delta;
  }
  stats.stdev_ms =
      sorted.size() > 1 ? std::sqrt(variance / static_cast<double>(sorted.size() - 1)) : 0.0;

  stats.p50_ms = percentile_sorted(sorted, 50.0);
  stats.p95_ms = percentile_sorted(sorted, 95.0);
  stats.p99_ms = percentile_sorted(sorted, 99.0);
  return stats;
}

// --- память и CPU ---------------------------------------------------------

struct MemorySample {
  std::uint64_t rss_bytes = 0;
  std::uint64_t peak_rss_bytes = 0;
};

#if defined(_WIN32)
std::uint64_t filetime_to_100ns(const FILETIME& time) {
  return (static_cast<std::uint64_t>(time.dwHighDateTime) << 32) |
         static_cast<std::uint64_t>(time.dwLowDateTime);
}
#endif

MemorySample sample_memory() {
  MemorySample sample;

#if defined(_WIN32)
  PROCESS_MEMORY_COUNTERS counters{};
  if (GetProcessMemoryInfo(GetCurrentProcess(), &counters, static_cast<DWORD>(sizeof(counters))) !=
      0) {
    sample.rss_bytes = static_cast<std::uint64_t>(counters.WorkingSetSize);
    sample.peak_rss_bytes = static_cast<std::uint64_t>(counters.PeakWorkingSetSize);
  }
#elif defined(__APPLE__)
  mach_task_basic_info_data_t info{};
  mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
  if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, reinterpret_cast<task_info_t>(&info),
                &count) == KERN_SUCCESS) {
    sample.rss_bytes = static_cast<std::uint64_t>(info.resident_size);
  }
  rusage usage{};
  if (getrusage(RUSAGE_SELF, &usage) == 0 && usage.ru_maxrss > 0) {
    // macOS: ru_maxrss в байтах.
    sample.peak_rss_bytes = static_cast<std::uint64_t>(usage.ru_maxrss);
  }
#elif defined(__linux__)
  std::ifstream statm("/proc/self/statm");
  std::uint64_t total_pages = 0;
  std::uint64_t resident_pages = 0;
  if (statm >> total_pages >> resident_pages) {
    const long page_size = sysconf(_SC_PAGESIZE);
    if (page_size > 0) {
      sample.rss_bytes = resident_pages * static_cast<std::uint64_t>(page_size);
    }
  }
  (void)total_pages;
  rusage usage{};
  if (getrusage(RUSAGE_SELF, &usage) == 0 && usage.ru_maxrss > 0) {
    // Linux: ru_maxrss в килобайтах.
    sample.peak_rss_bytes = static_cast<std::uint64_t>(usage.ru_maxrss) * 1024u;
  }
#endif

  if (sample.peak_rss_bytes < sample.rss_bytes) {
    sample.peak_rss_bytes = sample.rss_bytes;
  }
  return sample;
}

double process_cpu_seconds() {
#if defined(_WIN32)
  FILETIME creation{};
  FILETIME exit_time{};
  FILETIME kernel_time{};
  FILETIME user_time{};
  if (GetProcessTimes(GetCurrentProcess(), &creation, &exit_time, &kernel_time, &user_time) == 0) {
    return 0.0;
  }
  return static_cast<double>(filetime_to_100ns(kernel_time) + filetime_to_100ns(user_time)) / 1.0e7;
#else
  rusage usage{};
  if (getrusage(RUSAGE_SELF, &usage) != 0) {
    return 0.0;
  }
  const double user = static_cast<double>(usage.ru_utime.tv_sec) +
                      static_cast<double>(usage.ru_utime.tv_usec) / 1.0e6;
  const double system = static_cast<double>(usage.ru_stime.tv_sec) +
                        static_cast<double>(usage.ru_stime.tv_usec) / 1.0e6;
  return user + system;
#endif
}

const char* host_os() noexcept {
#if defined(_WIN32)
  return "windows";
#elif defined(__APPLE__)
  return "macos";
#elif defined(__linux__)
  return "linux";
#else
  return "unknown";
#endif
}

// --- каталог результатов --------------------------------------------------

std::string now_timestamp() {
  const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
  std::tm parts{};
#if defined(_WIN32)
  localtime_s(&parts, &now);
#else
  localtime_r(&now, &parts);
#endif
  char buffer[32];
  if (std::strftime(buffer, sizeof(buffer), "%Y%m%dT%H%M%S", &parts) == 0) {
    return "unknown";
  }
  return std::string(buffer);
}

std::optional<std::filesystem::path>
make_run_dir(const std::filesystem::path& root, const std::string& timestamp, std::string& error) {
  for (int attempt = 0; attempt < 1000; ++attempt) {
    std::filesystem::path candidate = root;
    candidate /= (attempt == 0) ? timestamp : (timestamp + "-" + std::to_string(attempt));

    std::error_code ec;
    if (std::filesystem::create_directories(candidate, ec)) {
      return candidate;
    }
    if (ec) {
      error = ec.message();
      return std::nullopt;
    }
    // Каталог уже существует — пробуем следующий суффикс.
  }
  error = "не удалось подобрать уникальное имя каталога";
  return std::nullopt;
}

std::string format_mib(std::uint64_t bytes) {
  std::ostringstream stream;
  stream.imbue(std::locale::classic());
  stream << std::fixed << std::setprecision(1) << (static_cast<double>(bytes) / (1024.0 * 1024.0));
  return stream.str();
}

// --- отчёт ----------------------------------------------------------------

struct TickSample {
  double wall_ms = 0.0;
  std::uint64_t rss_bytes = 0;
};

struct Report {
  std::string scene_name;
  std::string scene_description;
  long long ticks = 0;
  long long warmup = 0;
  int workers = 1;
  int threads_used = 1;
  std::optional<double> budget_ms;
  Stats stats;
  double total_wall_ms = 0.0;
  double cpu_seconds = 0.0;
  std::uint64_t rss_bytes = 0;
  std::uint64_t peak_rss_bytes = 0;
  double checksum = 0.0;
  std::string timestamp;
  std::string json_path;
  std::string csv_path;
  bool budget_exceeded = false;
};

std::string json_quote(std::string_view text) {
  std::string result;
  result.reserve(text.size() + 2);
  result.push_back('"');
  for (char ch : text) {
    const unsigned char byte = static_cast<unsigned char>(ch);
    switch (ch) {
    case '"':
      result += "\\\"";
      break;
    case '\\':
      result += "\\\\";
      break;
    case '\b':
      result += "\\b";
      break;
    case '\f':
      result += "\\f";
      break;
    case '\n':
      result += "\\n";
      break;
    case '\r':
      result += "\\r";
      break;
    case '\t':
      result += "\\t";
      break;
    default:
      if (byte < 0x20) {
        char escape[8];
        std::snprintf(escape, sizeof(escape), "\\u%04x", static_cast<unsigned>(byte));
        result += escape;
      } else {
        result.push_back(ch);
      }
      break;
    }
  }
  result.push_back('"');
  return result;
}

bool write_csv(const std::filesystem::path& file, const std::vector<TickSample>& samples,
               std::string& error) {
  std::ofstream out(file, std::ios::binary | std::ios::trunc);
  if (!out) {
    error = "не удалось открыть " + file.string();
    return false;
  }
  out.imbue(std::locale::classic());
  out << std::setprecision(9);
  // Имена колонок совместимы с scripts/bench-compare.sh: он ищет колонки по
  // подстроке "tick" и "rss", поэтому индекс называется index, а время —
  // tick_ms (иначе "tick" нашёлся бы в индексе).
  out << "index,tick_ms,rss_bytes\n";
  for (std::size_t i = 0; i < samples.size(); ++i) {
    out << i << ',' << samples[i].wall_ms << ',' << samples[i].rss_bytes << '\n';
  }
  out.flush();
  if (!out) {
    error = "ошибка записи " + file.string();
    return false;
  }
  return true;
}

bool write_json(const std::filesystem::path& file, const Report& report, std::string& error) {
  std::ofstream out(file, std::ios::binary | std::ios::trunc);
  if (!out) {
    error = "не удалось открыть " + file.string();
    return false;
  }
  out.imbue(std::locale::classic());
  out << std::setprecision(9);

  out << "{\n";
  out << "  \"schema\": \"neon.bench.result/1\",\n";
  out << "  \"tool\": \"bench\",\n";
  out << "  \"tool_version\": \"" << kToolVersion << "\",\n";
  out << "  \"status\": \"ok\",\n";
  out << "  \"timestamp\": " << json_quote(report.timestamp) << ",\n";
  out << "  \"host_os\": " << json_quote(host_os()) << ",\n";
  out << "  \"scene\": {\n";
  out << "    \"name\": " << json_quote(report.scene_name) << ",\n";
  out << "    \"description\": " << json_quote(report.scene_description) << "\n";
  out << "  },\n";
  out << "  \"config\": {\n";
  out << "    \"ticks\": " << report.ticks << ",\n";
  out << "    \"warmup\": " << report.warmup << ",\n";
  out << "    \"workers\": " << report.workers << ",\n";
  out << "    \"threads_used\": " << report.threads_used << ",\n";
  out << "    \"tick_hz\": " << (1.0 / kTickSeconds) << "\n";
  out << "  },\n";
  out << "  \"metrics\": {\n";
  out << "    \"tick_ms\": {\n";
  out << "      \"p50\": " << report.stats.p50_ms << ",\n";
  out << "      \"p95\": " << report.stats.p95_ms << ",\n";
  out << "      \"p99\": " << report.stats.p99_ms << ",\n";
  out << "      \"min\": " << report.stats.min_ms << ",\n";
  out << "      \"max\": " << report.stats.max_ms << ",\n";
  out << "      \"mean\": " << report.stats.mean_ms << ",\n";
  out << "      \"stdev\": " << report.stats.stdev_ms << ",\n";
  out << "      \"total\": " << report.stats.total_ms << "\n";
  out << "    },\n";
  out << "    \"cpu\": {\n";
  out << "      \"seconds\": " << report.cpu_seconds << ",\n";
  out << "      \"ms_per_tick\": "
      << (report.ticks > 0 ? report.cpu_seconds * 1000.0 / static_cast<double>(report.ticks) : 0.0)
      << ",\n";
  out << "      \"percent_of_one_core\": "
      << (report.total_wall_ms > 0.0 ? report.cpu_seconds * 1000.0 / report.total_wall_ms * 100.0
                                     : 0.0)
      << "\n";
  out << "    },\n";
  out << "    \"memory\": {\n";
  out << "      \"rss_bytes\": " << report.rss_bytes << ",\n";
  out << "      \"peak_rss_bytes\": " << report.peak_rss_bytes << "\n";
  out << "    },\n";
  out << "    \"checksum\": " << report.checksum << "\n";
  out << "  },\n";
  out << "  \"budget\": {\n";
  out << "    \"configured\": " << (report.budget_ms.has_value() ? "true" : "false") << ",\n";
  out << "    \"metric\": \"p95_ms\",\n";
  if (report.budget_ms.has_value()) {
    out << "    \"budget_ms\": " << *report.budget_ms << ",\n";
  } else {
    out << "    \"budget_ms\": null,\n";
  }
  out << "    \"observed_ms\": " << report.stats.p95_ms << ",\n";
  out << "    \"exceeded\": " << (report.budget_exceeded ? "true" : "false") << "\n";
  out << "  },\n";
  out << "  \"outputs\": {\n";
  out << "    \"json\": " << json_quote(report.json_path) << ",\n";
  out << "    \"csv\": " << json_quote(report.csv_path) << "\n";
  out << "  }\n";
  out << "}\n";

  out.flush();
  if (!out) {
    error = "ошибка записи " + file.string();
    return false;
  }
  return true;
}

void print_summary(const Report& report) {
  std::cout.imbue(std::locale::classic());
  std::cout << "scene: " << report.scene_name << " — " << report.scene_description << '\n';
  std::cout << "config: ticks=" << report.ticks << " warmup=" << report.warmup
            << " workers=" << report.workers << " (threads=" << report.threads_used << ")\n";
  std::cout << std::fixed << std::setprecision(4);
  std::cout << "tick ms: p50=" << report.stats.p50_ms << " p95=" << report.stats.p95_ms
            << " p99=" << report.stats.p99_ms << " min=" << report.stats.min_ms
            << " max=" << report.stats.max_ms << " mean=" << report.stats.mean_ms << '\n';
  std::cout << "memory: rss=" << format_mib(report.rss_bytes)
            << " MiB peak=" << format_mib(report.peak_rss_bytes) << " MiB\n";
  std::cout << std::setprecision(6);
  std::cout << "cpu: " << report.cpu_seconds << " s";
  if (report.ticks > 0) {
    std::cout << ", " << (report.cpu_seconds * 1000.0 / static_cast<double>(report.ticks))
              << " ms/tick";
  }
  if (report.total_wall_ms > 0.0) {
    std::cout << ", " << (report.cpu_seconds * 1000.0 / report.total_wall_ms * 100.0)
              << "% of one core";
  }
  std::cout << '\n';
  std::cout << "results: " << report.json_path << '\n';
  std::cout << "         " << report.csv_path << '\n';
  if (report.budget_ms.has_value()) {
    std::cout << std::fixed << std::setprecision(4);
    std::cout << "budget: p95=" << report.stats.p95_ms << " ms vs " << *report.budget_ms << " ms — "
              << (report.budget_exceeded ? "EXCEEDED" : "ok") << '\n';
  }
  std::cout.unsetf(std::ios::floatfield);
}

// --- пул потоков для сцен с параллельным тиком ----------------------------

// Минимальный пул: потоки создаются один раз в конструкторе сцены, дальше на
// каждый tick просто получают задание (без создания/уничтожения потоков,
// иначе мерили бы стоимость thread spawn, а не работу).
class WorkerPool {
public:
  explicit WorkerPool(int workers) : workers_(std::max(1, workers)) {
    threads_.reserve(static_cast<std::size_t>(workers_));
    for (int index = 0; index < workers_; ++index) {
      threads_.emplace_back([this, index] { worker_loop(index); });
    }
  }

  ~WorkerPool() {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      stopping_ = true;
      ++generation_;
    }
    wake_.notify_all();
    for (std::thread& thread : threads_) {
      if (thread.joinable()) {
        thread.join();
      }
    }
  }

  WorkerPool(const WorkerPool&) = delete;
  WorkerPool& operator=(const WorkerPool&) = delete;

  void run(const std::function<void(int)>& job) {
    if (threads_.empty()) {
      job(0);
      return;
    }
    std::unique_lock<std::mutex> lock(mutex_);
    job_ = job;
    pending_ = static_cast<int>(threads_.size());
    ++generation_;
    wake_.notify_all();
    done_.wait(lock, [this] { return pending_ == 0; });
  }

private:
  void worker_loop(int index) {
    std::uint64_t seen = 0;
    for (;;) {
      std::function<void(int)> job;
      {
        std::unique_lock<std::mutex> lock(mutex_);
        wake_.wait(lock, [this, seen] { return stopping_ || generation_ != seen; });
        if (stopping_) {
          return;
        }
        seen = generation_;
        job = job_;
      }

      job(index);

      {
        std::lock_guard<std::mutex> lock(mutex_);
        --pending_;
        if (pending_ == 0) {
          done_.notify_all();
        }
      }
    }
  }

  int workers_;
  std::vector<std::thread> threads_;
  std::mutex mutex_;
  std::condition_variable wake_;
  std::condition_variable done_;
  std::function<void(int)> job_;
  std::uint64_t generation_ = 0;
  int pending_ = 0;
  bool stopping_ = false;
};

std::size_t chunk_len(std::size_t total, int parts, int index) noexcept {
  const std::size_t count = static_cast<std::size_t>(parts);
  const std::size_t part = static_cast<std::size_t>(index);
  const std::size_t base = total / count;
  const std::size_t remainder = total % count;
  return base + (part < remainder ? 1u : 0u);
}

std::size_t chunk_begin(std::size_t total, int parts, int index) noexcept {
  const std::size_t count = static_cast<std::size_t>(parts);
  const std::size_t part = static_cast<std::size_t>(index);
  const std::size_t base = total / count;
  const std::size_t remainder = total % count;
  return part * base + std::min(part, remainder);
}

// --- сцены ----------------------------------------------------------------

class Scene {
public:
  virtual ~Scene() = default;

  virtual const char* name() const noexcept = 0;
  virtual std::string description() const = 0;
  virtual void tick(double dt_seconds) = 0;
  // Читает все данные сцены: не даёт компилятору выбросить работу тика.
  virtual double checksum() const noexcept = 0;
  virtual int threads_used() const noexcept {
    return 1;
  }
};

// smoke: минимальный каркас — 1000 dummy-сущностей и интеграция позиций.
// Никаких систем, контрактов и аллокаций в тике; проверяет сам бенч-каркас.
class SmokeScene final : public Scene {
public:
  explicit SmokeScene(int workers) : workers_(std::max(1, workers)) {
    entities_.resize(kEntityCount);
    std::uint32_t seed = 0x9E3779B9u;
    for (std::size_t i = 0; i < kEntityCount; ++i) {
      seed = seed * 1664525u + 1013904223u;
      Dummy& entity = entities_[i];
      entity.id = static_cast<std::uint32_t>(i);
      entity.vx = static_cast<float>(seed & 0xFFu) * 0.001f;
      entity.vy = static_cast<float>((seed >> 8) & 0xFFu) * 0.001f;
      entity.x = static_cast<float>(i % 64u) * 1.5f;
      entity.y = static_cast<float>(i / 64u) * 1.5f;
    }
    if (workers_ > 1) {
      pool_ = std::make_unique<WorkerPool>(workers_);
    }
  }

  const char* name() const noexcept override {
    return "smoke";
  }

  std::string description() const override {
    return "1000 dummy-сущностей, интеграция позиций (dt=0.05 с), только std";
  }

  int threads_used() const noexcept override {
    return pool_ ? workers_ : 1;
  }

  void tick(double dt_seconds) override {
    const float dt = static_cast<float>(dt_seconds);
    if (pool_) {
      pool_->run([this, dt](int worker) {
        const std::size_t begin = chunk_begin(entities_.size(), workers_, worker);
        const std::size_t length = chunk_len(entities_.size(), workers_, worker);
        integrate(begin, begin + length, dt);
      });
    } else {
      integrate(0, entities_.size(), dt);
    }
  }

  double checksum() const noexcept override {
    double sum = 0.0;
    for (const Dummy& entity : entities_) {
      sum += static_cast<double>(entity.x) + static_cast<double>(entity.y);
    }
    return sum;
  }

private:
  struct Dummy {
    float x = 0.0f;
    float y = 0.0f;
    float vx = 0.0f;
    float vy = 0.0f;
    std::uint32_t id = 0;
  };

  static constexpr std::size_t kEntityCount = 1000;

  void integrate(std::size_t begin, std::size_t end, float dt) noexcept {
    for (std::size_t i = begin; i < end; ++i) {
      Dummy& entity = entities_[i];
      entity.x += entity.vx * dt;
      entity.y += entity.vy * dt;
    }
  }

  int workers_;
  std::vector<Dummy> entities_;
  std::unique_ptr<WorkerPool> pool_;
};

// ecs_1000: итерация 1000 элементов ECS-подобного массива. Намеренно
// однопоточная: измеряется стоимость самого обхода, без накладных расходов
// пула. --workers для неё фиксируется как 1 (threads_used).
class Ecs1000Scene final : public Scene {
public:
  Ecs1000Scene() {
    elements_.resize(kElementCount);
    std::uint32_t seed = 0x1234567u;
    for (std::size_t i = 0; i < kElementCount; ++i) {
      seed = seed * 1664525u + 1013904223u;
      Element& element = elements_[i];
      element.id = static_cast<std::uint32_t>(i);
      element.value = static_cast<float>(seed & 0xFFFFu) * 0.01f;
      element.rate = static_cast<float>((seed >> 16) & 0xFFu) * 0.0005f;
      element.flags = (seed >> 24) & 0x3u;
    }
  }

  const char* name() const noexcept override {
    return "ecs_1000";
  }

  std::string description() const override {
    return "итерация 1000 элементов ECS-подобного массива (update + ветвление по флагу)";
  }

  void tick(double dt_seconds) override {
    const float dt = static_cast<float>(dt_seconds);
    for (Element& element : elements_) {
      element.value += element.rate * dt;
      if (element.value >= kValueWrap) {
        element.value -= kValueWrap;
      }
      if ((element.flags & 0x1u) != 0u) {
        element.value *= 0.9995f;
      }
    }
  }

  double checksum() const noexcept override {
    double sum = 0.0;
    for (const Element& element : elements_) {
      sum += static_cast<double>(element.value);
    }
    return sum;
  }

private:
  struct Element {
    float value = 0.0f;
    float rate = 0.0f;
    std::uint32_t flags = 0;
    std::uint32_t id = 0;
  };

  static constexpr std::size_t kElementCount = 1000;
  static constexpr float kValueWrap = 1000.0f;

  std::vector<Element> elements_;
};

// --- реестр сцен ----------------------------------------------------------

struct SceneEntry {
  std::string_view name;
  bool implemented;
  const char* description;
  std::unique_ptr<Scene> (*make)(int workers);
};

const SceneEntry kScenes[] = {
    {"smoke", true, "1000 dummy-сущностей, интеграция позиций (dt=0.05 с)",
     +[](int workers) -> std::unique_ptr<Scene> { return std::make_unique<SmokeScene>(workers); }},
    {"ecs_1000", true, "итерация 1000 элементов ECS-подобного массива",
     +[](int) -> std::unique_ptr<Scene> { return std::make_unique<Ecs1000Scene>(); }},
    {"paths", false,
     "200 запросов/с устойчиво, burst 1000 с admission control, p99 "
     "(docs/PERFORMANCE.md §6)",
     nullptr},
    {"fluids", false,
     "прорыв в затопленный объём 100k тайлов, активное множество ≤ 60k, p99 "
     "(docs/PERFORMANCE.md §6)",
     nullptr},
};

const SceneEntry* find_scene(std::string_view name) {
  for (const SceneEntry& entry : kScenes) {
    if (entry.name == name) {
      return &entry;
    }
  }
  return nullptr;
}

// --- запуск ---------------------------------------------------------------

int run_bench(const Options& options) {
  const SceneEntry* entry = find_scene(options.scene);
  if (entry == nullptr) {
    std::cerr << "bench: неизвестная сцена '" << options.scene << "'\n\n" << usage_text();
    return kExitUsage;
  }
  if (!entry->implemented || entry->make == nullptr) {
    std::cerr << "bench: scene '" << entry->name << "' not implemented (каркас T0.10)\n"
              << "       планируется: " << entry->description << '\n';
    return kExitNotImplemented;
  }

  std::unique_ptr<Scene> scene = entry->make(options.workers);
  if (!scene) {
    std::cerr << "bench: не удалось создать сцену '" << entry->name << "'\n";
    return kExitIo;
  }

  const std::string timestamp = now_timestamp();
  std::string dir_error;
  const std::optional<std::filesystem::path> run_dir =
      make_run_dir(options.out_root, timestamp, dir_error);
  if (!run_dir.has_value()) {
    std::cerr << "bench: не удалось создать каталог результатов '" << options.out_root.string()
              << "': " << dir_error << '\n';
    return kExitIo;
  }
  const std::filesystem::path json_path = *run_dir / "result.json";
  const std::filesystem::path csv_path = *run_dir / "ticks.csv";

  for (long long i = 0; i < options.warmup; ++i) {
    scene->tick(kTickSeconds);
  }

  std::vector<TickSample> samples;
  std::vector<double> wall_ms;
  samples.reserve(static_cast<std::size_t>(options.ticks));
  wall_ms.reserve(static_cast<std::size_t>(options.ticks));

  using Clock = std::chrono::steady_clock;

  const double cpu_before = process_cpu_seconds();
  const Clock::time_point wall_start = Clock::now();
  for (long long tick = 0; tick < options.ticks; ++tick) {
    const Clock::time_point tick_start = Clock::now();
    scene->tick(kTickSeconds);
    const Clock::time_point tick_end = Clock::now();

    const double elapsed_ms =
        std::chrono::duration<double, std::milli>(tick_end - tick_start).count();
    wall_ms.push_back(elapsed_ms);
    // Сэмпл памяти — после остановки таймера, чтобы не испортить p50/p95.
    samples.push_back(TickSample{elapsed_ms, sample_memory().rss_bytes});
  }
  const Clock::time_point wall_end = Clock::now();
  const double cpu_after = process_cpu_seconds();
  const double total_wall_ms =
      std::chrono::duration<double, std::milli>(wall_end - wall_start).count();

  const MemorySample memory = sample_memory();

  Report report;
  report.scene_name = std::string(entry->name);
  report.scene_description = scene->description();
  report.ticks = options.ticks;
  report.warmup = options.warmup;
  report.workers = options.workers;
  report.threads_used = scene->threads_used();
  report.budget_ms = options.budget_ms;
  report.stats = compute_stats(wall_ms);
  report.total_wall_ms = total_wall_ms;
  report.cpu_seconds = cpu_after > cpu_before ? cpu_after - cpu_before : 0.0;
  report.rss_bytes = memory.rss_bytes;
  report.peak_rss_bytes = memory.peak_rss_bytes;
  report.checksum = scene->checksum();
  report.timestamp = timestamp;
  report.json_path = json_path.string();
  report.csv_path = csv_path.string();
  report.budget_exceeded =
      options.budget_ms.has_value() && report.stats.p95_ms > *options.budget_ms;

  std::string write_error;
  if (!write_csv(csv_path, samples, write_error) || !write_json(json_path, report, write_error)) {
    std::cerr << "bench: " << write_error << '\n';
    return kExitIo;
  }

  print_summary(report);
  return report.budget_exceeded ? kExitBudgetExceeded : kExitOk;
}

} // namespace
} // namespace bench
} // namespace nd

int main(int argc, char** argv) {
  nd::bench::Options options;
  std::string error;
  bool help = false;

  if (!nd::bench::parse_args(argc, argv, options, error, help)) {
    std::cerr << "bench: " << error << "\n\n" << nd::bench::usage_text();
    return nd::bench::kExitUsage;
  }
  if (help) {
    std::cout << nd::bench::usage_text();
    return nd::bench::kExitOk;
  }
  return nd::bench::run_bench(options);
}
