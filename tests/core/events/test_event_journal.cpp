// tests/core/events/test_event_journal.cpp — журнал событий и replay
// (M1-EVENTS-02).
//
// Зона: tests/core/events/** (AGENTS.md §2).
//
// Покрытие:
//   * replay воспроизводит порядок EventBus::dispatch: арены по регистрации,
//     внутри арены — по публикации (сравнение с реальной шиной и с явными
//     аренами);
//   * replay_into() публикует события в шину в том же порядке;
//   * payload копируется, выровнен по alignof(std::max_align_t), нулевой size
//     допустим, null+size отбрасывается;
//   * арены переиспользуют блоки: после clear() ёмкость не растёт от тика к
//     тику;
//   * 10k событий record+replay укладываются в 2 мс (Debug, приёмка задачи);
//   * per-thread арены на replay остаются непрерывными и упорядоченными;
//   * пустой и перемещённый журнал безопасны.
//
// Тесты не зависят от порядка запуска и не делят глобальное состояние.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <thread>
#include <utility>
#include <vector>

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

#include "contracts/core.hpp"
#include "event_journal.hpp"

namespace {

// Модульные id начинаются с 1000 (контракт: 1..999 — core).
constexpr nd::EventId kTestEvent = static_cast<nd::EventId>(1000);

struct Payload {
  std::uint32_t value = 0;
  std::uint32_t tag = 0;
};

Payload make_payload(std::uint32_t value, std::uint32_t tag = 0) {
  Payload payload{};
  payload.value = value;
  payload.tag = tag;
  return payload;
}

Payload payload_of(const void* data, std::size_t size) {
  Payload payload{};
  if (data != nullptr && size >= sizeof(Payload)) {
    std::memcpy(&payload, data, sizeof(Payload));
  }
  return payload;
}

struct Values {
  std::vector<std::uint32_t> values;
  std::vector<nd::EventId> ids;
};

void collect_journal(void* owner, nd::EventId id, const void* payload, std::size_t size) {
  auto* out = static_cast<Values*>(owner);
  out->values.push_back(payload_of(payload, size).value);
  out->ids.push_back(id);
}

void collect_bus(void* owner, const void* payload, std::size_t size) {
  auto* out = static_cast<Values*>(owner);
  out->values.push_back(payload_of(payload, size).value);
}

struct AlignmentLog {
  std::size_t calls = 0;
  bool aligned = true;
  std::vector<Payload> payloads;
};

void collect_alignment(void* owner, nd::EventId id, const void* payload, std::size_t size) {
  (void)id;
  auto* log = static_cast<AlignmentLog*>(owner);
  ++log->calls;
  const auto address = reinterpret_cast<std::uintptr_t>(payload);
  log->aligned = log->aligned && (address % alignof(std::max_align_t) == 0u);
  log->payloads.push_back(payload_of(payload, size));
}

struct Sum {
  std::uint64_t sum = 0;
  std::size_t count = 0;
};

void accumulate(void* owner, nd::EventId id, const void* payload, std::size_t size) {
  (void)id;
  auto* sum = static_cast<Sum*>(owner);
  sum->sum += payload_of(payload, size).value;
  ++sum->count;
}

struct ThreadEvent {
  std::uint32_t tag = 0;
  std::uint32_t value = 0;
};

void collect_thread_event(void* owner, nd::EventId id, const void* payload, std::size_t size) {
  (void)id;
  auto* seen = static_cast<std::vector<ThreadEvent>*>(owner);
  const Payload value = payload_of(payload, size);
  seen->push_back(ThreadEvent{value.tag, value.value});
}

} // namespace

TEST_CASE("EventJournal: replay reproduces EventBus dispatch order", "[core][events][journal]") {
  nd::EventBus bus;
  nd::EventJournal journal;
  Values from_bus;
  Values from_journal;
  bus.subscribe(kTestEvent, &from_bus, &collect_bus);

  constexpr std::uint32_t kCount = 1000;
  for (std::uint32_t i = 0; i < kCount; ++i) {
    const Payload payload = make_payload(i + 1u, 7u);
    bus.publish(kTestEvent, payload);
    journal.record(kTestEvent, payload);
  }

  bus.dispatch();
  const std::size_t replayed = journal.replay(&from_journal, &collect_journal);

  REQUIRE(replayed == kCount);
  REQUIRE(from_bus.values.size() == kCount);
  REQUIRE(from_bus.values == from_journal.values);

  bool same_ids = true;
  for (const nd::EventId id : from_journal.ids) {
    same_ids = same_ids && id == kTestEvent;
  }
  REQUIRE(same_ids);
}

