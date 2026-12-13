#pragma once

// ---------------------------------------------------------------------------
// src/core/events/event_journal.hpp — журнал событий и детерминированный replay
// (M1-EVENTS-02).
//
// Зона: src/core/events/** (AGENTS.md §2).
//
// Зачем: EventBus (include/contracts/core.hpp) не хранит историю тика — после
// dispatch() payload'ы переиспользуются, а список арен наружу не отдаётся.
// Для save/replay-инструментов, golden-сценариев и отладки нужен журнал,
// который фиксирует, ЧТО и ИЗ КАКОЙ АРЕНЫ было опубликовано, и умеет выдать
// события обратно в том же порядке, в котором EventBus::dispatch их доставляет:
//   * арены — в порядке регистрации (первой публикации с потока);
//   * внутри арены — в порядке публикации.
// Это документированный tick-level merge EventBus (contracts/core.hpp), а не
// глобальный порядок между потоками.
//
// Модель памяти и потоки:
//   * record() копирует payload в арену ВЫЗЫВАЮЩЕГО потока; после прогрева
//     горячий путь не аллоцирует и не берёт блокировок (thread-local кэш
//     Arena*, как в EventBus);
//   * replay()/replay_into()/clear() — барьерные операции: во время них нельзя
//     записывать в этот журнал (как publish во время dispatch в EventBus);
//   * payload выровнен по alignof(std::max_align_t) и копируется;
//   * clear() сбрасывает записи и курсоры, но оставляет блоки и их ёмкость,
//     поэтому в установившемся тике арены не растут.
//
// API EventBus не меняется: журнал — отдельный внутренний класс core-зоны.
// Типичное использование рядом с публикацией:
//
//   bus.publish(id, payload);
//   journal.record(id, payload);          // на том же потоке
//   ...
//   journal.replay_into(bus);             // на барьере, затем bus.dispatch()
// ---------------------------------------------------------------------------

#include <cstddef>
#include <cstdint>

#include "contracts/core.hpp"

namespace nd {

// Журнал опубликованных событий с per-thread аренами и replay в порядке
// диспетчеризации. Владеет состоянием через opaque Impl (определён в
// event_journal.cpp); копирование запрещено, перемещение разрешено.
class EventJournal {
public:
  struct Impl;

  using ArenaId = std::uint32_t;
  static constexpr ArenaId kNoArena = 0xFFFFFFFFu;

  // Вызывается replay() для каждого записанного события в порядке replay.
  // `payload` указывает в арену журнала и жив до следующего clear()/record().
  using ReplayHandler = void (*)(void* owner, EventId id, const void* payload, std::size_t size);

  EventJournal();
  ~EventJournal();
  EventJournal(const EventJournal&) = delete;
  EventJournal& operator=(const EventJournal&) = delete;
  EventJournal(EventJournal&& other) noexcept;
  EventJournal& operator=(EventJournal&& other) noexcept;

  // Записывает в арену текущего потока. Payload с ненулевым size и пустым
  // указателем отбрасывается (ошибка вызывающего), как в EventBus::publish.
  void record(EventId id, const void* payload, std::size_t size);
  template <class T> void record(EventId id, const T& payload) {
    record(id, &payload, sizeof(T));
  }

  // Записывает в явную арену `arena`; недостающие арены 0..arena создаются.
  // Путь для инструментов и тестов; не потокобезопасен с параллельным record().
  void record_in(ArenaId arena, EventId id, const void* payload, std::size_t size);
  template <class T> void record_in(ArenaId arena, EventId id, const T& payload) {
    record_in(arena, id, &payload, sizeof(T));
  }

  // Барьер: replay в порядке EventBus (арены по регистрации, внутри — по
  // публикации). Возвращает число доставленных событий.
  std::size_t replay(void* owner, ReplayHandler fn) const;

  // Барьер: публикует каждое записанное событие в `bus` в порядке replay.
  // Барьер и dispatch() остаются за вызывающим; replay идёт с одного потока,
  // поэтому шина доставит события ровно в порядке журнала.
  std::size_t replay_into(EventBus& bus) const;

  // Сбрасывает записи, сохраняя регистрации арен и ёмкость блоков.
  void clear() noexcept;

  // Диагностика (только на барьере).
  std::size_t size() const noexcept;           // событий с последнего clear()
  std::size_t arena_count() const noexcept;    // зарегистрированных арен
  std::size_t capacity_bytes() const noexcept; // ёмкость блоков, steady state
  std::size_t used_bytes() const noexcept;     // payload-байт с последнего clear()

private:
  Impl* impl_ = nullptr;
};

} // namespace nd
