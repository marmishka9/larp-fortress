#pragma once

// ---------------------------------------------------------------------------
// src/ml/dialogue/dialogue_service.hpp — ML-диалоги жителей (M10-ML-04).
//
// Слой поверх контрактного nd::MlClient (include/contracts/ml.hpp):
//   * реплика NPC запрашивается у модели (задача MlTask::DialogueText), только
//     если ML включён, base_url задан и задача разрешена;
//   * speak() всегда возвращает результат немедленно: попадание в кэш или
//     детерминированный fallback-банк реплик; запрос модели ставится в очередь
//     MlClient и «догоняет» через poll();
//   * низкая уверенность (< confidence_threshold) остаётся в fallback, высокая
//     становится репликой модели — так же, как в IntentClassifier (M10-ML-02);
//   * промпт собирается из имени, роли, настроения (Mood из sim.hpp) и события;
//     секреты (api_key/base_url/пути) в промпт не попадают;
//   * кэш — LRU с жёстким лимитом; ключ включает модель, задачу, язык, имя,
//     роль, тон и событие, поэтому попадание не зависит от порядка вставки;
//   * cancel_stale()/poll() отбрасывают ответы старше окна относительно
//     текущего tick (при stale_window_ticks == 0 — всё, что старше текущего).
//
// ML опционален: при выключенном/недоступном клиенте результат всегда
// локальный и детерминированный, сеть не трогается.
//
// Зона: src/ml/dialogue/** (AGENTS.md §2). Публичный API контракта —
// include/contracts/ml.hpp и include/contracts/sim.hpp; этот заголовок — API
// зоны. Зависимостей из src/<другой модуль>/** нет: работа идёт только через
// MlClient и структуры контрактов.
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
#include "contracts/sim.hpp"

namespace nd {

// Настроение реплики, выведенное из Mood (sim.hpp). Порядок фиксирован: он же
// индекс в таблице fallback-банка.
enum class DialogueTone : std::uint8_t {
  Neutral = 0,
  Cheerful = 1,
  Grim = 2,
  Stressed = 3,
};

inline constexpr std::size_t kDialogueToneCount = 4;

constexpr std::size_t dialogue_tone_index(DialogueTone tone) noexcept {
  switch (tone) {
  case DialogueTone::Neutral:
    return 0;
  case DialogueTone::Cheerful:
    return 1;
  case DialogueTone::Grim:
    return 2;
  case DialogueTone::Stressed:
    return 3;
  }
  return 0;
}

// Стабильное имя тона ("neutral", "cheerful", ...). Никогда не nullptr.
const char* dialogue_tone_name(DialogueTone tone) noexcept;

// Язык реплики/промпта. Fallback-банк содержит обе локализации; выбор
// детерминирован и задаётся конфигом.
enum class DialogueLanguage : std::uint8_t {
  Ru = 0,
  En = 1,
};

// Откуда взялась реплика: локальный банк, свежий ответ модели или кэш модели.
enum class DialogueSource : std::uint8_t {
  Fallback = 0, // детерминированный локальный банк реплик
  Model = 1,    // свежий ответ модели выше порога уверенности
  Cache = 2,    // ранее полученный ответ модели выше порога
};

const char* dialogue_source_name(DialogueSource source) noexcept;

// Вход для реплики. `speaker_name`, `role` и `event` — уже отформатированные
// строки для показа (имя жителя, роль/профессия, описание события/контекста).
// `created_tick` — tick возникновения события; участвует в проверке
// устаревания ответа.
struct DialogueInput {
  std::string speaker_name;
  std::string role;
  Mood mood{};
  std::string event;
  Tick created_tick = 0;
};

// Готовая реплика. `reason` объясняет fallback (тон) либо помечает источник
// ("model"/"cache"); он детерминирован и пригоден для логов.
struct DialogueLine {
  std::string text;
  DialogueTone tone = DialogueTone::Neutral;
  float confidence = 0.0f;
  DialogueSource source = DialogueSource::Fallback;
  std::string reason;
};

// Настройки зоны диалогов. MlConfig (включение, модель, задачи, base_url)
// задаётся отдельно через configure().
struct DialogueServiceConfig {
  // Задача MlClient, которой уходит генерация реплик.
  MlTask task = MlTask::DialogueText;
  // Порог уверенности: модель ниже порога заменяется fallback.
  float confidence_threshold = 0.6f;
  // Жёсткий лимит записей LRU-кэша; 0 выключает кэш.
  std::size_t cache_limit = 64;
  // Окно устаревания ответа в тиках относительно текущего tick.
  // 0 — строго «created_tick < current_tick считается устаревшим».
  Tick stale_window_ticks = 200;
  // Язык fallback-банка и подсказка модели.
  DialogueLanguage language = DialogueLanguage::Ru;
  // Максимальная длина события в байтах в промпте (0 — без ограничения).
  // Ограничение держит запрос компактным и убирает риск раздувания контекста.
  std::size_t max_event_chars = 512;
};

// Тон реплики по настроению. Детерминирован: стресс важнее общего настроения,
// затем идут положительное и отрицательное настроение.
DialogueTone dialogue_tone(const Mood& mood) noexcept;

// Детерминированный локальный банк реплик по тону и языку. Чистая функция:
// одинаковый вход всегда даёт одинаковый текст. Выбор внутри тона основан на
// стабильном хэше имени/роли/события, поэтому не зависит от вызовов.
DialogueLine dialogue_fallback(const DialogueInput& input, DialogueLanguage language);

// Сборка JSON-промпта для MlClient. Содержит только имя, роль, тон,
// настроение и (усечённое) событие; секреты конфигурации сюда не попадают.
std::string build_dialogue_payload(const DialogueInput& input, DialogueLanguage language,
                                   std::size_t max_event_chars = 512);

// Обёртка над MlClient с LRU-кэшем и fallback-банком.
//
// Владение: MlClient живёт у вызывающего и должен пережить сервис.
// Все методы вызываются из потока симуляции/UI (как и методы MlClient).
class DialogueService {
public:
  explicit DialogueService(MlClient& client, DialogueServiceConfig config = {});
  ~DialogueService() = default;

