#pragma once

// ---------------------------------------------------------------------------
// src/ml/classify/intent_classifier.hpp — ML-классификатор намерений с
// детерминированным локальным fallback (M10-ML-02).
//
// Слой поверх контрактного nd::MlClient (include/contracts/ml.hpp):
//   * намерение (dig/build/haul/trade/attack/idle) запрашивается у модели,
//     только если ML включён и задача разрешена;
//   * classify() всегда возвращает результат немедленно: попадание в кэш или
//     детерминированный fallback по ключевым словам; запрос модели ставится в
//     очередь MlClient и «догоняет» через poll();
//   * низкая уверенность (< confidence_threshold) остаётся в fallback, высокая
//     становится результатом модели;
//   * кэш — LRU с жёстким лимитом; ключ включает модель, промпт, задачу и
//     tick-политику (бакет tick), поэтому попадание не зависит от порядка
//     вставки;
//   * cancel_stale()/poll() отбрасывают ответы старше окна относительно
//     текущего tick (при stale_window_ticks == 0 — всё, что старше текущего).
//
// ML опционален: при выключенном/недоступном клиенте результат всегда
// локальный и детерминированный, сеть не трогается.
//
// Зона: src/ml/classify/** (AGENTS.md §2). Публичный API контракта —
// include/contracts/ml.hpp; этот заголовок — API зоны. Зависимостей из
// src/<другой модуль>/** нет: работа идёт только через MlClient.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <deque>
#include <list>
#include <string>
#include <string_view>
#include <unordered_map>

#include "contracts/core.hpp"
#include "contracts/ml.hpp"

namespace nd {

// Намерение игрока/жителя. Порядок фиксирован: он же tie-breaker fallback.
enum class Intent : std::uint8_t {
  Dig = 0,
  Build = 1,
  Haul = 2,
  Trade = 3,
  Attack = 4,
  Idle = 5,
};

inline constexpr std::size_t kIntentCount = 6;

constexpr std::size_t intent_index(Intent intent) noexcept {
  switch (intent) {
  case Intent::Dig:
    return 0;
  case Intent::Build:
    return 1;
  case Intent::Haul:
    return 2;
  case Intent::Trade:
    return 3;
  case Intent::Attack:
    return 4;
  case Intent::Idle:
    return 5;
  }
  return 0;
}

// Стабильное имя намерения ("dig", "build", ...). Никогда не nullptr.
const char* intent_name(Intent intent) noexcept;

// Разбор имени намерения (без учёта регистра ASCII). false — имя неизвестно.
bool intent_from_name(std::string_view name, Intent& out) noexcept;

// Откуда взялся результат: локальные правила, модель или кэш модели.
enum class ClassificationSource : std::uint8_t {
  Fallback = 0, // детерминированные локальные правила
  Model = 1,    // свежий ответ модели выше порога уверенности
  Cache = 2,    // ранее полученный ответ модели выше порога
};

const char* classification_source_name(ClassificationSource source) noexcept;

// Запрос на классификацию. `created_tick` — tick, на котором текст возник;
// участвует и в ключе кэша (бакет), и в проверке устаревания.
struct IntentQuery {
  std::string text;
  Tick created_tick = 0;
};

// Результат классификации. `reason` объясняет fallback (совпавшее слово) либо
// помечает источник ("model"/"cache"); он детерминирован и пригоден для логов.
struct IntentClassification {
  Intent intent = Intent::Idle;
  float confidence = 0.0f;
  ClassificationSource source = ClassificationSource::Fallback;
  std::string reason;
};

// Настройки зоны классификатора. MlConfig (включение, модель, задачи, base_url)
// задаётся отдельно через configure().
struct IntentClassifierConfig {
  // Задача MlClient, которой уходит классификация намерений.
  MlTask task = MlTask::ActionForecast;
  // Порог уверенности: модель ниже порога заменяется fallback.
  float confidence_threshold = 0.6f;
  // Жёсткий лимит записей LRU-кэша; 0 выключает кэш.
  std::size_t cache_limit = 64;
  // Окно устаревания ответа в тиках относительно текущего tick.
  // 0 — строго «created_tick < current_tick считается устаревшим».
  Tick stale_window_ticks = 200;
  // Политика tick для ключа кэша: бакет = created_tick / cache_bucket_ticks.
  // По умолчанию 0: намерение текста не зависит от tick, поэтому ключ без
  // бакета экономит сетевые запросы. Тесты/вызывающие, которым нужен бакет,
  // задают его явно.
  Tick cache_bucket_ticks = 0;
};

// Детерминированный локальный fallback по ключевым словам/структуре запроса.
// Чистая функция: одинаковый текст всегда даёт одинаковый результат. Если
// совпадений нет — Intent::Idle с нулевой уверенностью.
IntentClassification classify_fallback(std::string_view text);

// Обёртка над MlClient с LRU-кэшем и fallback.
//
// Владение: MlClient живёт у вызывающего и должен пережить классификатор.
// Все методы вызываются из потока симуляции/UI (как и методы MlClient).
class IntentClassifier {
public:
  explicit IntentClassifier(MlClient& client, IntentClassifierConfig config = {});
  ~IntentClassifier() = default;