TEST_CASE("EventJournal: arenas replay in registration order", "[core][events][journal]") {
  nd::EventJournal journal;

  // Явные арены: порядок вызовов перемешан, порядок replay определяется
  // регистрацией арен (0,1,2) и публикацией внутри арены.
  journal.record_in(0u, kTestEvent, make_payload(100u));
  journal.record_in(2u, kTestEvent, make_payload(300u));
  journal.record_in(1u, kTestEvent, make_payload(200u));
  journal.record_in(0u, kTestEvent, make_payload(101u));
  journal.record_in(1u, kTestEvent, make_payload(201u));

  REQUIRE(journal.size() == 5u);
  REQUIRE(journal.arena_count() == 3u);

  Values seen;
  REQUIRE(journal.replay(&seen, &collect_journal) == 5u);

  const std::vector<std::uint32_t> expected{100u, 101u, 200u, 201u, 300u};
  REQUIRE(seen.values == expected);
}

TEST_CASE("EventJournal: payload is copied, aligned and null-safe", "[core][events][journal]") {
  nd::EventJournal journal;

  // Нечётный размер сдвигает курсор; следующий payload обязан быть выровнен.
  const std::uint8_t odd[3] = {1u, 2u, 3u};
  journal.record(kTestEvent, odd, sizeof(odd));

  Payload original = make_payload(42u, 7u);
  journal.record(kTestEvent, original);

  // Журнал копирует payload: изменение исходника после record не видно.
  original.value = 99u;
  original.tag = 99u;

  AlignmentLog log;
  REQUIRE(journal.replay(&log, &collect_alignment) == 2u);
  REQUIRE(log.calls == 2u);
  REQUIRE(log.aligned);
  REQUIRE(log.payloads[1].value == 42u);
  REQUIRE(log.payloads[1].tag == 7u);

  // null + непустой size — ошибка вызывающего, событие отбрасывается;
  // null + size 0 допустим и записывается как пустой payload.
  journal.clear();
  journal.record(kTestEvent, nullptr, sizeof(Payload));
  REQUIRE(journal.size() == 0u);
  journal.record(kTestEvent, nullptr, 0u);
  REQUIRE(journal.size() == 1u);
}

TEST_CASE("EventJournal: arenas do not grow across ticks", "[core][events][journal]") {
  nd::EventJournal journal;

  constexpr std::uint32_t kEvents = 10'000;
  const auto fill = [&journal] {
    for (std::uint32_t i = 0; i < kEvents; ++i) {
      journal.record(kTestEvent, make_payload(i));
    }
  };

  fill();
  const std::size_t first_capacity = journal.capacity_bytes();
  REQUIRE(first_capacity > 0u);
  REQUIRE(journal.size() == kEvents);
  REQUIRE(journal.arena_count() == 1u);

  journal.clear();
  REQUIRE(journal.size() == 0u);
  REQUIRE(journal.used_bytes() == 0u);

  // 200 тиков одинаковой нагрузки: блоки и записи переиспользуются, ёмкость
  // не зависит от числа тиков.
  constexpr int kTicks = 200;
  for (int tick = 0; tick < kTicks; ++tick) {
    fill();
    REQUIRE(journal.size() == kEvents);
    REQUIRE(journal.used_bytes() <= journal.capacity_bytes());
    journal.clear();
  }

  REQUIRE(journal.capacity_bytes() == first_capacity);
  REQUIRE(journal.arena_count() == 1u);
}

TEST_CASE("EventJournal: 10k events record and replay under 2 ms", "[core][events][journal]") {
  constexpr std::uint32_t kEvents = 10'000;
  constexpr std::uint64_t kExpectedSum = static_cast<std::uint64_t>(kEvents) * (kEvents - 1u) / 2u;

  std::vector<Payload> events(kEvents);
  for (std::uint32_t i = 0; i < kEvents; ++i) {
    events[i] = make_payload(i);
  }

  nd::EventJournal journal;

  // Прогрев: первая запись создаёт арену и блок, дальше путь не аллоцирует.
  for (const Payload& event : events) {
    journal.record(kTestEvent, event);
  }
  journal.clear();

  double best_ms = 1.0e9;
  for (int run = 0; run < 3; ++run) {
    Sum sum;
    const auto start = std::chrono::steady_clock::now();
    for (const Payload& event : events) {
      journal.record(kTestEvent, event);
    }
    const std::size_t delivered = journal.replay(&sum, &accumulate);
    const auto stop = std::chrono::steady_clock::now();

    const double elapsed_ms = std::chrono::duration<double, std::milli>(stop - start).count();
    best_ms = std::min(best_ms, elapsed_ms);

    REQUIRE(delivered == kEvents);
    REQUIRE(sum.count == kEvents);
    REQUIRE(sum.sum == kExpectedSum);
    journal.clear();
  }

  REQUIRE(best_ms < 2.0);
}

