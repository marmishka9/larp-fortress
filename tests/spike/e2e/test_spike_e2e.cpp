// tests/spike/e2e/test_spike_e2e.cpp — e2e-проверка спайка (SPK-E2E-01).
//
// Зона: tests/spike/e2e/** (tester, AGENTS.md §2).
//
// Сценарии (чёрный ящик: только CLI, файлы и коды возврата):
//   1. --help / -h → 0 и справка;
//   2. кадр по умолчанию: 32x32, алфавит '#', '.', '@', 3 жителя, пол в (10,10);
//   3. --dig 10,10,10 превращает '#' в '.' и не трогает соседнюю колонку;
//   4. 100 тиков: видимых '@' от 1 до 3 (жители могут сойтись в колонке), все
//      внутри [2..8]^2, (10,10) остаётся полом, кадр детерминирован;
//   5. --save + --load дают идентичный кадр;
//   6. продолжение после --load совпадает с прямым прогоном побайтово;
//   7. ошибки аргументов → 2 (в том числе --dig вне сетки);
//   8. битый/отсутствующий save → 1;
//   9. --frame PATH пишет ровно тот кадр, что печатается в stdout;
//  10. seed делает мир детерминированным.
//
// Сеть и реальное время не используются: спайк headless, а мир и save
// детерминированы, поэтому тест не flaky.

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "support.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

namespace fs = std::filesystem;
namespace e2e = nd_e2e;

// Жители детерминированно ходят только внутри квадрата 2..8
// (src/spike/spike_core.hpp: kRoamMin..kRoamMax).
constexpr int kRoamMin = 2;
constexpr int kRoamMax = 8;

// 32x32 колонок, из них три заняты жителями уже на старте.
constexpr std::size_t kColumns = static_cast<std::size_t>(e2e::kGridSize * e2e::kGridSize);
constexpr std::size_t kFloorCells = kColumns - static_cast<std::size_t>(e2e::kEntityCount);

fs::path game_file(std::string_view name) {
  return e2e::session_dir() / std::string(name);
}

} // namespace

TEST_CASE("spike_e2e: --help печатает справку и завершается 0", "[spike_e2e]") {
  const e2e::Run help = e2e::run_spike({"--help"});
  REQUIRE(help.exit_code == 0);
  REQUIRE(help.out.find("Использование") != std::string::npos);
  REQUIRE(help.out.find("--dig") != std::string::npos);
  // Справка — не кадр: 1056 байт в stdout её форматом не являются.
  REQUIRE(help.out.size() != e2e::kFrameSize);

  const e2e::Run short_help = e2e::run_spike({"-h"});
  REQUIRE(short_help.exit_code == 0);
  REQUIRE(short_help.out == help.out);
}

TEST_CASE("spike_e2e: кадр по умолчанию — 32x32, пол и три жителя", "[spike_e2e]") {
  const e2e::Run run = e2e::run_spike({});
  REQUIRE(run.exit_code == 0);
  REQUIRE(e2e::frame_is_valid(run.out));

  // Три жителя стоят в колонках (3,3), (5,5), (7,7): три '@' и 1021 '#'.
  REQUIRE(e2e::count_glyph(run.out, '@') == static_cast<std::size_t>(e2e::kEntityCount));
  REQUIRE(e2e::count_glyph(run.out, '#') == kFloorCells);
  REQUIRE(e2e::count_glyph(run.out, '.') == 0u);

  // До копания колонка (10,10) — твёрдый пол.
  REQUIRE(e2e::glyph_at(run.out, e2e::kDigX, e2e::kDigY) == '#');
  REQUIRE(e2e::glyph_at(run.out, 0, 0) == '#');
}

TEST_CASE("spike_e2e: --dig 10,10,10 превращает '#' в '.'", "[spike_e2e]") {
  const e2e::Run before = e2e::run_spike({});
  REQUIRE(before.exit_code == 0);

  const e2e::Run after = e2e::run_spike({"--dig", e2e::dig_arg()});
  REQUIRE(after.exit_code == 0);
  REQUIRE(e2e::frame_is_valid(after.out));

  // Выкопанная колонка пуста, соседние — нет.
  REQUIRE(e2e::glyph_at(after.out, e2e::kDigX, e2e::kDigY) == '.');
  REQUIRE(e2e::glyph_at(after.out, e2e::kDigX + 1, e2e::kDigY) == '#');
  REQUIRE(e2e::glyph_at(after.out, e2e::kDigX, e2e::kDigY + 1) == '#');

  // Изменился ровно один тайл: '#' минус один, '.' плюс один.
  REQUIRE(e2e::count_glyph(after.out, '#') + 1 == e2e::count_glyph(before.out, '#'));
  REQUIRE(e2e::count_glyph(after.out, '.') == e2e::count_glyph(before.out, '.') + 1);
  REQUIRE(e2e::count_glyph(after.out, '@') == static_cast<std::size_t>(e2e::kEntityCount));
}