  IntentClassifier(const IntentClassifier&) = delete;
  IntentClassifier& operator=(const IntentClassifier&) = delete;

  // Запоминает MlConfig для гейтинга и ключа кэша. MlClient конфигурируется
  // владельцем отдельно; классификатор его не перенастраивает. При выключении
  // ML очередь ожидающих запросов сбрасывается.
  void configure(const MlConfig& config);

  const MlConfig& ml_config() const noexcept {
    return ml_config_;
  }
  const IntentClassifierConfig& config() const noexcept {
    return config_;
  }

  // Истинно, если ML включён, base_url задан и задача разрешена.
  bool ml_active() const noexcept;

  // Немедленный результат: попадание в LRU-кэш выше порога — Cache, иначе
  // детерминированный fallback. Не больше одного запроса классификатора в
  // полёте: пока pending_ не пуст, а также во время resync после cancel_stale,
  // новый запрос не ставится в очередь (дубли по одному ключу невозможны).
  IntentClassification classify(const IntentQuery& query);

  // Неблокирующий разбор ответов MlClient. Возвращает true только для свежего
  // валидного ответа модели с уверенностью >= порога; out заполняется и
  // источник = Model. Устаревшие, ошибочные и низкоуверенные ответы
  // отбрасываются (низкоуверенные валидные кладутся в кэш), результат — false:
  // вызывающий сохраняет ранее полученный fallback. После cancel_stale первый
  // вызов дренирует очередь клиента до пустого poll() и возвращает false.
  bool poll(Tick current_tick, IntentClassification& out);

  // Пробрасывает отмену в MlClient, сбрасывает ожидающие запросы и включает
  // режим resync: пока клиент не вернёт пустой poll(), новые enqueue запрещены,
  // а все пришедшие результаты отбрасываются. Это не даёт старому ответу
  // привязаться к новому запросу при различных окнах устаревания.
  void cancel_stale(Tick current_tick);

  std::size_t cache_size() const noexcept {
    return cache_.size();
  }
  std::size_t pending_size() const noexcept {
    return pending_.size();
  }

private:
  struct PendingQuery {
    Tick created_tick = 0;
    std::string key; // ключ кэша, под которым сохранить ответ модели
  };

  struct CacheNode {
    Intent intent = Intent::Idle;
    float confidence = 0.0f;
    std::list<std::string>::iterator order_it{};
  };

  struct CachedResponse {
    Intent intent = Intent::Idle;
    float confidence = 0.0f;
  };

  std::string make_cache_key(const IntentQuery& query) const;
  bool cache_enabled() const noexcept;
  bool cache_get(const std::string& key, CachedResponse& out);
  void cache_put(const std::string& key, Intent intent, float confidence);
  bool has_pending(const std::string& key) const;

  MlClient* client_ = nullptr;
  MlConfig ml_config_{};
  IntentClassifierConfig config_{};

  std::deque<PendingQuery> pending_;
  // true — после cancel_stale: дренируем клиент, новые enqueue запрещены.
  bool resync_needed_ = false;

  // LRU: front — самый свежий по обращению, back — кандидат на вытеснение.
  std::list<std::string> cache_order_;
  std::unordered_map<std::string, CacheNode> cache_;
};

} // namespace nd
