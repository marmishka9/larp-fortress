#include "dialogue_service.hpp"

#include <cstdio>
#include <cstdlib>
#include <utility>

#include "ml_config.hpp"

namespace nd {

namespace {

constexpr std::size_t kFallbackPerTone = 4;

// RU-банк реплик по тону. Индексация: [dialogue_tone_index(tone)][вариант].
// Текст нейтрален по механикам: это украшение, а не игровое решение.
constexpr const char* kFallbackRu[kDialogueToneCount][kFallbackPerTone] = {
    // Neutral
    {"Работаем помалу. День ещё не кончился.", "Как скажешь. Я рядом.",
     "Погоди, дай дух перевести.", "Тут тихо. Пока что."},
    // Cheerful
    {"Хороший день, право слово!", "Смотри-ка, всё ладится.", "Эй, не хмурься — прорвёмся!",
     "Я прямо воспрянул духом."},
    // Grim
    {"Что-то невесело нынче.", "Тошно, да и только.", "Не жди от меня улыбки.",
     "Всё катится под откос."},
    // Stressed
    {"Не сейчас, я на взводе!", "Слишком много всего сразу.", "Отойди, дай сосредоточиться!",
     "Ещё немного — и я сорвусь."},
};

// EN-банк реплик по тону. Смысл совпадает с RU-банком.
constexpr const char* kFallbackEn[kDialogueToneCount][kFallbackPerTone] = {
    // Neutral
    {"Steady as she goes. The day's not over yet.", "As you say. I'm here.",
     "Hold on, let me catch my breath.", "Quiet out here. For now."},
    // Cheerful
    {"A fine day, truly!", "Look at that, it's all coming together.",
     "Come on, don't frown — we'll pull through!", "I'm properly cheered up."},
    // Grim
    {"Things feel grim today.", "Sick of it, honestly.", "Don't expect a smile from me.",
     "It's all sliding downhill."},
    // Stressed
    {"Not now, I'm on edge!", "Too much at once, all of it.", "Step back, let me focus!",
     "One more thing and I'll snap."},
};

// FNV-1a: стабильный переносимый хэш для детерминированного выбора реплики.
std::uint64_t fnv1a(std::string_view bytes, std::uint64_t hash) noexcept {
  for (const char raw : bytes) {
    hash ^= static_cast<unsigned char>(raw);
    hash *= 1099511628211ULL;
  }
  return hash;
}

bool is_stale(Tick created_tick, Tick current_tick, Tick window) noexcept {
  if (current_tick <= created_tick) {
    return false;
  }
  return (current_tick - created_tick) > window;
}

void append_json_string(std::string& out, std::string_view value) {
  out.push_back('"');
  for (const char raw : value) {
    const auto symbol = static_cast<unsigned char>(raw);
    switch (raw) {
    case '"':
      out += "\\\"";
      break;
    case '\\':
      out += "\\\\";
      break;
    case '\b':
      out += "\\b";
      break;
    case '\f':
      out += "\\f";
      break;
    case '\n':
      out += "\\n";
      break;
    case '\r':
      out += "\\r";
      break;
    case '\t':
      out += "\\t";
      break;
    default:
      if (symbol < 0x20) {
        char escaped[7] = {};
        std::snprintf(escaped, sizeof(escaped), "\\u%04x", static_cast<unsigned int>(symbol));
        out += escaped;
      } else {
        out.push_back(raw);
      }
      break;
    }
  }
  out.push_back('"');
}

void skip_whitespace(const std::string& text, std::size_t& position) noexcept {
  while (position < text.size()) {
    const char symbol = text[position];
    if (symbol == ' ' || symbol == '\t' || symbol == '\n' || symbol == '\r') {
      ++position;
    } else {
      break;
    }
  }
}

// Достаёт строковое поле из JSON-ответа модели. Терпит лишний текст вокруг,
// поддерживает базовые escape-последовательности. false — поля нет или строка
// не закрыта.
bool parse_string_value(const std::string& json, const char* key, std::string& out) {
  const std::string needle = std::string("\"") + key + "\"";
  const auto key_pos = json.find(needle);
  if (key_pos == std::string::npos) {
    return false;
  }
  const auto colon = json.find(':', key_pos + needle.size());
  if (colon == std::string::npos) {
    return false;
  }
  auto position = json.find('"', colon + 1);
  if (position == std::string::npos) {
    return false;
  }
  ++position;

  std::string value;
  while (position < json.size()) {
    const char symbol = json[position++];
    if (symbol == '"') {
      out = std::move(value);
      return true;
    }
    if (symbol == '\\' && position < json.size()) {
      const char escaped = json[position++];
      switch (escaped) {
      case 'n':
        value.push_back('\n');
        break;
      case 't':
        value.push_back('\t');
        break;
      case 'r':
        value.push_back('\r');
        break;
      case 'b':
        value.push_back('\b');
        break;
      case 'f':
        value.push_back('\f');
        break;
      default:
        value.push_back(escaped);
        break;
      }
      continue;
    }
    value.push_back(symbol);
  }
  return false;
}

// Достаёт реплику модели ("line" либо "text") и уверенность. Отсутствующая
// уверенность трактуется как 0.0: результат уйдёт в fallback. Пустая реплика
// считается невалидной.
bool parse_model_response(const std::string& json, std::string& text, float& confidence) {
  std::string line;
  if (!parse_string_value(json, "line", line) && !parse_string_value(json, "text", line)) {
    return false;
  }
  if (line.empty()) {
    return false;
  }

  confidence = 0.0f;
  const auto confidence_key = json.find("\"confidence\"");
  if (confidence_key != std::string::npos) {
    const auto colon = json.find(':', confidence_key + 12);
    if (colon == std::string::npos) {
      return false;
    }
    std::size_t position = colon + 1;
    skip_whitespace(json, position);
    if (position >= json.size()) {
      return false;
    }
    const char* begin = json.c_str() + position;
    char* end = nullptr;
    const double value = std::strtod(begin, &end);
    if (end == begin) {
      return false;
    }
    float normalized = static_cast<float>(value);
    if (normalized < 0.0f) {
      normalized = 0.0f;
    }
    if (normalized > 1.0f) {
      normalized = 1.0f;
    }
    confidence = normalized;
  }

  text = std::move(line);
  return true;
}

} // namespace

const char* dialogue_tone_name(DialogueTone tone) noexcept {
  switch (tone) {
  case DialogueTone::Neutral:
    return "neutral";
  case DialogueTone::Cheerful:
    return "cheerful";
  case DialogueTone::Grim:
    return "grim";
  case DialogueTone::Stressed:
    return "stressed";
  }
  return "neutral";
}

const char* dialogue_source_name(DialogueSource source) noexcept {
  switch (source) {
  case DialogueSource::Fallback:
    return "fallback";
  case DialogueSource::Model:
    return "model";
  case DialogueSource::Cache:
    return "cache";
  }
  return "fallback";
}

DialogueTone dialogue_tone(const Mood& mood) noexcept {
  if (mood.stress >= 70) {
    return DialogueTone::Stressed;
  }
  if (mood.mood >= 40) {
    return DialogueTone::Cheerful;
  }
  if (mood.mood <= -40) {
    return DialogueTone::Grim;
  }
  return DialogueTone::Neutral;
}

DialogueLine dialogue_fallback(const DialogueInput& input, DialogueLanguage language) {
  const DialogueTone tone = dialogue_tone(input.mood);
  const std::size_t tone_index = dialogue_tone_index(tone);

  std::string identity;
  identity += input.speaker_name;
  identity.push_back('\x1f');
  identity += input.role;
  identity.push_back('\x1f');
  identity += input.event;
  identity.push_back('\x1f');
  identity.push_back(static_cast<char>('0' + tone_index));
  identity.push_back(language == DialogueLanguage::En ? 'e' : 'r');

  const std::uint64_t hash = fnv1a(identity, 1469598103934665603ULL);
  const std::size_t variant = static_cast<std::size_t>(hash % kFallbackPerTone);

  DialogueLine line;
  line.tone = tone;
  line.source = DialogueSource::Fallback;
  line.confidence = 0.0f;
  line.text = language == DialogueLanguage::En ? kFallbackEn[tone_index][variant]
                                               : kFallbackRu[tone_index][variant];
  line.reason = "fallback: tone ";
  line.reason += dialogue_tone_name(tone);
  line.reason += language == DialogueLanguage::En ? " (en)" : " (ru)";
  return line;
}

std::string build_dialogue_payload(const DialogueInput& input, DialogueLanguage language,
                                   std::size_t max_event_chars) {
  std::string event = input.event;
  if (max_event_chars != 0 && event.size() > max_event_chars) {
    event.resize(max_event_chars);
  }

  std::string payload = "{\"schema\":\"dialogue_text/v1\",\"language\":";
  append_json_string(payload, language == DialogueLanguage::En ? "en" : "ru");
  payload += ",\"speaker\":";
  append_json_string(payload, input.speaker_name);
  payload += ",\"role\":";
  append_json_string(payload, input.role);
  payload += ",\"tone\":";
  append_json_string(payload, dialogue_tone_name(dialogue_tone(input.mood)));
  payload += ",\"mood\":{\"mood\":";
  payload += std::to_string(static_cast<int>(input.mood.mood));
  payload += ",\"stress\":";
  payload += std::to_string(static_cast<int>(input.mood.stress));
  payload += "},\"event\":";
  append_json_string(payload, event);
  payload += ",\"response\":{\"line\":\"string\",\"confidence\":\"number 0..1\"}}";
  return payload;
}

DialogueService::DialogueService(MlClient& client, DialogueServiceConfig config)
    : client_(&client), config_(config) {}

void DialogueService::configure(const MlConfig& config) {
  const bool was_active = ml_active();
  // Нормализация: пустой base_url/model выключают ML, а timeout/max_tokens/
  // temperature зажимаются в границы (src/ml/ml_config.hpp). Поэтому «битый»
  // конфиг дальше никогда не дойдёт до enqueue().
  ml_config_ = ml_config_normalized(config);

  // MlConfig.cache=false: LRU не используется и не пополняется.
  if (!ml_config_.cache) {
    cache_.clear();
    cache_order_.clear();
  }

  if (!ml_active()) {
    pending_.clear();
    // Переход в выключенное состояние мог оставить в клиенте готовые ответы;
    // resync гарантирует, что они не привяжутся к будущим запросам.
    if (was_active) {
      resync_needed_ = true;
    }
  }
}

bool DialogueService::ml_active() const noexcept {
  // Один источник истины: пустой/битый конфиг или выключенная задача => ML off,
  // speak() отдаёт детерминированный fallback и не трогает клиент/сеть.
  return ml_config_active(ml_config_, config_.task);
}

std::string DialogueService::make_cache_key(const DialogueInput& input) const {
  std::string key;
  key += std::to_string(static_cast<unsigned long long>(ml_task_index(config_.task)));
  key.push_back('\x1f');
  key += ml_config_.model;
  key.push_back('\x1f');
  key.push_back(config_.language == DialogueLanguage::En ? 'e' : 'r');
  key.push_back('\x1f');
  key += input.speaker_name;
  key.push_back('\x1f');
  key += input.role;
  key.push_back('\x1f');
  const std::size_t tone_index = dialogue_tone_index(dialogue_tone(input.mood));
  key += std::to_string(static_cast<unsigned long long>(tone_index));
  key.push_back('\x1f');
  key += input.event;
  return key;
}

bool DialogueService::cache_enabled() const noexcept {
  return ml_config_.cache && config_.cache_limit > 0;
}

bool DialogueService::cache_get(const std::string& key, CachedResponse& out) {
  if (!cache_enabled()) {
    return false;
  }
  const auto found = cache_.find(key);
  if (found == cache_.end()) {
    return false;
  }
  cache_order_.splice(cache_order_.begin(), cache_order_, found->second.order_it);
  out.text = found->second.text;
  out.confidence = found->second.confidence;
  out.tone = found->second.tone;
  return true;
}

void DialogueService::cache_put(const std::string& key, std::string text, float confidence,
                                DialogueTone tone) {
  if (!cache_enabled()) {
    return;
  }
  const auto found = cache_.find(key);
  if (found != cache_.end()) {
    found->second.text = std::move(text);
    found->second.confidence = confidence;
    found->second.tone = tone;
    cache_order_.splice(cache_order_.begin(), cache_order_, found->second.order_it);
    return;
  }
  while (cache_.size() >= config_.cache_limit) {
    const std::string& victim = cache_order_.back();
    cache_.erase(victim);
    cache_order_.pop_back();
  }
  cache_order_.push_front(key);
  cache_.emplace(key, CacheNode{std::move(text), confidence, tone, cache_order_.begin()});
}

bool DialogueService::has_pending(const std::string& key) const {
  for (const PendingQuery& pending : pending_) {
    if (pending.key == key) {
      return true;
    }
  }
  return false;
}

DialogueLine DialogueService::speak(const DialogueInput& input) {
  // Выключенный/недоступный ML — всегда локальный детерминированный банк.
  if (!ml_active()) {
    return dialogue_fallback(input, config_.language);
  }

  const std::string key = make_cache_key(input);
  CachedResponse cached;
  if (cache_get(key, cached)) {
    if (cached.confidence >= config_.confidence_threshold) {
      DialogueLine result;
      result.text = std::move(cached.text);
      result.tone = cached.tone;
      result.confidence = cached.confidence;
      result.source = DialogueSource::Cache;
      result.reason = "cache";
      return result;
    }
    // Низкоуверенный кэш не перекрывает fallback и не порождает новый запрос.
    return dialogue_fallback(input, config_.language);
  }

  // Один запрос в полёте и без дублей: пока pending_ не пуст или идёт resync
  // после cancel_stale, новый enqueue запрещён, результат — fallback.
  if (resync_needed_ || !pending_.empty() || has_pending(key)) {
    return dialogue_fallback(input, config_.language);
  }

  MlRequest request;
  request.task = config_.task;
  request.payload_json = build_dialogue_payload(input, config_.language, config_.max_event_chars);
  request.created_tick = input.created_tick;
  client_->enqueue(std::move(request));
  pending_.push_back(PendingQuery{input.created_tick, key, dialogue_tone(input.mood)});

  return dialogue_fallback(input, config_.language);
}

bool DialogueService::poll(Tick current_tick, DialogueLine& out) {
  // Resync после cancel_stale: дренируем клиент до пустого poll(), ничего не
  // кэшируем и не атрибутируем. Только после этого разрешены новые enqueue.
  if (resync_needed_) {
    MlResult discarded;
    while (client_->poll(discarded)) {
      // Намеренно игнорируем: старые ответы не должны попасть ни в кэш, ни в
      // новый результат.
    }
    resync_needed_ = false;
    return false;
  }

  MlResult raw;
  while (client_->poll(raw)) {
    if (pending_.empty()) {
      // Ответ без соответствующего запроса (например, очередь сброшена) —
      // отбрасываем: привязать его к tick нельзя.
      continue;
    }
    const PendingQuery pending = pending_.front();
    pending_.pop_front();

    if (is_stale(pending.created_tick, current_tick, config_.stale_window_ticks)) {
      continue;
    }
    if (!raw.ok) {
      continue;
    }

    std::string text;
    float confidence = 0.0f;
    if (!parse_model_response(raw.json, text, confidence)) {
      continue;
    }

    cache_put(pending.key, text, confidence, pending.tone);
    if (confidence >= config_.confidence_threshold) {
      out.text = std::move(text);
      out.tone = pending.tone;
      out.confidence = confidence;
      out.source = DialogueSource::Model;
      out.reason = "model";
      return true;
    }
    // Низкая уверенность: реплику модели не применяем, fallback вызывающего
    // остаётся в силе.
  }
  return false;
}

void DialogueService::cancel_stale(Tick current_tick) {
  client_->cancel_stale(current_tick);
  // Полный сброс атрибуции: даже «свежие» ответы могли быть выстроены в клиенте
  // иначе, чем в pending_. До пустого poll() результаты отбрасываются, новые
  // enqueue запрещены.
  pending_.clear();
  resync_needed_ = true;
}

} // namespace nd
