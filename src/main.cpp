// «Глубина» — GDExtension-мост первого играбельного ASCII-экрана (M8-UI-01).
//
// Зона файла: integrator (AGENTS.md §2). Здесь живёт точка сборки расширения:
// демо-мир 32^3 (World + SiteGenerator), часы 20 Гц, три жителя и мост для
// GDScript (docs/ARCHITECTURE.md §12). Рендер не дублируется: кадр собирает
// CPU-половина `render_glyph` (src/render/glyph), класс лишь отдаёт строку в
// Godot, принимает команды и хранит состояние симуляции. GDScript состояние
// не хранит — только кэш для отображения (docs/ARCHITECTURE.md §12).
//
// Класс регистрируется на MODULE_INITIALIZATION_LEVEL_SCENE и обязан печатать
// `NeonDepths ready`: на этой строке держится scripts/check-godot.sh.

#include <gdextension_interface.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/godot.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/char_string.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <godot_cpp/variant/vector3i.hpp>

#include "contracts/core.hpp"
#include "contracts/render.hpp"
#include "contracts/world.hpp"
#include "contracts/worldgen.hpp"
#include "render/glyph/glyph_renderer.hpp"
#include "save/world/world_serializer.hpp"
#include "worldgen/site/site_generator.hpp"

namespace nd {

namespace {

// Демо-мир: 32^3 тайлов (512 KiB чанков), поверхность на z = 20. Такой участок
// генерируется за единицы миллисекунд и целиком влезает в экран 80x25.
constexpr std::int16_t kDemoSize = 32;
constexpr std::int16_t kDemoSurfaceZ = 20;
constexpr std::uint64_t kDefaultSeed = 20261213ull;

// Clock 20 Гц (include/contracts/core.hpp): 20 тиков в секунду, 1200 тиков в
// сутках, 28 дней в месяце, 12 месяцев в году. Реальное время считает GDScript
// (godot/ui/main.gd), C++ двигает симуляцию только по вызову tick(n).
constexpr std::uint32_t kTickHz = 20;
constexpr std::uint32_t kTicksPerDay = 1200;
constexpr std::uint32_t kDaysPerMonth = 28;
constexpr std::uint32_t kMonthsPerYear = 12;

constexpr std::size_t kResidentCount = 3;       // 0 — игрок, 1.. — гуляющие жители
constexpr std::int64_t kMaxTicksPerCall = 2000; // защита от зависания GDScript
constexpr int kMaxFrameWidth = 400;             // с запасом от SPEC §17.1 (240)
constexpr int kMaxFrameHeight = 200;            // с запасом от SPEC §17.1 (80)

// Один «житель» демо: позиция в тайлах. Полноценные сущности (entities)
// подключатся позже — здесь достаточно позиции для оверлея.
struct Resident {
  Vec3i pos{};
};

// worldgen пишет в Tile::type свои локальные id (SiteTile, см.
// src/worldgen/site/site_generator.hpp): общий реестр материалов ещё не
// заморожен, а рендер ждёт id из contracts/render.hpp. Это единственный
// адаптер, который нужен демо-экрану; материал (Tile::material) не трогаем,
// поэтому цвет грунта/жилы остаётся от генератора.
std::uint8_t render_type_for(SiteTile type) noexcept {
  switch (type) {
  case SiteTile::Grass:
    return kTileTypeFloor; // ходибельная поверхность
  case SiteTile::Soil:
  case SiteTile::Stone:
  case SiteTile::Ore:
  case SiteTile::Tree:
  case SiteTile::Rock:
    return kTileTypeWall;
  case SiteTile::Empty:
  case SiteTile::Air:
  case SiteTile::Cave:
    break;
  }
  return kTileTypeEmpty;
}

void append_bbcode_color(std::string& out, std::uint8_t palette_index) {
  const DfRgba& color = kDfPalette[palette_index % kDfColorCount];
  char buffer[32] = {};
  std::snprintf(buffer, sizeof(buffer), "[color=#%02x%02x%02x]", static_cast<unsigned>(color.r),
                static_cast<unsigned>(color.g), static_cast<unsigned>(color.b));
  out += buffer;
}

std::string to_std_string(const godot::String& value) {
  const godot::CharString utf8 = value.utf8();
  return std::string(utf8.get_data());
}

godot::String to_godot_string(const std::string& value) {
  return godot::String(value.c_str());
}

// Класс-мост: демо-мир, часы, жители и строковый кадр для GDScript.
class NeonDepths : public godot::Node {
  GDCLASS(NeonDepths, godot::Node)

public:
  NeonDepths() {
    renderer_.set_overlay(GlyphOverlay{&NeonDepths::highlight_residents, this});
  }
  ~NeonDepths() override = default;

