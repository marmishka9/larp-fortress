#pragma once

// ---------------------------------------------------------------------------
// src/ml/classify/command_router.hpp — роутер текстовых команд (M10-ML-03).
//
// Слой поверх IntentClassifier (M10-ML-02) и его локального fallback:
//   * свободная фраза ("копай туннель на 3 -4 5") превращается в CommandSpec:
//     имя команды ("dig"/"build"/"haul"/"trade"/"attack"/"idle"), целые (x,y,z)
//     и дробные аргументы, исходный текст, уверенность и reason;
//   * намерение берётся у классификатора: локальные правила, кэш/ответ модели
//     (если ML включён) — сеть здесь не трогается, MlClient живёт у
//     вызывающего и подменяется в тестах фейком;
//   * неизвестная фраза (уверенность 0) и уверенность ниже порога роутера
//     дают fallback: fallback=true, name == "fallback", reason объясняет
//     причину; аргументы не заполняются, потому что команда не исполняется;
//   * CommandSpec конвертируется в UiArgs (contracts/ui_bridge.hpp) без потери
//     i32/f32/text; имя команды передаётся отдельно в SimApi::issue_command().
//
// Детерминизм: одинаковый текст + одинаковые настройки + одинаковый источник
// намерения всегда дают одинаковый CommandSpec (включая reason). Без сети:
// route_command() вообще не требует MlClient.
//
// Зона: src/ml/classify/** (AGENTS.md §2). Публичный API контрактов —
// include/contracts/ml.hpp и include/contracts/ui_bridge.hpp; этот заголовок —
// API зоны.
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "contracts/core.hpp"
#include "contracts/ml.hpp"
#include "contracts/ui_bridge.hpp"
#include "intent_classifier.hpp"

namespace nd {

// Имя, которое получает команда в fallback-состоянии.
inline constexpr char kFallbackCommandName[] = "fallback";

// Разобранная команда. Поля:
//   * name — имя намерения ("dig"/"build"/...) либо kFallbackCommandName;
//   * i32 — целые аргументы в порядке появления; первые три — x, y, z
//     (см. command_coords()), поэтому необязательные оси можно не указывать;
//   * f32 — дробные аргументы в порядке появления;
//   * text — исходная фраза (для логов, подсказок и повторного разбора);
//   * confidence — уверенность источника намерения (0..1);
//   * reason — детерминированное объяснение выбора/fallback;
//   * fallback — true, когда команда не распознана или недостоверна.
struct CommandSpec {
  std::string name;
  std::vector<std::int32_t> i32;
  std::vector<float> f32;
  std::string text;
  float confidence = 0.0f;
  std::string reason;
  bool fallback = false;
};

// Координаты команды: первые три i32-аргумента. Недостающие оси — 0.
struct CommandCoords {
  std::int32_t x = 0;
  std::int32_t y = 0;
  std::int32_t z = 0;
};

CommandCoords command_coords(const CommandSpec& spec) noexcept;

// Настройки роутера.
struct CommandRouterConfig {
  // Порог уверенности: ниже него команда уходит в fallback.
  float min_confidence = 0.3f;
  // Лимит аргументов каждого типа (i32 и f32 отдельно); лишние отбрасываются.
  std::size_t max_args = 8;
};

// Чистый локальный роутинг без MlClient: classify_fallback() + разбор чисел.
// Никогда не ходит в сеть и не зависит от состояния, поэтому пригоден как
// детерминированный резерв для любого вызывающего.
CommandSpec route_command(std::string_view text, const CommandRouterConfig& config = {});

// Конвертация в аргументы UI: имя команды уходит в SimApi::issue_command(),
// а UiArgs несёт i32/f32/text. Диагностика (confidence/reason/fallback) в
// UiArgs не входит.
UiArgs to_ui_args(const CommandSpec& spec);

// Обратная сборка CommandSpec из уже принятой команды: имя + аргументы.
// i32/f32/text копируются без потерь; confidence считается достоверной (1.0),
// reason помечен "ui_args", fallback = false.
CommandSpec command_from_ui_args(std::string_view name, const UiArgs& args);

// Роутер с опциональным ML: намерение уточняется IntentClassifier, аргументы
// всегда извлекаются локально из текста.
//
// Владение: MlClient живёт у вызывающего и должен пережить роутер. Все методы
// вызываются из потока симуляции/UI (как и методы MlClient/IntentClassifier).
class CommandRouter {
public:
  explicit CommandRouter(MlClient& client, IntentClassifierConfig classifier_config = {},
                         CommandRouterConfig config = {});
  ~CommandRouter() = default;

  CommandRouter(const CommandRouter&) = delete;
  CommandRouter& operator=(const CommandRouter&) = delete;

  // Пробрасывает MlConfig классификатору. При выключении ML ожидающий текст
  // сбрасывается: ответ модели больше не сможет к нему привязаться.
  void configure(const MlConfig& config);

  bool ml_active() const noexcept {
    return classifier_.ml_active();
  }
  const CommandRouterConfig& config() const noexcept {
    return config_;
  }
  // 1, пока классификатор ждёт ответ модели на запрос, текст которого сохранён.
  std::size_t pending_size() const noexcept {
    return has_pending_text_ ? 1 : 0;
  }

  // Немедленный результат: локальные правила классификатора (или кэш модели).
  // Если ML активен, классификатор ставит запрос в очередь; текст запоминается,
  // чтобы poll() достроил команду с намерением модели на тех же аргументах.
  // Не более одного запроса в полёте — гарантия IntentClassifier.
  CommandSpec route(const IntentQuery& query);

  // Неблокирующий разбор ответа модели. true — out заполнен командой с
  // намерением/уверенностью модели; out.text — фраза, для которой пришёл
  // ответ (вызывающий может сверить её со своей текущей). false — ответа нет,
  // он устарел/ошибочен либо не прошёл порог роутера (вызывающий сохраняет
  // свой локальный fallback).
  bool poll(Tick current_tick, CommandSpec& out);

  // Пробрасывает отмену в классификатор и забывает ожидающий текст.
  void cancel_stale(Tick current_tick);

private:
  IntentClassifier classifier_;
  CommandRouterConfig config_{};

  // Текст запроса, который сейчас в полёте (не более одного).
  std::string pending_text_;
  bool has_pending_text_ = false;
};

} // namespace nd
