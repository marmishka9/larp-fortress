#pragma once

// ---------------------------------------------------------------------------
// src/ml/ml_config.hpp — нормализация и валидация nd::MlConfig.
//
// Контракт include/contracts/ml.hpp морозится отдельно и методов в MlConfig не
// несёт, поэтому проверки живут свободными функциями зоны src/ml/**:
//   * пустой/пробельный base_url (или model) означает «ML выключен»;
//   * timeout_ms/max_tokens/temperature зажимаются в разумные границы;
//   * ml_config_valid() отвечает, можно ли безопасно формировать запрос, а
//     ml_config_active() — включён ли ML для конкретной задачи.
//
// Заголовок header-only: им пользуются dialogue/client без отдельной цели CMake
// и без зависимости от порядка add_subdirectory внутри модуля ml.
//
// Зона: src/ml/** (AGENTS.md §2).
// ---------------------------------------------------------------------------

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "contracts/ml.hpp"

namespace nd {

// Границы, в которых конфиг считается рабочим. Значения совпадают с
// docs/ML.md §2 (timeout 4000 мс, max_tokens 300, temperature 0.7).
inline constexpr std::int32_t kMlDefaultTimeoutMs = 4000;
inline constexpr std::int32_t kMlMinTimeoutMs = 100;
inline constexpr std::int32_t kMlMaxTimeoutMs = 120000;

inline constexpr std::int32_t kMlDefaultMaxTokens = 300;
inline constexpr std::int32_t kMlMinMaxTokens = 1;
inline constexpr std::int32_t kMlMaxMaxTokens = 8192;

inline constexpr float kMlDefaultTemperature = 0.7f;
inline constexpr float kMlMinTemperature = 0.0f;
inline constexpr float kMlMaxTemperature = 2.0f;

// Пробельный символ в base_url/model (settings.json часто приносит хвостовой
// перевод строки). Локаль не используется: набор фиксирован.
constexpr bool ml_is_space(char symbol) noexcept {
  return symbol == ' ' || symbol == '\t' || symbol == '\n' || symbol == '\r';
}

// true, если строка пуста или состоит только из пробельных символов.
inline bool ml_text_blank(std::string_view text) noexcept {
  for (const char symbol : text) {
    if (!ml_is_space(symbol)) {
      return false;
    }
  }
  return true;
}

// Обрезает пробельные символы по краям.
inline std::string ml_trim(std::string_view text) {
  std::size_t begin = 0;
  std::size_t end = text.size();
  while (begin < end && ml_is_space(text[begin])) {
    ++begin;
  }
  while (end > begin && ml_is_space(text[end - 1])) {
    --end;
  }
  return std::string(text.substr(begin, end - begin));
}

// Все поля в допустимых границах и адрес/модель заданы. `enabled` здесь не
// проверяется: выключенный, но корректный конфиг тоже «valid» — включён ли ML,
// решают ml_config_active() и вызывающий код.
inline bool ml_config_valid(const MlConfig& cfg) noexcept {
  return !ml_text_blank(cfg.base_url) && !ml_text_blank(cfg.model) &&
         cfg.timeout_ms >= kMlMinTimeoutMs && cfg.timeout_ms <= kMlMaxTimeoutMs &&
         cfg.max_tokens >= kMlMinMaxTokens && cfg.max_tokens <= kMlMaxMaxTokens &&
         std::isfinite(cfg.temperature) && cfg.temperature >= kMlMinTemperature &&
         cfg.temperature <= kMlMaxTemperature;
}

// Включён ли ML для конкретной задачи: конфиг валиден, enabled=true и задача
// разрешена в tasks. Одна проверка для DialogueService и тестов.
inline bool ml_config_active(const MlConfig& cfg, MlTask task) noexcept {
  return cfg.enabled && ml_config_valid(cfg) && cfg.tasks[ml_task_index(task)];
}

// Приводит конфиг в допустимый вид и возвращает копию:
//   * base_url/model обрезаются по краям;
//   * пустой base_url или model => enabled = false (ML off, сеть не трогается);
//   * timeout_ms/max_tokens/temperature зажимаются в границы, NaN => default.
inline MlConfig ml_config_normalized(MlConfig cfg) {
  cfg.base_url = ml_trim(cfg.base_url);
  cfg.model = ml_trim(cfg.model);

  if (cfg.timeout_ms <= 0) {
    cfg.timeout_ms = kMlDefaultTimeoutMs;
  } else if (cfg.timeout_ms < kMlMinTimeoutMs) {
    cfg.timeout_ms = kMlMinTimeoutMs;
  } else if (cfg.timeout_ms > kMlMaxTimeoutMs) {
    cfg.timeout_ms = kMlMaxTimeoutMs;
  }

  if (cfg.max_tokens <= 0) {
    cfg.max_tokens = kMlDefaultMaxTokens;
  } else if (cfg.max_tokens < kMlMinMaxTokens) {
    cfg.max_tokens = kMlMinMaxTokens;
  } else if (cfg.max_tokens > kMlMaxMaxTokens) {
    cfg.max_tokens = kMlMaxMaxTokens;
  }

  if (!std::isfinite(cfg.temperature)) {
    cfg.temperature = kMlDefaultTemperature;
  } else if (cfg.temperature < kMlMinTemperature) {
    cfg.temperature = kMlMinTemperature;
  } else if (cfg.temperature > kMlMaxTemperature) {
    cfg.temperature = kMlMaxTemperature;
  }

  // Пустой адрес или модель не дают сформировать запрос: ML считается
  // выключенным, поэтому ни DialogueService, ни HttpMlClient не пойдут в сеть.
  if (cfg.base_url.empty() || cfg.model.empty()) {
    cfg.enabled = false;
  }
  return cfg;
}

} // namespace nd