  DialogueService(const DialogueService&) = delete;
  DialogueService& operator=(const DialogueService&) = delete;

  // Запоминает MlConfig для гейтинга и ключа кэша. Конфиг нормализуется
  // (src/ml/ml_config.hpp): пустой/пробельный base_url или пустая модель
  // означают «ML off». MlClient конфигурируется владельцем отдельно; сервис его
  // не перенастраивает. При выключении ML очередь ожидающих запросов
  // сбрасывается.
  void configure(const MlConfig& config);

  const MlConfig& ml_config() const noexcept {
    return ml_config_;
  }
  const DialogueServiceConfig& config() const noexcept {
    return config_;
  }

  // Истинно, если ML включён, конфиг валиден (base_url/модель/границы) и задача
  // разрешена.
  bool ml_active() const noexcept;

  // Немедленная реплика: попадание в LRU-кэш выше порога — Cache, иначе
  // детерминированный fallback. Не больше одного запроса в полёте: пока
  // pending_ не пуст, а также во время resync после cancel_stale, новый запрос
  // не ставится в очередь (дубли по одному ключу невозможны).
  DialogueLine speak(const DialogueInput& input);

  // Неблокирующий разбор ответов MlClient. Возвращает true только для свежего
  // валидного ответа модели с уверенностью >= порога; out заполняется и
  // источник = Model. Устаревшие, ошибочные и низкоуверенные ответы
  // отбрасываются (низкоуверенные валидные кладутся в кэш), результат — false:
  // вызывающий сохраняет ранее полученный fallback. После cancel_stale первый
  // вызов дренирует очередь клиента до пустого poll() и возвращает false.
  bool poll(Tick current_tick, DialogueLine& out);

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
    DialogueTone tone = DialogueTone::Neutral;
  };

  struct CacheNode {
    std::string text;
    float confidence = 0.0f;
    DialogueTone tone = DialogueTone::Neutral;
    std::list<std::string>::iterator order_it{};
  };

  struct CachedResponse {
    std::string text;
    float confidence = 0.0f;
    DialogueTone tone = DialogueTone::Neutral;
  };

  std::string make_cache_key(const DialogueInput& input) const;
  bool cache_enabled() const noexcept;
  bool cache_get(const std::string& key, CachedResponse& out);
  void cache_put(const std::string& key, std::string text, float confidence, DialogueTone tone);
  bool has_pending(const std::string& key) const;

  MlClient* client_ = nullptr;
  MlConfig ml_config_{};
  DialogueServiceConfig config_{};

  std::deque<PendingQuery> pending_;
  // true — после cancel_stale: дренируем клиент, новые enqueue запрещены.
  bool resync_needed_ = false;

  // LRU: front — самый свежий по обращению, back — кандидат на вытеснение.
  std::list<std::string> cache_order_;
  std::unordered_map<std::string, CacheNode> cache_;
};

} // namespace nd
