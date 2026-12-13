#include "command_router.hpp"

#include <cctype>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace nd {

namespace {

bool is_digit(char symbol) noexcept {
  return symbol >= '0' && symbol <= '9';
}

// Байты UTF-8 (>= 0x80) — часть слова, как и в intent_classifier.cpp: иначе
// цифра внутри кириллического слова считалась бы аргументом.
bool is_word_byte(char symbol) noexcept {
  const auto value = static_cast<unsigned char>(symbol);
  return std::isalnum(value) != 0 || value >= 0x80 || symbol == '_';
}

struct NumberToken {
  bool valid = false;
  bool real = false;
  double value = 0.0;
  std::size_t end = 0; // позиция за последним символом числа
};

// Разбор числа в позиции `start`: [+-]?digits[.digits]. Справа число не должно
// продолжаться словом ("3d", "12x"), иначе это не аргумент. Дробная часть
// начинается только с точки и хотя бы одной цифры: "3." — целое 3, затем '.'.
NumberToken read_number(std::string_view text, std::size_t start) noexcept {
  NumberToken token;
  std::size_t position = start;
  double sign = 1.0;
  if (position < text.size() && (text[position] == '+' || text[position] == '-')) {
    if (text[position] == '-') {
      sign = -1.0;
    }
    ++position;
  }

  std::size_t digits = 0;
  double mantissa = 0.0;
  while (position < text.size() && is_digit(text[position])) {
    mantissa = mantissa * 10.0 + static_cast<double>(text[position] - '0');
    ++position;
    ++digits;
  }

  bool real = false;
  if (position + 1 < text.size() && text[position] == '.' && is_digit(text[position + 1])) {
    real = true;
    ++position;
    double scale = 0.1;
    while (position < text.size() && is_digit(text[position])) {
      mantissa += static_cast<double>(text[position] - '0') * scale;
      scale *= 0.1;
      ++position;
      ++digits;
    }
  }

  if (digits == 0) {
    return token;
  }
  if (position < text.size() && is_word_byte(text[position])) {
    return token;
  }

  token.valid = true;
  token.real = real;
  token.value = sign * mantissa;
  token.end = position;
  return token;
}

std::int32_t to_i32(double value) noexcept {
  constexpr double kI32Max = 2147483647.0;
  constexpr double kI32Min = -2147483648.0;
  if (value >= kI32Max) {
    return std::numeric_limits<std::int32_t>::max();
  }
  if (value <= kI32Min) {
    return std::numeric_limits<std::int32_t>::min();
  }
  return static_cast<std::int32_t>(value);
}

float to_f32(double value) noexcept {
  constexpr double kF32Max = 3.4028234663852886e38;
  if (value >= kF32Max) {
    return std::numeric_limits<float>::max();
  }
  if (value <= -kF32Max) {
    return -std::numeric_limits<float>::max();
  }
  return static_cast<float>(value);
}

// Числовые аргументы фразы: целые — в i32 (первыми, т.е. x,y,z), дробные — в
// f32. Порядок появления внутри каждого списка сохраняется; лимит max_args
// действует на каждый список отдельно.
void extract_arguments(std::string_view text, std::size_t max_args, std::vector<std::int32_t>& ints,
                       std::vector<float>& reals) {
  std::size_t position = 0;
  while (position < text.size()) {
    const bool left_boundary = position == 0 || !is_word_byte(text[position - 1]);
    if (!left_boundary) {
      ++position;
      continue;
    }
    const NumberToken token = read_number(text, position);
    if (!token.valid) {
      ++position;
      continue;
    }
    if (token.real) {
      if (reals.size() < max_args) {
        reals.push_back(to_f32(token.value));
      }
    } else if (ints.size() < max_args) {
      ints.push_back(to_i32(token.value));
    }
    position = token.end;
  }
}

// Детерминированное представление уверенности без locale-зависимого
// форматирования float: проценты целым числом.
std::string percent_text(float value) {
  float clamped = value;
  if (clamped < 0.0f) {
    clamped = 0.0f;
  }
  if (clamped > 1.0f) {
    clamped = 1.0f;
  }
  return std::to_string(static_cast<int>(clamped * 100.0f + 0.5f));
}

// Единая сборка CommandSpec из текста и источника намерения. Используется и
// чистым route_command(), и ML-путём CommandRouter (в poll()).
CommandSpec make_command(std::string_view text, const IntentClassification& classification,
                         const CommandRouterConfig& config) {
  CommandSpec spec;
  spec.text.assign(text);
  spec.confidence = classification.confidence;

  std::vector<std::int32_t> ints;
  std::vector<float> reals;
  extract_arguments(text, config.max_args, ints, reals);

  // Уверенность 0 — намерение не распознано; ниже порога — распознано, но
  // недостаточно надёжно для исполнения.
  const bool unknown = classification.confidence <= 0.0f;
  const bool low = classification.confidence < config.min_confidence;
  if (unknown || low) {
    spec.name = kFallbackCommandName;
    spec.fallback = true;
    spec.reason = "fallback: ";
    if (unknown) {
      spec.reason += "no intent recognized";
    } else {
      spec.reason += "confidence ";
      spec.reason += percent_text(classification.confidence);
      spec.reason += "% < ";
      spec.reason += percent_text(config.min_confidence);
      spec.reason += "%";
    }
    if (!classification.reason.empty()) {
      spec.reason += " (";
      spec.reason += classification.reason;
      spec.reason += ")";
    }
    // Аргументы намеренно не заполняются: fallback-команда не исполняется,
    // а разобранные числа без действия только путали бы UI.
    return spec;
  }

  spec.name = intent_name(classification.intent);
  spec.i32 = std::move(ints);
  spec.f32 = std::move(reals);
  spec.reason = classification.reason;
  spec.reason += "; args i32=";
  spec.reason += std::to_string(spec.i32.size());
  spec.reason += " f32=";
  spec.reason += std::to_string(spec.f32.size());
  return spec;
}

} // namespace