TEST_CASE("spike_e2e: 100 тиков — жители в 2..8, кадр детерминирован", "[spike_e2e]") {
  const e2e::Run first = e2e::run_spike({"--headless", "--ticks", "100"});
  REQUIRE(first.exit_code == 0);
  REQUIRE(e2e::frame_is_valid(first.out));

  // Жители ходят независимо и могут сойтись в одной колонке, поэтому видимых
  // '@' от 1 до 3, а не ровно 3 (на seed 1234 после 100 тиков их 2).
  const std::size_t visible = e2e::count_glyph(first.out, '@');
  REQUIRE(visible >= 1u);
  REQUIRE(visible <= static_cast<std::size_t>(e2e::kEntityCount));

  const std::vector<std::pair<int, int>> positions = e2e::glyph_positions(first.out, '@');
  REQUIRE(positions.size() == visible);
  for (const std::pair<int, int>& position : positions) {
    REQUIRE(position.first >= kRoamMin);
    REQUIRE(position.first <= kRoamMax);
    REQUIRE(position.second >= kRoamMin);
    REQUIRE(position.second <= kRoamMax);
  }

  // Квадрат 2..8 не пересекается с колонкой копания: там по-прежнему пол.
  REQUIRE(e2e::glyph_at(first.out, e2e::kDigX, e2e::kDigY) == '#');

  // Тот же seed и то же число тиков дают побайтово тот же кадр.
  const e2e::Run second = e2e::run_spike({"--headless", "--ticks", "100"});
  REQUIRE(second.exit_code == 0);
  REQUIRE(second.out == first.out);

  // Гейт M1.5: точная команда из tasks/M1_5_spike.yaml проходит.
  const e2e::Run gate = e2e::run_spike({"--headless", "--ticks", "100", "--dig", e2e::dig_arg()});
  REQUIRE(gate.exit_code == 0);
  REQUIRE(e2e::glyph_at(gate.out, e2e::kDigX, e2e::kDigY) == '.');
}

TEST_CASE("spike_e2e: --save + --load дают идентичный кадр", "[spike_e2e]") {
  const fs::path save_path = game_file("frame_roundtrip.bin");
  const std::string save_arg = save_path.string();

  const e2e::Run saved =
      e2e::run_spike({"--dig", e2e::dig_arg(), "--ticks", "40", "--save", save_arg});
  REQUIRE(saved.exit_code == 0);
  REQUIRE(fs::exists(save_path));
  REQUIRE(e2e::frame_is_valid(saved.out));

  const std::string bytes = e2e::read_file(save_path);
  REQUIRE(bytes.size() > e2e::kSaveMagic.size());
  REQUIRE(bytes.substr(0, e2e::kSaveMagic.size()) == e2e::kSaveMagic);

  const e2e::Run loaded = e2e::run_spike({"--load", save_arg});
  REQUIRE(loaded.exit_code == 0);
  REQUIRE(loaded.out == saved.out);
  REQUIRE(e2e::frame_is_valid(loaded.out));

  // Копание пережило save/load.
  REQUIRE(e2e::glyph_at(loaded.out, e2e::kDigX, e2e::kDigY) == '.');

  // Повторный load того же файла даёт тот же кадр.
  const e2e::Run loaded_again = e2e::run_spike({"--load", save_arg});
  REQUIRE(loaded_again.exit_code == 0);
  REQUIRE(loaded_again.out == loaded.out);
}

TEST_CASE("spike_e2e: продолжение после --load совпадает с прямым прогоном", "[spike_e2e]") {
  const fs::path full_path = game_file("straight_100.bin");
  const fs::path mid_path = game_file("mid_40.bin");
  const fs::path resumed_path = game_file("resumed_60.bin");
  const std::string mid_arg = mid_path.string();

  const e2e::Run full =
      e2e::run_spike({"--headless", "--ticks", "100", "--save", full_path.string()});
  REQUIRE(full.exit_code == 0);
  REQUIRE(e2e::frame_is_valid(full.out));

  const e2e::Run mid = e2e::run_spike({"--headless", "--ticks", "40", "--save", mid_arg});
  REQUIRE(mid.exit_code == 0);

  const e2e::Run resumed =
      e2e::run_spike({"--load", mid_arg, "--ticks", "60", "--save", resumed_path.string()});
  REQUIRE(resumed.exit_code == 0);
  REQUIRE(e2e::frame_is_valid(resumed.out));

  // 40 тиков + save + загрузка + 60 тиков == 100 тиков подряд.
  REQUIRE(resumed.out == full.out);
  REQUIRE(e2e::read_file(resumed_path) == e2e::read_file(full_path));
}

