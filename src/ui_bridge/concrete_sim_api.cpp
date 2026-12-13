// ConcreteSimApi — godot-независимая реализация SimApi (M10-UI-BRIDGE-01).
//
// Зона: src/ui_bridge/** (AGENTS.md §2). Контракты — include/contracts/**,
// здесь только реализация: очередь команд, tick-барьер, query-снимки и
// TickDone/Alert через UiSink. Ни godot-cpp, ни другие модули не нужны.

#include "ui_bridge.hpp"

#include <string>
#include <unordered_map>

namespace nd {

namespace {

constexpr std::int32_t kUnitCap = 1000;
constexpr std::int32_t kBuildCost = 10;
constexpr std::int32_t kCoordLimit = 4096;

enum class CommandKind { Noop, Move, Recruit, Build, Unknown };

CommandKind classify_command(std::string_view name) {
  if (name == "noop") {
    return CommandKind::Noop;
  }
  if (name == "move") {
    return CommandKind::Move;
  }
  if (name == "recruit") {
    return CommandKind::Recruit;
  }
  if (name == "build") {
    return CommandKind::Build;
  }
  return CommandKind::Unknown;
}

// Количество в команде "recruit": явный i32[0] либо 1 по умолчанию.
std::int32_t recruit_count(const UiArgs& args) {
  return args.i32.empty() ? 1 : args.i32.front();
}

// Координаты "move" укладываются в ±kCoordLimit. Вызывать только после
// проверки, что args.i32.size() >= 3.
bool move_within_bounds(const UiArgs& args) {
  for (std::size_t i = 0; i < 3; ++i) {
    const std::int32_t value = args.i32[i];
    if (value < -kCoordLimit || value > kCoordLimit) {
      return false;
    }
  }
  return true;
}

} // namespace

struct ConcreteSimApi::Impl {
  struct Pending {
    std::string name;
    UiArgs args;
  };

  // Снимок для in-memory save/load (реальный сейв — в save-зоне).
  struct SavedState {
    Tick tick = 0;
    std::int32_t speed = 1;
    bool paused = false;
    std::int32_t units = 0;
    std::int32_t credits = 0;
    std::int32_t structures = 0;
    std::int32_t cycles = 0;
    std::int16_t cursor_x = 0;
    std::int16_t cursor_y = 0;
    std::int16_t cursor_z = 0;
    std::uint64_t rng_state = 0;
  };

  bool loaded = false;
  UiSink* sink = nullptr;

  Tick tick = 0;
  std::int32_t speed = 1;
  bool paused = false;
  std::int32_t units = 0;
  std::int32_t credits = 0;
  std::int32_t structures = 0;
  std::int32_t cycles = 0;
  Vec3i cursor{};
  std::uint64_t rng_state = 0;

  std::vector<Pending> queue;
  std::vector<CommandResult> last_results;
  std::unordered_map<std::string, SavedState> saves;

  void reset(std::uint64_t game_seed, const UiArgs& params) {
    loaded = true;
    tick = 0;
    speed = 1;
    paused = false;
    const std::int32_t param_units = params.i32.size() >= 1 ? params.i32[0] : 1;
    const std::int32_t param_credits = params.i32.size() >= 2 ? params.i32[1] : 100;
    units = param_units > 0 ? param_units : 0;
    credits = param_credits > 0 ? param_credits : 0;
    structures = 0;
    cycles = 0;
    cursor = Vec3i{};
    // Ненулевой сид для LCG, чтобы нулевой seed не давал вырожденную ветку.
    rng_state = game_seed == 0 ? 0x9E3779B97F4A7C15ull : game_seed;
    queue.clear();
    last_results.clear();
  }

  std::uint32_t next_u32() {
    rng_state = rng_state * 6364136223846793005ull + 1442695040888963407ull;
    return static_cast<std::uint32_t>(rng_state >> 32);
  }