  void _ready() override;

  // Совместимость с T0.6: сцена/тест может пингануть расширение.
  godot::String ping() const;

  // Генерирует участок world x world x world заново и сбрасывает часы/жителей.
  void start_demo(std::int64_t seed);
  // Двигает симуляцию на `count` тиков (Clock 20 Гц).
  void tick(std::int64_t count);
  // Копает тайл: стена/жила/жидкость превращается в пустоту. false — если
  // координата вне мира или там уже пусто.
  bool dig(int x, int y, int z);
  // Сдвигает камеру на dx/dy тайлов (клампится по миру).
  void move_camera(int dx, int dy);
  std::int64_t get_tick() const;
  // Кадр среза z: `height` строк по `width` символов, строки через '\n'.
  godot::String get_frame(int width, int height, int z);
  // Тот же кадр, но с [color=#rrggbb] по палитре DF (для RichTextLabel).
  godot::String get_frame_bbcode(int width, int height, int z);
  // tick/дата/seed/камера/жители/последняя операция ввода-вывода.
  godot::Dictionary get_status() const;
  // Сейв тайлов через WorldSerializer (src/save/world/**). Часы и жители в
  // формат мира не входят: после load() они восстанавливаются заново.
  bool save(godot::String path);
  bool load(godot::String path);

protected:
  static void _bind_methods();

private:
  void rebuild_world(std::uint64_t seed);
  void normalize_tiles();
  void place_residents();
  void advance_clock();
  void step_residents();
  void draw_frame(int width, int height, int z);
  void set_io_message(std::string message);
  static void highlight_residents(void* user, Vec3i tile, GlyphInstance& glyph);