TEST_CASE("spike_e2e: ошибки аргументов дают код 2", "[spike_e2e]") {
  const e2e::Run unknown = e2e::run_spike({"--bogus"});
  REQUIRE(unknown.exit_code == 2);
  REQUIRE(unknown.err.find("неизвестный аргумент") != std::string::npos);
  REQUIRE(unknown.out.empty());

  REQUIRE(e2e::run_spike({"--ticks", "много"}).exit_code == 2);
  REQUIRE(e2e::run_spike({"--dig"}).exit_code == 2);
  REQUIRE(e2e::run_spike({"--dig", "10,10"}).exit_code == 2);
  REQUIRE(e2e::run_spike({"--dig", "10,10,10,10"}).exit_code == 2);

  // Координата вне сетки — тоже ошибка аргументов, а не тихий no-op.
  REQUIRE(e2e::run_spike({"--dig", "32,0,10"}).exit_code == 2);
  REQUIRE(e2e::run_spike({"--dig", "-1,0,10"}).exit_code == 2);
  REQUIRE(e2e::run_spike({"--dig", "0,0,32"}).exit_code == 2);
}

TEST_CASE("spike_e2e: битые сохранения дают код 1", "[spike_e2e]") {
  // Не наш формат.
  const fs::path garbage_path = game_file("garbage.bin");
  REQUIRE(e2e::write_file(garbage_path, "not a save file"));
  const e2e::Run garbage = e2e::run_spike({"--load", garbage_path.string()});
  REQUIRE(garbage.exit_code == 1);
  REQUIRE(garbage.err.find("не удалось загрузить") != std::string::npos);
  REQUIRE(garbage.out.empty());

  // Пустой файл.
  const fs::path empty_path = game_file("empty.bin");
  REQUIRE(e2e::write_file(empty_path, ""));
  REQUIRE(fs::exists(empty_path));
  REQUIRE(e2e::run_spike({"--load", empty_path.string()}).exit_code == 1);

  // Валидный save как основа для порчи.
  const fs::path valid_path = game_file("valid.bin");
  const std::string valid_arg = valid_path.string();
  REQUIRE(e2e::run_spike({"--ticks", "5", "--save", valid_arg}).exit_code == 0);
  const std::string valid = e2e::read_file(valid_path);
  REQUIRE(valid.size() > 128u);

  // Обрезанный файл: магия на месте, данных не хватает.
  const fs::path truncated_path = game_file("truncated.bin");
  REQUIRE(e2e::write_file(truncated_path, std::string_view(valid).substr(0, 64)));
  REQUIRE(e2e::run_spike({"--load", truncated_path.string()}).exit_code == 1);

  // Испорченная магия: байты целы, формат — нет.
  std::string corrupted = valid;
  corrupted[0] = 'X';
  const fs::path corrupted_path = game_file("corrupted.bin");
  REQUIRE(e2e::write_file(corrupted_path, corrupted));
  REQUIRE(e2e::run_spike({"--load", corrupted_path.string()}).exit_code == 1);

  // Отсутствующий файл.
  REQUIRE(e2e::run_spike({"--load", game_file("missing.bin").string()}).exit_code == 1);
}

TEST_CASE("spike_e2e: --frame пишет тот же кадр, что stdout", "[spike_e2e]") {
  const fs::path frame_path = game_file("frame.txt");
  const std::string frame_arg = frame_path.string();

  const e2e::Run with_file = e2e::run_spike({"--dig", e2e::dig_arg(), "--frame", frame_arg});
  REQUIRE(with_file.exit_code == 0);
  REQUIRE(with_file.out.empty());
  REQUIRE(fs::exists(frame_path));

  const std::string file_frame = e2e::read_file(frame_path);
  REQUIRE(file_frame.size() == e2e::kFrameSize);
  REQUIRE(e2e::frame_is_valid(file_frame));

  const e2e::Run to_stdout = e2e::run_spike({"--dig", e2e::dig_arg()});
  REQUIRE(to_stdout.exit_code == 0);
  REQUIRE(file_frame == to_stdout.out);
}

TEST_CASE("spike_e2e: seed детерминирует мир", "[spike_e2e]") {
  const fs::path first_path = game_file("seed_1234_a.bin");
  const fs::path second_path = game_file("seed_1234_b.bin");
  const fs::path other_path = game_file("seed_5678.bin");

  REQUIRE(e2e::run_spike({"--seed", "1234", "--save", first_path.string()}).exit_code == 0);
  REQUIRE(e2e::run_spike({"--seed", "1234", "--save", second_path.string()}).exit_code == 0);
  REQUIRE(e2e::run_spike({"--seed", "5678", "--save", other_path.string()}).exit_code == 0);

  // Один seed — один и тот же мир побайтово.
  REQUIRE(e2e::read_file(first_path) == e2e::read_file(second_path));
  // Другой seed — другой мир (материал пола зависит от seed уже на старте).
  REQUIRE(e2e::read_file(first_path) != e2e::read_file(other_path));
}