CommandCoords command_coords(const CommandSpec& spec) noexcept {
  CommandCoords coords;
  if (!spec.i32.empty()) {
    coords.x = spec.i32[0];
  }
  if (spec.i32.size() > 1) {
    coords.y = spec.i32[1];
  }
  if (spec.i32.size() > 2) {
    coords.z = spec.i32[2];
  }
  return coords;
}

CommandSpec route_command(std::string_view text, const CommandRouterConfig& config) {
  return make_command(text, classify_fallback(text), config);
}

UiArgs to_ui_args(const CommandSpec& spec) {
  UiArgs args;
  args.i32 = spec.i32;
  args.f32 = spec.f32;
  args.text = spec.text;
  return args;
}

CommandSpec command_from_ui_args(std::string_view name, const UiArgs& args) {
  CommandSpec spec;
  spec.name.assign(name);
  spec.i32 = args.i32;
  spec.f32 = args.f32;
  spec.text = args.text;
  // Команда уже принята и передана в UI: сомнений в ней нет, диагностика
  // роутера (reason) в UiArgs не входит.
  spec.confidence = 1.0f;
  spec.reason = "ui_args";
  spec.fallback = false;
  return spec;
}

CommandRouter::CommandRouter(MlClient& client, IntentClassifierConfig classifier_config,
                             CommandRouterConfig config)
    : classifier_(client, classifier_config), config_(config) {}

void CommandRouter::configure(const MlConfig& config) {
  classifier_.configure(config);
  if (!classifier_.ml_active()) {
    // Выключенный ML не должен оставить текст, к которому привяжется чужой
    // ответ после повторного включения.
    pending_text_.clear();
    has_pending_text_ = false;
  }
}

CommandSpec CommandRouter::route(const IntentQuery& query) {
  const std::size_t before = classifier_.pending_size();
  const IntentClassification classification = classifier_.classify(query);
  if (classifier_.pending_size() > before) {
    // Запрос классификатора ушёл в очередь: запоминаем текст, чтобы poll()
    // достроил команду на тех же аргументах с намерением модели.
    pending_text_ = query.text;
    has_pending_text_ = true;
  }
  return make_command(query.text, classification, config_);
}

bool CommandRouter::poll(Tick current_tick, CommandSpec& out) {
  const std::size_t before = classifier_.pending_size();
  IntentClassification classification;
  const bool accepted = classifier_.poll(current_tick, classification);
  // Классификатор держит не больше одного запроса, поэтому любой разобранный
  // ответ снимает ровно одну ожидающую запись.
  const bool consumed = classifier_.pending_size() < before;

  // Без запомненного текста аргументы не восстановить (например, ответ
  // пришёл после cancel_stale) — безопаснее оставить fallback вызывающего.
  if (!has_pending_text_) {
    return false;
  }
  // Ответа ещё нет: ожидание сохраняется до следующего poll().
  if (!consumed) {
    return false;
  }

  const std::string text = std::move(pending_text_);
  pending_text_.clear();
  has_pending_text_ = false;

  // Ответ обработан, но не принят (устарел/ошибка/низкая уверенность):
  // ожидание снято, вызывающий сохраняет свой локальный fallback.
  if (!accepted) {
    return false;
  }
  CommandSpec spec = make_command(text, classification, config_);
  if (spec.fallback) {
    // Ответ модели не прошёл порог роутера — то же поведение, что у
    // IntentClassifier::poll().
    return false;
  }
  out = std::move(spec);
  return true;
}

void CommandRouter::cancel_stale(Tick current_tick) {
  classifier_.cancel_stale(current_tick);
  pending_text_.clear();
  has_pending_text_ = false;
}

} // namespace nd