TEST_CASE("EventJournal: per-thread arenas stay contiguous and ordered",
          "[core][events][journal][threads]") {
  nd::EventJournal journal;

  constexpr int kThreads = 2;
  constexpr std::uint32_t kPerThread = 2000;

  std::atomic<int> gate{0};
  std::vector<std::thread> threads;
  threads.reserve(kThreads);
  for (int thread = 0; thread < kThreads; ++thread) {
    threads.emplace_back([&journal, &gate, thread] {
      while (gate.load(std::memory_order_acquire) == 0) {
        std::this_thread::yield();
      }
      const auto tag = static_cast<std::uint32_t>(thread);
      for (std::uint32_t i = 0; i < kPerThread; ++i) {
        journal.record(kTestEvent, make_payload(i, tag));
      }
    });
  }
  gate.store(1, std::memory_order_release);
  for (std::thread& thread : threads) {
    thread.join();
  }

  std::vector<ThreadEvent> seen;
  REQUIRE(journal.replay(&seen, &collect_thread_event) ==
          static_cast<std::size_t>(kThreads) * kPerThread);

  // Replay arena-major: события каждого потока образуют один непрерывный
  // блок, внутри блока — порядок публикации 0..kPerThread-1.
  const std::uint32_t first_tag = seen.front().tag;
  std::size_t split = 0;
  while (split < seen.size() && seen[split].tag == first_tag) {
    ++split;
  }
  REQUIRE(split > 0u);
  REQUIRE(split < seen.size());

  const std::uint32_t second_tag = seen[split].tag;
  REQUIRE(second_tag != first_tag);

  bool contiguous = true;
  bool ordered = true;
  std::uint32_t next_first = 0;
  std::uint32_t next_second = 0;
  for (std::size_t i = 0; i < seen.size(); ++i) {
    if (seen[i].tag == first_tag) {
      ordered = ordered && seen[i].value == next_first;
      ++next_first;
      contiguous = contiguous && i < split;
    } else if (seen[i].tag == second_tag) {
      ordered = ordered && seen[i].value == next_second;
      ++next_second;
      contiguous = contiguous && i >= split;
    } else {
      contiguous = false;
    }
  }
  REQUIRE(contiguous);
  REQUIRE(ordered);
  REQUIRE(next_first == kPerThread);
  REQUIRE(next_second == kPerThread);
}

TEST_CASE("EventJournal: replay_into delivers journal order through EventBus",
          "[core][events][journal]") {
  nd::EventJournal journal;
  journal.record_in(0u, kTestEvent, make_payload(1u));
  journal.record_in(1u, kTestEvent, make_payload(2u));
  journal.record_in(0u, kTestEvent, make_payload(3u));

  nd::EventBus bus;
  Values from_bus;
  bus.subscribe(kTestEvent, &from_bus, &collect_bus);

  REQUIRE(journal.replay_into(bus) == 3u);
  bus.dispatch();

  const std::vector<std::uint32_t> expected{1u, 3u, 2u};
  REQUIRE(from_bus.values == expected);
}

TEST_CASE("EventJournal: empty, cleared and moved-from journals are safe",
          "[core][events][journal]") {
  nd::EventJournal journal;
  Values values;

  REQUIRE(journal.size() == 0u);
  REQUIRE(journal.arena_count() == 0u);
  REQUIRE(journal.capacity_bytes() == 0u);
  REQUIRE(journal.used_bytes() == 0u);
  REQUIRE(journal.replay(&values, &collect_journal) == 0u);

  nd::EventBus bus;
  REQUIRE(journal.replay_into(bus) == 0u);
  bus.dispatch();

  journal.record(kTestEvent, make_payload(8u));
  REQUIRE(journal.size() == 1u);

  nd::EventJournal moved(std::move(journal));
  REQUIRE(moved.size() == 1u);
  REQUIRE(journal.size() == 0u);

  // Перемещённый-из журнал инертен: record/clear/replay не падают.
  journal.record(kTestEvent, make_payload(9u));
  journal.clear();
  REQUIRE(journal.size() == 0u);
  REQUIRE(journal.replay(&values, &collect_journal) == 0u);

  values.values.clear();
  REQUIRE(moved.replay(&values, &collect_journal) == 1u);
  REQUIRE(values.values.size() == 1u);
  REQUIRE(values.values[0] == 8u);
}
