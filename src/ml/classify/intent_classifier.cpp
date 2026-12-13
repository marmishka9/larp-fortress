#include "intent_classifier.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <utility>

namespace nd {

namespace {

struct Keyword {
  Intent intent;
  const char* word;
};

// Ключевые слова fallback. Порядок внутри таблицы не влияет на выбор намерения
// (он определяется суммой совпадений и фиксированным tie-breaker по индексу),
// но определяет, какое слово попадёт в reason как «первое совпавшее».
constexpr Keyword kKeywords[] = {
    {Intent::Dig, "dig"},       {Intent::Dig, "mine"},         {Intent::Dig, "mining"},
    {Intent::Dig, "tunnel"},    {Intent::Dig, "excavate"},     {Intent::Dig, "коп"},
    {Intent::Dig, "копать"},    {Intent::Dig, "шахт"},         {Intent::Dig, "туннел"},
    {Intent::Dig, "рыть"},

    {Intent::Build, "build"},   {Intent::Build, "construct"},  {Intent::Build, "wall"},
    {Intent::Build, "bridge"},  {Intent::Build, "foundation"}, {Intent::Build, "строй"},
    {Intent::Build, "постро"},  {Intent::Build, "стен"},       {Intent::Build, "мост"},

    {Intent::Haul, "haul"},     {Intent::Haul, "carry"},       {Intent::Haul, "transport"},
    {Intent::Haul, "deliver"},  {Intent::Haul, "тащ"},         {Intent::Haul, "нест"},
    {Intent::Haul, "перенес"},  {Intent::Haul, "достав"},      {Intent::Haul, "перемест"},

    {Intent::Trade, "trade"},   {Intent::Trade, "buy"},        {Intent::Trade, "sell"},
    {Intent::Trade, "barter"},  {Intent::Trade, "market"},     {Intent::Trade, "торг"},
    {Intent::Trade, "куп"},     {Intent::Trade, "прода"},      {Intent::Trade, "обмен"},

    {Intent::Attack, "attack"}, {Intent::Attack, "fight"},     {Intent::Attack, "kill"},
    {Intent::Attack, "shoot"},  {Intent::Attack, "strike"},    {Intent::Attack, "raid"},
    {Intent::Attack, "атак"},   {Intent::Attack, "уби"},       {Intent::Attack, "стрел"},
    {Intent::Attack, "бой"},    {Intent::Attack, "напад"},

    {Intent::Idle, "wait"},     {Intent::Idle, "idle"},        {Intent::Idle, "rest"},
    {Intent::Idle, "sleep"},    {Intent::Idle, "ждать"},       {Intent::Idle, "отдых"},
    {Intent::Idle, "спать"},    {Intent::Idle, "стоять"},
};

constexpr Intent kIntentOrder[kIntentCount] = {
    Intent::Dig, Intent::Build, Intent::Haul, Intent::Trade, Intent::Attack, Intent::Idle,
};

bool is_word_byte(char symbol) noexcept {
  const auto value = static_cast<unsigned char>(symbol);
  // Байты UTF-8 (>= 0x80) считаем частью слова, иначе кириллица ломала бы
  // границы совпадений.
  return std::isalnum(value) != 0 || value >= 0x80;
}

std::string ascii_lower(std::string_view text) {
  std::string lowered(text);
  for (char& symbol : lowered) {
    const auto value = static_cast<unsigned char>(symbol);
    if (value < 0x80) {
      symbol = static_cast<char>(std::tolower(value));
    }
  }
  return lowered;
}

std::size_t count_occurrences(std::string_view haystack, std::string_view needle) {
  if (needle.empty() || haystack.size() < needle.size()) {
    return 0;
  }
  std::size_t count = 0;
  std::size_t position = 0;
  while (position + needle.size() <= haystack.size()) {
    const auto found = haystack.find(needle, position);
    if (found == std::string_view::npos) {
      break;
    }
    const std::size_t after = found + needle.size();
    const bool left_ok = found == 0 || !is_word_byte(haystack[found - 1]);
    const bool right_ok = after >= haystack.size() || !is_word_byte(haystack[after]);
    if (left_ok && right_ok) {
      ++count;
      position = after;
    } else {
      position = found + 1;
    }
  }
  return count;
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

std::string build_payload(std::string_view text) {
  std::string payload = "{\"schema\":\"intent/v1\",\"text\":";
  append_json_string(payload, text);
  payload += ",\"labels\":[\"dig\",\"build\",\"haul\",\"trade\",\"attack\",\"idle\"]}";
  return payload;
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

// Достаёт "intent" и "confidence" из JSON-ответа модели. Терпит лишний текст
// вокруг (провайдер мог обернуть JSON), но требует валидное имя намерения.
// Отсутствующий confidence трактуется как 0.0: результат уйдёт в fallback.
bool parse_model_response(const std::string& json, Intent& intent, float& confidence) {
  const auto intent_key = json.find("\"intent\"");
  if (intent_key == std::string::npos) {
    return false;
  }
  const auto intent_colon = json.find(':', intent_key + 8);
  if (intent_colon == std::string::npos) {
    return false;
  }
  const auto name_begin = json.find('"', intent_colon + 1);
  if (name_begin == std::string::npos) {
    return false;
  }
  const auto name_end = json.find('"', name_begin + 1);
  if (name_end == std::string::npos) {
    return false;
  }
  Intent parsed = Intent::Idle;
  const std::string_view name =
      std::string_view(json).substr(name_begin + 1, name_end - name_begin - 1);
  if (!intent_from_name(name, parsed)) {
    return false;
  }

  const auto confidence_key = json.find("\"confidence\"");
  if (confidence_key == std::string::npos) {
    intent = parsed;
    confidence = 0.0f;
    return true;
  }
  const auto confidence_colon = json.find(':', confidence_key + 12);
  if (confidence_colon == std::string::npos) {
    return false;
  }
  std::size_t position = confidence_colon + 1;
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
  intent = parsed;
  confidence = normalized;
  return true;
}

} // namespace

const char* intent_name(Intent intent) noexcept {
  switch (intent) {
  case Intent::Dig:
    return "dig";
  case Intent::Build:
    return "build";
  case Intent::Haul:
    return "haul";
  case Intent::Trade:
    return "trade";
  case Intent::Attack:
    return "attack";
  case Intent::Idle:
    return "idle";
  }
  return "idle";
}

bool intent_from_name(std::string_view name, Intent& out) noexcept {
  for (const Intent candidate : kIntentOrder) {
    const std::string_view expected = intent_name(candidate);
    if (name.size() != expected.size()) {
      continue;
    }
    bool equal = true;
    for (std::size_t index = 0; index < name.size(); ++index) {
      auto left = static_cast<unsigned char>(name[index]);
      auto right = static_cast<unsigned char>(expected[index]);
      if (left < 0x80) {
        left = static_cast<unsigned char>(std::tolower(left));
      }
      if (right < 0x80) {
        right = static_cast<unsigned char>(std::tolower(right));
      }
      if (left != right) {
        equal = false;
        break;
      }
    }
    if (equal) {
      out = candidate;
      return true;
    }
  }
  return false;
}

const char* classification_source_name(ClassificationSource source) noexcept {
  switch (source) {
  case ClassificationSource::Fallback:
    return "fallback";
  case ClassificationSource::Model:
    return "model";
  case ClassificationSource::Cache:
    return "cache";
  }
  return "fallback";
}

IntentClassification classify_fallback(std::string_view text) {
  const std::string lowered = ascii_lower(text);

  std::array<std::size_t, kIntentCount> scores{};
  std::array<const char*, kIntentCount> first_word{};
  for (const Keyword& keyword : kKeywords) {
    const std::size_t hits = count_occurrences(lowered, keyword.word);
    if (hits == 0) {
      continue;
    }
    const std::size_t index = intent_index(keyword.intent);
    scores[index] += hits;
    if (first_word[index] == nullptr) {
      first_word[index] = keyword.word;
    }
  }

  // Tie-breaker детерминирован: строгое ">" сохраняет самый ранний индекс при
  // равном счёте (Dig раньше Build и т.д.).
  std::size_t best_index = intent_index(Intent::Idle);
  std::size_t best_score = 0;
  for (std::size_t index = 0; index < kIntentCount; ++index) {
    if (scores[index] > best_score) {
      best_score = scores[index];
      best_index = index;
    }
  }

  IntentClassification result;
  result.source = ClassificationSource::Fallback;
  if (best_score == 0) {
    result.intent = Intent::Idle;
    result.confidence = 0.0f;
    result.reason = "rules: no keywords -> idle";
    return result;
  }

  result.intent = kIntentOrder[best_index];
  result.confidence = std::min(0.9f, 0.5f + 0.1f * static_cast<float>(best_score));
  result.reason = "rules: ";
  result.reason += intent_name(result.intent);
  result.reason += " matched '";
  result.reason += first_word[best_index];
  result.reason += "' (score ";
  result.reason += std::to_string(best_score);
  result.reason += ")";
  return result;
}

IntentClassifier::IntentClassifier(MlClient& client, IntentClassifierConfig config)
    : client_(&client), config_(config) {}

void IntentClassifier::configure(const MlConfig& config) {
  const bool was_active = ml_active();
  ml_config_ = config;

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

bool IntentClassifier::ml_active() const noexcept {
  if (!ml_config_.enabled || ml_config_.base_url.empty()) {
    return false;
  }
  return ml_config_.tasks[ml_task_index(config_.task)];
}

std::string IntentClassifier::make_cache_key(const IntentQuery& query) const {
  const Tick bucket =
      config_.cache_bucket_ticks == 0 ? 0 : query.created_tick / config_.cache_bucket_ticks;

  std::string key;
  key += std::to_string(static_cast<unsigned long long>(ml_task_index(config_.task)));
  key.push_back('\x1f');
  key += ml_config_.model;
  key.push_back('\x1f');
  key += std::to_string(static_cast<unsigned long long>(bucket));
  key.push_back('\x1f');
  key += query.text;
  return key;
}

bool IntentClassifier::cache_enabled() const noexcept {
  return ml_config_.cache && config_.cache_limit > 0;
}

bool IntentClassifier::cache_get(const std::string& key, CachedResponse& out) {
  if (!cache_enabled()) {
    return false;
  }
  const auto found = cache_.find(key);
  if (found == cache_.end()) {
    return false;
  }
  cache_order_.splice(cache_order_.begin(), cache_order_, found->second.order_it);
  out.intent = found->second.intent;
  out.confidence = found->second.confidence;
  return true;
}

void IntentClassifier::cache_put(const std::string& key, Intent intent, float confidence) {
  if (!cache_enabled()) {
    return;
  }
  const auto found = cache_.find(key);
  if (found != cache_.end()) {
    found->second.intent = intent;
    found->second.confidence = confidence;
    cache_order_.splice(cache_order_.begin(), cache_order_, found->second.order_it);
    return;
  }
  while (cache_.size() >= config_.cache_limit) {
    const std::string& victim = cache_order_.back();
    cache_.erase(victim);
    cache_order_.pop_back();
  }
  cache_order_.push_front(key);
  cache_.emplace(key, CacheNode{intent, confidence, cache_order_.begin()});
}

IntentClassification IntentClassifier::classify(const IntentQuery& query) {
  // Выключенный/недоступный ML — всегда локальный детерминированный результат.
  if (!ml_active()) {
    return classify_fallback(query.text);
  }

  const std::string key = make_cache_key(query);
  CachedResponse cached;
  if (cache_get(key, cached)) {
    if (cached.confidence >= config_.confidence_threshold) {
      IntentClassification result;
      result.intent = cached.intent;
      result.confidence = cached.confidence;
      result.source = ClassificationSource::Cache;
      result.reason = "cache";
      return result;
    }
    // Низкоуверенный кэш не перекрывает fallback и не порождает новый запрос.
    return classify_fallback(query.text);
  }

  // Один запрос в полёте и без дублей: пока pending_ не пуст или идёт resync
  // после cancel_stale, новый enqueue запрещён, результат — fallback.
  if (resync_needed_) {
    return classify_fallback(query.text);
  }
  if (has_pending(key)) {
    return classify_fallback(query.text);
  }
  if (!pending_.empty()) {
    return classify_fallback(query.text);
  }

  MlRequest request;
  request.task = config_.task;
  request.payload_json = build_payload(query.text);
  request.created_tick = query.created_tick;
  client_->enqueue(std::move(request));
  pending_.push_back(PendingQuery{query.created_tick, key});

  return classify_fallback(query.text);
}

bool IntentClassifier::has_pending(const std::string& key) const {
  for (const PendingQuery& pending : pending_) {
    if (pending.key == key) {
      return true;
    }
  }
  return false;
}

bool IntentClassifier::poll(Tick current_tick, IntentClassification& out) {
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

    Intent intent = Intent::Idle;
    float confidence = 0.0f;
    if (!parse_model_response(raw.json, intent, confidence)) {
      continue;
    }

    cache_put(pending.key, intent, confidence);
    if (confidence >= config_.confidence_threshold) {
      out.intent = intent;
      out.confidence = confidence;
      out.source = ClassificationSource::Model;
      out.reason = "model";
      return true;
    }
    // Низкая уверенность: результат модели не применяем, fallback вызывающего
    // остаётся в силе.
  }
  return false;
}

void IntentClassifier::cancel_stale(Tick current_tick) {
  client_->cancel_stale(current_tick);
  // Полный сброс атрибуции: даже «свежие» ответы могли быть выстроены в клиенте
  // иначе, чем в pending_ (у HttpMlClient своё окно 200). До пустого poll()
  // результаты отбрасываются, новые enqueue запрещены.
  pending_.clear();
  resync_needed_ = true;
}

} // namespace nd