  // Проверка без мутации: одна и та же и на постановке (issue_command), и на
  // барьере (apply). Здесь же живут правила игры.
  CommandResult validate(std::string_view name, const UiArgs& args) const {
    switch (classify_command(name)) {
    case CommandKind::Noop:
      return {CommandCode::Ok, {}};
    case CommandKind::Move:
      if (args.i32.size() < 3) {
        return {CommandCode::Invalid, "move:args"};
      }
      if (!move_within_bounds(args)) {
        return {CommandCode::Denied, "move:out_of_bounds"};
      }
      return {CommandCode::Ok, {}};
    case CommandKind::Recruit: {
      const std::int32_t count = recruit_count(args);
      if (count < 1) {
        return {CommandCode::Invalid, "recruit:count"};
      }
      const std::int64_t total = static_cast<std::int64_t>(units) + count;
      if (total > kUnitCap) {
        return {CommandCode::Denied, "recruit:cap"};
      }
      return {CommandCode::Ok, {}};
    }
    case CommandKind::Build:
      if (args.text.empty()) {
        return {CommandCode::Invalid, "build:key"};
      }
      if (credits < kBuildCost) {
        return {CommandCode::Denied, "build:credits"};
      }
      return {CommandCode::Ok, {}};
    case CommandKind::Unknown:
      break;
    }
    return {CommandCode::Invalid, "unknown_command"};
  }

  // Применение на барьере. Повторно валидирует против ТЕКУЩЕГО состояния,
  // поэтому команда, ставшая недопустимой между постановкой и тиком, даёт
  // Denied и не мутирует состояние.
  CommandResult apply(std::string_view name, const UiArgs& args) {
    const CommandResult check = validate(name, args);
    if (check.code != CommandCode::Ok) {
      return check;
    }
    switch (classify_command(name)) {
    case CommandKind::Move:
      cursor.x = static_cast<std::int16_t>(args.i32[0]);
      cursor.y = static_cast<std::int16_t>(args.i32[1]);
      cursor.z = static_cast<std::int16_t>(args.i32[2]);
      break;
    case CommandKind::Recruit:
      units += recruit_count(args);
      break;
    case CommandKind::Build:
      credits -= kBuildCost;
      ++structures;
      break;
    case CommandKind::Noop:
    case CommandKind::Unknown:
      break;
    }
    return {CommandCode::Ok, {}};
  }

  UiResult snapshot() const {
    UiResult out;
    out.i32 = {
        static_cast<std::int32_t>(tick & 0xFFFFFFFFull),
        units,
        credits,
        structures,
        cycles,
        speed,
        paused ? 1 : 0,
    };
    return out;
  }

  SavedState save_state() const {
    SavedState state;
    state.tick = tick;
    state.speed = speed;
    state.paused = paused;
    state.units = units;
    state.credits = credits;
    state.structures = structures;
    state.cycles = cycles;
    state.cursor_x = cursor.x;
    state.cursor_y = cursor.y;
    state.cursor_z = cursor.z;
    state.rng_state = rng_state;
    return state;
  }

  void restore_state(const SavedState& state) {
    loaded = true;
    tick = state.tick;
    speed = state.speed;
    paused = state.paused;
    units = state.units;
    credits = state.credits;
    structures = state.structures;
    cycles = state.cycles;
    cursor = Vec3i{state.cursor_x, state.cursor_y, state.cursor_z};
    rng_state = state.rng_state;
    queue.clear();
    last_results.clear();
  }