  World world_;
  Clock clock_{};
  SiteParams params_{};
  std::vector<Resident> residents_;
  AsciiRenderer renderer_;
  RenderSnapshot snapshot_{};
  Camera camera_{};
  std::uint64_t seed_ = kDefaultSeed;
  std::int64_t dig_count_ = 0;
  bool demo_started_ = false;
  std::string io_message_ = "demo not started";
};

void NeonDepths::_bind_methods() {
  godot::ClassDB::bind_method(godot::D_METHOD("ping"), &NeonDepths::ping);
  godot::ClassDB::bind_method(godot::D_METHOD("start_demo", "seed"), &NeonDepths::start_demo);
  godot::ClassDB::bind_method(godot::D_METHOD("tick", "count"), &NeonDepths::tick);
  godot::ClassDB::bind_method(godot::D_METHOD("dig", "x", "y", "z"), &NeonDepths::dig);
  godot::ClassDB::bind_method(godot::D_METHOD("move_camera", "dx", "dy"),
                              &NeonDepths::move_camera);
  godot::ClassDB::bind_method(godot::D_METHOD("get_tick"), &NeonDepths::get_tick);
  godot::ClassDB::bind_method(godot::D_METHOD("get_frame", "width", "height", "z"),
                              &NeonDepths::get_frame);
  godot::ClassDB::bind_method(godot::D_METHOD("get_frame_bbcode", "width", "height", "z"),
                              &NeonDepths::get_frame_bbcode);
  godot::ClassDB::bind_method(godot::D_METHOD("get_status"), &NeonDepths::get_status);
  godot::ClassDB::bind_method(godot::D_METHOD("save", "path"), &NeonDepths::save);
  godot::ClassDB::bind_method(godot::D_METHOD("load", "path"), &NeonDepths::load);
}

void NeonDepths::_ready() {
  // Строка ниже — маркер загрузки расширения для scripts/check-godot.sh.
  godot::UtilityFunctions::print("[neon-depths] NeonDepths ready (GDExtension loaded)");
  // Демо стартует сцена (godot/ui/main.gd): seed и момент старта — политика UI,
  // а не расширения. Без сцены класс отдаёт пустой кадр и не тикает.
}

godot::String NeonDepths::ping() const {
  return "pong";
}

void NeonDepths::start_demo(std::int64_t seed) {
  rebuild_world(static_cast<std::uint64_t>(seed));
  std::string line = "[neon-depths] demo world ";
  line += std::to_string(world_.size.x);
  line += "x" + std::to_string(world_.size.y);
  line += "x" + std::to_string(world_.size.z);
  line += ", seed " + std::to_string(seed_);
  line += ", surface z=" + std::to_string(kDemoSurfaceZ);
  godot::UtilityFunctions::print(to_godot_string(line));
}

void NeonDepths::rebuild_world(std::uint64_t seed) {
  seed_ = seed;
  params_ = SiteParams{};
  params_.size = Vec3i{kDemoSize, kDemoSize, kDemoSize};
  params_.seed = seed_;
  params_.surface_z = kDemoSurfaceZ;
  params_.region_cell = 0;

  // Генерируем в свежий World и подменяем владение: старые чанки не должны
  // протечь в новый участок, даже если размеры совпали.
  World generated;
  const SiteGenerator generator(params_);
  generator.generate(generated);
  world_ = std::move(generated);
  normalize_tiles();

  clock_ = Clock{};
  dig_count_ = 0;
  demo_started_ = true;

  camera_ = Camera{};
  camera_.center =
      Vec2f{static_cast<float>(world_.size.x) * 0.5f, static_cast<float>(world_.size.y) * 0.5f};
  camera_.z = site_surface_z(params_);
  camera_.zoom = 1.0f;

  place_residents();
  set_io_message("demo world generated");
}

void NeonDepths::normalize_tiles() {
  for (int z = 0; z < world_.size.z; ++z) {
    for (int y = 0; y < world_.size.y; ++y) {
      for (int x = 0; x < world_.size.x; ++x) {
        const Vec3i pos{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                        static_cast<std::int16_t>(z)};
        Tile& tile = world_.at(pos);
        tile.type = render_type_for(static_cast<SiteTile>(tile.type));
      }
    }
  }
}

void NeonDepths::place_residents() {
  residents_.clear();
  if (world_.size.x <= 0 || world_.size.y <= 0 || world_.size.z <= 0) {
    return;
  }
  residents_.reserve(kResidentCount);
  const int center_x = static_cast<int>(world_.size.x) / 2;
  const int center_y = static_cast<int>(world_.size.y) / 2;
  const int floor_z = static_cast<int>(site_surface_z(params_));

  const auto at = [&](int x, int y) {
    return Resident{Vec3i{static_cast<std::int16_t>(std::clamp(x, 0, world_.size.x - 1)),
                          static_cast<std::int16_t>(std::clamp(y, 0, world_.size.y - 1)),
                          static_cast<std::int16_t>(floor_z)}};
  };

  residents_.push_back(at(center_x, center_y)); // игрок
  residents_.push_back(at(center_x - 5, center_y + 4));
  residents_.push_back(at(center_x + 5, center_y - 6));
}

void NeonDepths::tick(std::int64_t count) {
  if (!demo_started_ || count <= 0) {
    return;
  }
  const auto ticks = static_cast<int>(std::min<std::int64_t>(count, kMaxTicksPerCall));
  for (int i = 0; i < ticks; ++i) {
    advance_clock();
  }
}

void NeonDepths::advance_clock() {
  ++clock_.tick;
  ++clock_.tick_in_day;
  if (clock_.tick_in_day >= kTicksPerDay) {
    clock_.tick_in_day = 0;
    ++clock_.day;
    if (clock_.day > kDaysPerMonth) {
      clock_.day = 1;
      ++clock_.month;
      if (clock_.month > kMonthsPerYear) {
        clock_.month = 1;
        ++clock_.year;
      }
    }
  }
  step_residents();
}

void NeonDepths::step_residents() {
  for (std::size_t i = 1; i < residents_.size(); ++i) {
    // Каждый житель шагает раз в 8 тиков (0.4 с при 20 Гц); шаг детерминирован
    // от номера тика, чтобы демо воспроизводилось по seed+тику.
    if ((clock_.tick + i) % 8u != 0u) {
      continue;
    }
    std::uint64_t noise = clock_.tick * 0x9E3779B97F4A7C15ull + i * 0xBF58476D1CE4E5B9ull;
    noise ^= noise >> 29u;
    const int direction = static_cast<int>(noise % 4u);
    Vec3i next = residents_[i].pos;
    switch (direction) {
    case 0:
      next.x = static_cast<std::int16_t>(next.x + 1);
      break;
    case 1:
      next.x = static_cast<std::int16_t>(next.x - 1);
      break;
    case 2:
      next.y = static_cast<std::int16_t>(next.y + 1);
      break;
    default:
      next.y = static_cast<std::int16_t>(next.y - 1);
      break;
    }
    if (!world_.in_bounds(next)) {
      continue;
    }
    const Tile& tile = world_.at(next);
    const bool walkable = tile.type == kTileTypeFloor || tile.type == kTileTypeEmpty;
    if (!walkable || (tile.liquid != 0 && tile.liquid_level > 0)) {
      continue; // не лезем в стену и в воду
    }
    residents_[i].pos = next;
  }
}

bool NeonDepths::dig(int x, int y, int z) {
  if (!demo_started_) {
    set_io_message("dig: demo not started");
    return false;
  }
  if (x < 0 || y < 0 || z < 0 || x >= world_.size.x || y >= world_.size.y || z >= world_.size.z) {
    set_io_message("dig: out of bounds");
    return false;
  }
  const Vec3i pos{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                  static_cast<std::int16_t>(z)};
  Tile& tile = world_.at(pos);
  if (tile.type == kTileTypeEmpty && tile.liquid == 0 && tile.gas == 0) {
    set_io_message("dig: already empty");
    return false;
  }
  tile.type = kTileTypeEmpty;
  tile.liquid = 0;
  tile.liquid_level = 0;
  tile.gas = 0;
  tile.gas_conc = 0;
  world_.mark_dirty(pos);
  ++dig_count_;
  set_io_message("dug " + std::to_string(x) + "," + std::to_string(y) + "," + std::to_string(z) +
                 " #" + std::to_string(dig_count_));
  return true;
}

void NeonDepths::move_camera(int dx, int dy) {
  if (!demo_started_) {
    return;
  }
  const int cx = std::clamp(static_cast<int>(camera_.center.x) + dx, 0, world_.size.x - 1);
  const int cy = std::clamp(static_cast<int>(camera_.center.y) + dy, 0, world_.size.y - 1);
  camera_.center = Vec2f{static_cast<float>(cx), static_cast<float>(cy)};
  set_io_message("camera " + std::to_string(cx) + "," + std::to_string(cy));
}

std::int64_t NeonDepths::get_tick() const {
  return static_cast<std::int64_t>(clock_.tick);
}

void NeonDepths::draw_frame(int width, int height, int z) {
  const int columns = std::clamp(width, 1, kMaxFrameWidth);
  const int lines = std::clamp(height, 1, kMaxFrameHeight);
  Camera camera = camera_;
  camera.z = static_cast<std::int16_t>(std::clamp(z, 0, 32767));
  renderer_.render(world_, camera, columns, lines, snapshot_);
}

godot::String NeonDepths::get_frame(int width, int height, int z) {
  draw_frame(width, height, z);
  const GlyphBuffer& buffer = renderer_.buffer();
  const int columns = buffer.width();
  const int lines = buffer.height();
  std::string text;
  text.reserve(static_cast<std::size_t>(columns + 1) * static_cast<std::size_t>(lines));
  for (int y = 0; y < lines; ++y) {
    for (int x = 0; x < columns; ++x) {
      text.push_back(static_cast<char>(buffer.at(x, y).glyph & 0x7Fu));
    }
    text.push_back('\n');
  }
  return to_godot_string(text);
}

godot::String NeonDepths::get_frame_bbcode(int width, int height, int z) {
  draw_frame(width, height, z);
  const GlyphBuffer& buffer = renderer_.buffer();
  const int columns = buffer.width();
  const int lines = buffer.height();
  if (columns <= 0 || lines <= 0) {
    return godot::String();
  }

  std::string text;
  text.reserve(static_cast<std::size_t>(columns) * 32u * static_cast<std::size_t>(lines));
  for (int y = 0; y < lines; ++y) {
    // Подряд идущие глифы одного цвета пишем одной парой тегов: кадр 120x40
    // остаётся в единицах килобайт вместо сотен.
    std::uint8_t run = buffer.at(0, y).fg;
    append_bbcode_color(text, run);
    for (int x = 0; x < columns; ++x) {
      const GlyphInstance& glyph = buffer.at(x, y);
      if (glyph.fg != run) {
        text += "[/color]";
        run = glyph.fg;
        append_bbcode_color(text, run);
      }
      text.push_back(static_cast<char>(glyph.glyph & 0x7Fu));
    }
    text += "[/color]\n";
  }
  return to_godot_string(text);
}

godot::Dictionary NeonDepths::get_status() const {
  godot::Dictionary status;
  status["tick"] = static_cast<std::int64_t>(clock_.tick);
  status["tick_hz"] = static_cast<std::int64_t>(kTickHz);
  status["tick_in_day"] = static_cast<std::int64_t>(clock_.tick_in_day);
  status["day"] = static_cast<std::int64_t>(clock_.day);
  status["month"] = static_cast<std::int64_t>(clock_.month);
  status["year"] = static_cast<std::int64_t>(clock_.year);
  status["seed"] = static_cast<std::int64_t>(seed_);
  status["demo_started"] = demo_started_;
  status["world_x"] = static_cast<std::int64_t>(world_.size.x);
  status["world_y"] = static_cast<std::int64_t>(world_.size.y);
  status["world_z"] = static_cast<std::int64_t>(world_.size.z);
  status["surface_z"] = static_cast<std::int64_t>(site_surface_z(params_));
  status["camera_x"] = static_cast<std::int64_t>(camera_.center.x);
  status["camera_y"] = static_cast<std::int64_t>(camera_.center.y);
  status["dig_count"] = dig_count_;
  status["io"] = to_godot_string(io_message_);

  godot::Array positions;
  for (const Resident& resident : residents_) {
    positions.push_back(godot::Vector3i(resident.pos.x, resident.pos.y, resident.pos.z));
  }
  status["residents"] = positions;
  return status;
}

bool NeonDepths::save(godot::String path) {
  if (!demo_started_) {
    set_io_message("save: demo not started");
    return false;
  }
  const std::string path_utf8 = to_std_string(path);
  std::string error;
  if (!save_world_file(std::filesystem::path(path_utf8), world_, &error)) {
    set_io_message("save failed: " + (error.empty() ? path_utf8 : error));
    return false;
  }
  set_io_message("saved " + path_utf8);
  return true;
}

bool NeonDepths::load(godot::String path) {
  const std::string path_utf8 = to_std_string(path);
  std::string error;
  if (!load_world_file(std::filesystem::path(path_utf8), world_, &error)) {
    set_io_message("load failed: " + (error.empty() ? path_utf8 : error));
    return false;
  }
  // Тайлы в сейве уже в render-идентификаторах (их пишет save()), поэтому
  // normalize_tiles() здесь не вызывается.
  demo_started_ = true;
  params_ = SiteParams{};
  params_.size = world_.size;
  params_.seed = seed_;
  params_.surface_z = static_cast<std::int16_t>(
      std::clamp<int>(kDemoSurfaceZ, 0, std::max<int>(0, world_.size.z - 1)));

  camera_ = Camera{};
  camera_.center =
      Vec2f{static_cast<float>(world_.size.x) * 0.5f, static_cast<float>(world_.size.y) * 0.5f};
  camera_.z = site_surface_z(params_);
  camera_.zoom = 1.0f;

  place_residents();
  set_io_message("loaded " + path_utf8);
  return true;
}

void NeonDepths::set_io_message(std::string message) {
  io_message_ = std::move(message);
}

void NeonDepths::highlight_residents(void* user, Vec3i tile, GlyphInstance& glyph) {
  const auto* self = static_cast<const NeonDepths*>(user);
  if (self == nullptr) {
    return;
  }
  for (std::size_t i = 0; i < self->residents_.size(); ++i) {
    const Vec3i& pos = self->residents_[i].pos;
    if (pos.x != tile.x || pos.y != tile.y || pos.z != tile.z) {
      continue;
    }
    glyph.glyph = (i == 0) ? '@' : 'd';
    glyph.fg = (i == 0) ? static_cast<std::uint8_t>(DfColor::LightCyan)
                        : static_cast<std::uint8_t>(DfColor::Yellow);
    glyph.bg = static_cast<std::uint8_t>(DfColor::Black);
    glyph.flags = kGlyphFlagBold;
    return;
  }
}

void initialize_neon_depths_module(godot::ModuleInitializationLevel level) {
  if (level != godot::MODULE_INITIALIZATION_LEVEL_SCENE) {
    return;
  }
  GDREGISTER_CLASS(NeonDepths);
}

void uninitialize_neon_depths_module(godot::ModuleInitializationLevel level) {
  (void)level;
}

} // namespace

} // namespace nd

extern "C" {

// Точка входа GDExtension. Имя обязано совпадать с entry_symbol в
// godot/neon_depths.gdextension.
GDExtensionBool GDE_EXPORT neon_depths_library_init(
    GDExtensionInterfaceGetProcAddress get_proc_address, GDExtensionClassLibraryPtr library,
    GDExtensionInitialization* initialization) {
  godot::GDExtensionBinding::InitObject init_object(get_proc_address, library, initialization);
  init_object.register_initializer(&nd::initialize_neon_depths_module);
  init_object.register_terminator(&nd::uninitialize_neon_depths_module);
  init_object.set_minimum_library_initialization_level(godot::MODULE_INITIALIZATION_LEVEL_SCENE);
  return init_object.init();
}

} // extern "C"
