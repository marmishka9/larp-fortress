#pragma once

// ---------------------------------------------------------------------------
// tests/spike/e2e/support.hpp — чёрный ящик вокруг CLI `spike` (SPK-E2E-01).
//
// Зона: tests/spike/e2e/** (tester, AGENTS.md §2).
//
// Тест намеренно не включает src/spike/*.hpp: e2e проверяет только внешний
// контракт бинарника (аргументы, stdout, файлы, коды возврата). Константы
// ниже — документированные инварианты спайка и меняются только вместе с ним:
//   * src/spike/spike_core.hpp: kGridSize = 32, kEntityCount = 3,
//     kFloorZ = 10, kSaveMagic = "NDSPK001";
//   * src/spike/spike.cpp: 0 — успех, 1 — save/load/файл кадра, 2 — ошибка
//     аргументов (в том числе --dig вне сетки).
//
// Ничего, что зависит от wall-clock или сети: только запуск процесса с
// фиксированными аргументами в собственном временном каталоге. Мир и кадр
// детерминированы, поэтому повторный прогон даёт те же байты.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#if !defined(_WIN32)
#include <sys/wait.h>
#endif

namespace nd_e2e {

namespace fs = std::filesystem;

// --- инварианты формата спайка --------------------------------------------
inline constexpr int kGridSize = 32;
inline constexpr int kEntityCount = 3;
inline constexpr int kFloorZ = 10;

// Колонка, которую копает смоук-сценарий (--dig 10,10,10). Жители ходят
// только в 2..8, поэтому эта колонка всегда остаётся полом, пока её не копнут.
inline constexpr int kDigX = 10;
inline constexpr int kDigY = 10;

// Кадр: 32 строки по 32 символа + '\n' (см. World::frame).
inline constexpr std::size_t kStride = static_cast<std::size_t>(kGridSize) + 1;
inline constexpr std::size_t kFrameSize = kStride * static_cast<std::size_t>(kGridSize);

inline constexpr std::string_view kSaveMagic = "NDSPK001";

// Координата, занятая твёрдым полом: копать можно на уровне kFloorZ.
inline std::string dig_arg() {
  return std::to_string(kDigX) + ',' + std::to_string(kDigY) + ',' + std::to_string(kFloorZ);
}

// --- путь к бинарнику ------------------------------------------------------
// Приходит аргументом командной строки: CTest передаёт $<TARGET_FILE:spike>.
// Так один и тот же тест работает и в debug-, и в ASan-сборке.
inline std::string& spike_path_storage() {
  static std::string value;
  return value;
}

inline void set_spike_path(std::string path) {
  spike_path_storage() = std::move(path);
}

inline const std::string& spike_path() {
  return spike_path_storage();
}

// --- временный каталог сессии ---------------------------------------------
// Уникальный подкаталог на прогон: параллельные ctest в разных build-каталогах
// (debug, asan) не мешают друг другу, гонок за имена файлов нет (create_directory
// атомарен на уровне файловой системы).
inline fs::path& session_dir_storage() {
  static fs::path value;
  return value;
}

inline std::size_t& file_counter() {
  static std::size_t value = 0;
  return value;
}

inline const fs::path& session_dir() {
  fs::path& dir = session_dir_storage();
  if (dir.empty()) {
    std::error_code ignored;
    const fs::path base = fs::temp_directory_path(ignored) / "neon-spike-e2e";
    fs::create_directories(base, ignored);
    for (int attempt = 0; attempt < 1000; ++attempt) {
      const fs::path candidate = base / ("session-" + std::to_string(attempt));
      if (fs::create_directory(candidate, ignored)) {
        dir = candidate;
        std::atexit([]() {
          std::error_code cleanup_error;
          fs::remove_all(session_dir_storage(), cleanup_error);
        });
        return dir;
      }
    }
    // Каталоги 0..999 заняты (мусор от прерванных прогонов) — работаем в
    // общем: лучше явное сравнение содержимого, чем молчаливый skip.
    dir = base;
  }
  return dir;
}

// --- файлы ----------------------------------------------------------------
inline std::string read_file(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    return {};
  }
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

inline bool write_file(const fs::path& path, std::string_view bytes) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out) {
    return false;
  }
  if (!bytes.empty()) {
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
  }
  return static_cast<bool>(out);
}

// --- запуск процесса -------------------------------------------------------
struct Run {
  int exit_code = -1;
  std::string out; // stdout целиком: кадр или справка
  std::string err; // stderr целиком: диагностика
};

inline int decode_wait_status(int raw) {
#if defined(_WIN32)
  return raw; // на Windows std::system возвращает код процесса как есть
#else
  if (raw == -1) {
    return -1; // сам std::system не смог запустить shell
  }
  if (WIFEXITED(raw)) {
    return WEXITSTATUS(raw);
  }
  if (WIFSIGNALED(raw)) {
    return 128 + WTERMSIG(raw); // падение по сигналу (например, ASan abort)
  }
  return -1;
#endif
}

inline std::string shell_quote(const std::string& text) {
#if defined(_WIN32)
  std::string quoted = "\"";
  quoted += text;
  quoted += '"';
  return quoted;
#else
  std::string quoted = "'";
  for (const char c : text) {
    if (c == '\'') {
      quoted += "'\\''";
    } else {
      quoted += c;
    }
  }
  quoted += '\'';
  return quoted;
#endif
}

// Запускает `spike <args>` с перенаправлением stdout/stderr в файлы сессии.
inline Run run_spike(std::initializer_list<std::string> args) {
  const fs::path dir = session_dir();
  const std::string id = std::to_string(++file_counter());
  const fs::path out_path = dir / ("stdout-" + id + ".txt");
  const fs::path err_path = dir / ("stderr-" + id + ".txt");

  std::string command = shell_quote(spike_path());
  for (const std::string& arg : args) {
    command += ' ';
    command += shell_quote(arg);
  }
  command += " > " + shell_quote(out_path.string()) + " 2> " + shell_quote(err_path.string());

  Run run;
  run.exit_code = decode_wait_status(std::system(command.c_str()));
  run.out = read_file(out_path);
  run.err = read_file(err_path);
  return run;
}

// --- кадр ------------------------------------------------------------------
inline char glyph_at(const std::string& frame, int x, int y) {
  const std::size_t index = static_cast<std::size_t>(y) * kStride + static_cast<std::size_t>(x);
  return index < frame.size() ? frame[index] : '\0';
}

inline std::size_t count_glyph(const std::string& frame, char glyph) {
  std::size_t total = 0;
  for (const char c : frame) {
    if (c == glyph) {
      ++total;
    }
  }
  return total;
}

inline std::vector<std::pair<int, int>> glyph_positions(const std::string& frame, char glyph) {
  std::vector<std::pair<int, int>> positions;
  for (int y = 0; y < kGridSize; ++y) {
    for (int x = 0; x < kGridSize; ++x) {
      if (glyph_at(frame, x, y) == glyph) {
        positions.emplace_back(x, y);
      }
    }
  }
  return positions;
}

// Кадр — ровно 32 строки по 32 символа из алфавита '#', '.', '@'.
inline bool frame_is_valid(const std::string& frame) {
  if (frame.size() != kFrameSize) {
    return false;
  }
  for (std::size_t i = 0; i < frame.size(); ++i) {
    if (i % kStride == static_cast<std::size_t>(kGridSize)) {
      if (frame[i] != '\n') {
        return false;
      }
      continue;
    }
    if (frame[i] != '#' && frame[i] != '.' && frame[i] != '@') {
      return false;
    }
  }
  return true;
}

} // namespace nd_e2e