  UiResult alert_payload(std::string_view command, const CommandResult& result) const {
    UiResult out;
    out.i32 = {static_cast<std::int32_t>(result.code)};
    out.text = std::string(command);
    if (!result.detail.empty()) {
      out.text += ": ";
      out.text += result.detail;
    }
    return out;
  }
};

ConcreteSimApi::ConcreteSimApi() : impl_(std::make_unique<Impl>()) {}

ConcreteSimApi::~ConcreteSimApi() = default;

ConcreteSimApi::ConcreteSimApi(ConcreteSimApi&&) noexcept = default;
ConcreteSimApi& ConcreteSimApi::operator=(ConcreteSimApi&&) noexcept = default;

void ConcreteSimApi::start_new_game(std::uint64_t seed, const UiArgs& params) {
  impl_->reset(seed, params);
}

CommandResult ConcreteSimApi::load_game(std::string_view path) {
  if (path.empty()) {
    return {CommandCode::Invalid, "path"};
  }
  const auto it = impl_->saves.find(std::string(path));
  if (it == impl_->saves.end()) {
    return {CommandCode::NotReady, "no_save"};
  }
  impl_->restore_state(it->second);
  return {CommandCode::Ok, {}};
}

CommandResult ConcreteSimApi::save_game(std::string_view path) {
  if (path.empty()) {
    return {CommandCode::Invalid, "path"};
  }
  if (!impl_->loaded) {
    return {CommandCode::NotReady, "no_game"};
  }
  impl_->saves[std::string(path)] = impl_->save_state();
  return {CommandCode::Ok, {}};
}

void ConcreteSimApi::set_speed(std::int32_t speed) {
  // Только 1/2/4/8; невалидное значение не портит текущую скорость.
  if (speed == 1 || speed == 2 || speed == 4 || speed == 8) {
    impl_->speed = speed;
  }
}

void ConcreteSimApi::pause(bool paused) {
  impl_->paused = paused;
}

CommandResult ConcreteSimApi::issue_command(std::string_view command, const UiArgs& args) {
  if (!impl_->loaded) {
    return {CommandCode::NotReady, "no_game"};
  }
  const CommandResult check = impl_->validate(command, args);
  if (check.code != CommandCode::Ok) {
    return check;
  }
  impl_->queue.push_back(Impl::Pending{std::string(command), args});
  return {CommandCode::Ok, {}};
}

UiResult ConcreteSimApi::query(std::string_view what, const UiArgs& args) {
  (void)args; // в этой модели запросы не принимают аргументов
  UiResult out;
  if (what == "state") {
    out = impl_->snapshot();
  } else if (what == "tick") {
    out.i32 = {static_cast<std::int32_t>(impl_->tick & 0xFFFFFFFFull)};
  } else if (what == "units") {
    out.i32 = {impl_->units};
  } else if (what == "credits") {
    out.i32 = {impl_->credits};
  } else if (what == "structures") {
    out.i32 = {impl_->structures};
  } else if (what == "cycles") {
    out.i32 = {impl_->cycles};
  } else if (what == "queue") {
    out.i32 = {static_cast<std::int32_t>(impl_->queue.size())};
  } else if (what == "cursor") {
    out.i32 = {impl_->cursor.x, impl_->cursor.y, impl_->cursor.z};
  } else if (what == "speed") {
    out.i32 = {impl_->speed};
  } else if (what == "paused") {
    out.i32 = {impl_->paused ? 1 : 0};
  }
  return out;
}

void ConcreteSimApi::set_sink(UiSink* sink) {
  impl_->sink = sink;
}

void ConcreteSimApi::tick() {
  if (!impl_->loaded) {
    return;
  }

  // Барьер: применяем очередь в порядке постановки; отказы уходят Alert'ом.
  impl_->last_results.clear();
  for (const Impl::Pending& pending : impl_->queue) {
    const CommandResult result = impl_->apply(pending.name, pending.args);
    impl_->last_results.push_back(result);
    if (result.code != CommandCode::Ok && impl_->sink != nullptr) {
      impl_->sink->on_ui_signal(UiSignal::Alert, impl_->alert_payload(pending.name, result));
    }
  }
  impl_->queue.clear();

  // Пауза останавливает часы и симулятор, но не барьер команд.
  if (!impl_->paused) {
    ++impl_->tick;
    if ((impl_->next_u32() & 1u) != 0u) {
      ++impl_->cycles;
    }
  }

  if (impl_->sink != nullptr) {
    impl_->sink->on_ui_signal(UiSignal::TickDone, impl_->snapshot());
  }
}

bool ConcreteSimApi::has_game() const noexcept {
  return impl_->loaded;
}

Tick ConcreteSimApi::current_tick() const noexcept {
  return impl_->tick;
}

std::size_t ConcreteSimApi::pending_commands() const noexcept {
  return impl_->queue.size();
}

const std::vector<CommandResult>& ConcreteSimApi::last_tick_results() const noexcept {
  return impl_->last_results;
}

} // namespace nd
