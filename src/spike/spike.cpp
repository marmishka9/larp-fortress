#include <charconv>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

#include "spike_core.hpp"

namespace {

struct Vec3Input {
  int x = 0;
  int y = 0;
  int z = 0;
};

struct Options {
  bool headless = false;
  bool help = false;
  nd::Tick ticks = 0;
  std::uint64_t seed = 1234;
  std::vector<Vec3Input> digs;
  std::string frame_path;
  std::string save_path;
  std::string load_path;
};

bool parse_int(std::string_view text, int& out) {
  if (text.empty()) {
    return false;
  }
  const char* first = text.data();
  const char* last = text.data() + text.size();
  const std::from_chars_result result = std::from_chars(first, last, out);
  return result.ec == std::errc{} && result.ptr == last;
}

bool parse_u64(std::string_view text, std::uint64_t& out) {
  if (text.empty()) {
    return false;
  }
  const char* first = text.data();
  const char* last = text.data() + text.size();
  const std::from_chars_result result = std::from_chars(first, last, out);
  return result.ec == std::errc{} && result.ptr == last;
}

bool parse_vec3(std::string_view text, Vec3Input& out) {
  const std::size_t first = text.find(',');
  if (first == std::string_view::npos) {
    return false;
  }
  const std::size_t second = text.find(',', first + 1);
  if (second == std::string_view::npos || text.find(',', second + 1) != std::string_view::npos) {
    return false;
  }
  return parse_int(text.substr(0, first), out.x) &&
         parse_int(text.substr(first + 1, second - first - 1), out.y) &&
         parse_int(text.substr(second + 1), out.z);
}

void print_usage(std::ostream& out) {
  out << "spike — тонкий сквозной срез «Глубины» (M1.5)\n"
         "\n"
         "Сетка 32x32x32, 3 жителя, копание, ASCII-кадр, бинарный save/load.\n"
         "\n"
         "Использование:\n"
         "  spike [--headless] [--ticks N] [--seed S]\n"
         "        [--dig X,Y,Z]... [--frame PATH] [--save PATH] [--load PATH]\n"
         "\n"
         "  --headless     не ждать реального времени (сон отключён всегда)\n"
         "  --ticks N      прогнать N тиков по 20 Гц (по умолчанию 0)\n"
         "  --seed S       64-битный seed генерации и RNG (по умолчанию 1234)\n"
         "  --dig X,Y,Z    выкопать тайл (можно повторять)\n"
         "  --frame PATH   записать ASCII-кадр 32x32 в файл (иначе stdout)\n"
         "  --save PATH    сохранить мир в бинарный файл\n"
         "  --load PATH    загрузить мир из файла (seed берётся из файла)\n"
         "  -h, --help     эта справка\n"
         "\n"
         "Формат save: magic \"NDSPK001\", endian-tag, версия, размер сетки,\n"
         "тайлы (type, material), 3 сущности (позиция, нужды, настроение),\n"
         "часы и состояние RNG.\n";
}

int usage_error(const std::string& message) {
  std::cerr << "spike: " << message << '\n';
  print_usage(std::cerr);
  return 2;
}

} // namespace

int main(int argc, char** argv) {
  Options options;

  for (int i = 1; i < argc; ++i) {
    const std::string_view arg = argv[i];

    if (arg == "--help" || arg == "-h") {
      options.help = true;
    } else if (arg == "--headless") {
      options.headless = true;
    } else if (arg == "--ticks") {
      if (i + 1 >= argc) {
        return usage_error("--ticks требует значение");
      }
      std::uint64_t value = 0;
      if (!parse_u64(argv[++i], value)) {
        return usage_error("--ticks: ожидается неотрицательное целое");
      }
      options.ticks = static_cast<nd::Tick>(value);
    } else if (arg == "--seed") {
      if (i + 1 >= argc) {
        return usage_error("--seed требует значение");
      }
      if (!parse_u64(argv[++i], options.seed)) {
        return usage_error("--seed: ожидается 64-битное целое без знака");
      }
    } else if (arg == "--dig") {
      if (i + 1 >= argc) {
        return usage_error("--dig требует координаты X,Y,Z");
      }
      Vec3Input tile;
      if (!parse_vec3(argv[++i], tile)) {
        return usage_error("--dig: ожидается X,Y,Z");
      }
      options.digs.push_back(tile);
    } else if (arg == "--frame") {
      if (i + 1 >= argc) {
        return usage_error("--frame требует путь");
      }
      options.frame_path = argv[++i];
    } else if (arg == "--save") {
      if (i + 1 >= argc) {
        return usage_error("--save требует путь");
      }
      options.save_path = argv[++i];
    } else if (arg == "--load") {
      if (i + 1 >= argc) {
        return usage_error("--load требует путь");
      }
      options.load_path = argv[++i];
    } else {
      return usage_error(std::string("неизвестный аргумент: ") + std::string(arg));
    }
  }

  if (options.help) {
    print_usage(std::cout);
    return 0;
  }

  nd::spike::World world{options.seed};

  if (!options.load_path.empty() && !world.load(options.load_path)) {
    std::cerr << "spike: не удалось загрузить '" << options.load_path << "'\n";
    return 1;
  }

  for (const Vec3Input& dig : options.digs) {
    if (dig.x < 0 || dig.x >= nd::spike::kGridSize || dig.y < 0 || dig.y >= nd::spike::kGridSize ||
        dig.z < 0 || dig.z >= nd::spike::kGridSize) {
      std::cerr << "spike: --dig " << dig.x << ',' << dig.y << ',' << dig.z
                << " вне сетки 32x32x32\n";
      return 2;
    }
    world.dig(nd::Vec3i{static_cast<std::int16_t>(dig.x), static_cast<std::int16_t>(dig.y),
                        static_cast<std::int16_t>(dig.z)});
  }

  world.step(options.ticks);

  if (!options.save_path.empty() && !world.save(options.save_path)) {
    std::cerr << "spike: не удалось сохранить '" << options.save_path << "'\n";
    return 1;
  }

  if (!options.frame_path.empty()) {
    std::ofstream out(options.frame_path, std::ios::trunc);
    if (!out) {
      std::cerr << "spike: не удалось открыть кадр '" << options.frame_path << "'\n";
      return 1;
    }
    out << world.frame();
    if (!out) {
      std::cerr << "spike: ошибка записи кадра '" << options.frame_path << "'\n";
      return 1;
    }
  } else {
    std::cout << world.frame();
  }

  return 0;
}
