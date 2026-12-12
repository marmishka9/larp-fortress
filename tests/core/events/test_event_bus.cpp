// tests/core/events/test_event_bus.cpp — шина событий и арены (M1-EVENTS-01).
//
// Зона: tests/core/events/** (AGENTS.md §2).
//
// Покрытие контракта EventBus (include/contracts/core.hpp):
//   * 100k событий в одном тике доставляются все; после dispatch payload
//     больше не живёт (второй dispatch ничего не доставляет);
//   * порядок по тикам: события одного тика не смешиваются со следующим,
//     внутри тика сохраняется порядок публикации, TickBegin идёт до TickEnd;
//   * публикация из 4 потоков + dispatch на главном: 4*N событий, хендлеры
//     вызываются только на потоке-диспетчере (до dispatch счётчик = 0);
//   * unsubscribe в простое и повторная подписка;
//   * payload выровнен по alignof(max_align_t) и копируется: изменение
//     исходника после publish не видно хендлеру;
//   * пустой dispatch (в том числе на свежей шине без Impl) безопасен.
//
// Тесты не зависят от порядка запуска и не делят глобальное состояние.

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <thread>
#include <vector>

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

#include "contracts/core.hpp"

namespace {

// Модульные id начинаются с 1000 (контракт: 1..999 — core).
constexpr nd::EventId kTestEvent = static_cast<nd::EventId>(1000);

struct Payload {
  std::uint32_t value = 0;
  std::uint32_t tag = 0;
};

// Хендлер получает только bytes; копируем в типизированное значение, чтобы не
// зависеть от выравнивания исходного объекта.
Payload payload_of(const void* data, std::size_t size) {
  Payload payload{};
  if (data != nullptr && size >= sizeof(Payload)) {
    std::memcpy(&payload, data, sizeof(Payload));
  }
  return payload;
}

struct Counter {
  std::size_t count = 0;
  std::uint64_t sum = 0;
};

void count_payload(void* owner, const void* payload, std::size_t size) {
  auto* counter = static_cast<Counter*>(owner);
  ++counter->count;
  counter->sum += payload_of(payload, size).value;
}

struct Collector {
  std::vector<std::uint32_t> values;
};

void collect_value(void* owner, const void* payload, std::size_t size) {
  auto* collector = static_cast<Collector*>(owner);
  collector->values.push_back(payload_of(payload, size).value);
}

struct AlignmentCheck {
  bool aligned = true;
  std::size_t calls = 0;
  Payload seen{};
};

void check_alignment(void* owner, const void* payload, std::size_t size) {
  auto* check = static_cast<AlignmentCheck*>(owner);
  ++check->calls;
  const auto address = reinterpret_cast<std::uintptr_t>(payload);
  check->aligned = check->aligned && (address % alignof(std::max_align_t) == 0u);
  check->seen = payload_of(payload, size);
}

struct MultiThreadCounter {
  std::atomic<std::size_t> count{0};
  std::atomic<std::uint64_t> sum{0};
};

void count_thread_payload(void* owner, const void* payload, std::size_t size) {
  auto* counter = static_cast<MultiThreadCounter*>(owner);
  const Payload value = payload_of(payload, size);
  counter->count.fetch_add(1, std::memory_order_relaxed);
  counter->sum.fetch_add(value.value, std::memory_order_relaxed);
}

} // namespace

TEST_CASE("EventBus: 100k events in one tick are all delivered", "[core][events]") {
  nd::EventBus bus;
  Counter counter;
  bus.subscribe(kTestEvent, &counter, &count_payload);

  constexpr std::uint32_t kEvents = 100'000;
  std::uint64_t expected_sum = 0;
  for (std::uint32_t i = 0; i < kEvents; ++i) {
    Payload payload{};
    payload.value = i + 1u;
    bus.publish(kTestEvent, payload);
    expected_sum += payload.value;
  }

  bus.dispatch();
  REQUIRE(counter.count == kEvents);
  REQUIRE(counter.sum == expected_sum);

  // Payload живёт до конца dispatch: следующий барьер не повторяет доставку.
  bus.dispatch();
  REQUIRE(counter.count == kEvents);
  REQUIRE(counter.sum == expected_sum);
}

TEST_CASE("EventBus: ticks are dispatched separately in publish order", "[core][events]") {
  nd::EventBus bus;
  Collector collector;
  bus.subscribe(nd::EventId::TickBegin, &collector, &collect_value);
  bus.subscribe(nd::EventId::TickEnd, &collector, &collect_value);
  bus.subscribe(kTestEvent, &collector, &collect_value);

  constexpr std::uint32_t kTicks = 10;
  constexpr std::uint32_t kPerTick = 1000;
  constexpr std::uint32_t kPerTickTotal = kPerTick + 2; // TickBegin + TickEnd

  for (std::uint32_t tick = 0; tick < kTicks; ++tick) {
    std::uint32_t next = tick * kPerTickTotal;

    Payload begin{};
    begin.value = next++;
    bus.publish(nd::EventId::TickBegin, begin);

    for (std::uint32_t i = 0; i < kPerTick; ++i) {
      Payload payload{};
      payload.value = next++;
      bus.publish(kTestEvent, payload);
    }

    Payload end{};
    end.value = next++;
    bus.publish(nd::EventId::TickEnd, end);
    bus.dispatch();

    // После каждого тика доставлено ровно столько, сколько опубликовано:
    // события не «перетекают» в следующий dispatch.
    const std::size_t expected_size =
        static_cast<std::size_t>(tick + 1u) * static_cast<std::size_t>(kPerTickTotal);
    REQUIRE(collector.values.size() == expected_size);
    REQUIRE(collector.values.front() == 0u);                    // TickBegin первого тика
    REQUIRE(collector.values[expected_size - 1u] == next - 1u); // TickEnd тика
  }

  bool ordered = true;
  for (std::size_t i = 0; i < collector.values.size(); ++i) {
    ordered = ordered && collector.values[i] == static_cast<std::uint32_t>(i);
  }
  REQUIRE(ordered);
}

TEST_CASE("EventBus: four publisher threads are merged on the dispatch thread",
          "[core][events][threads]") {
  nd::EventBus bus;
  MultiThreadCounter counter;
  bus.subscribe(kTestEvent, &counter, &count_thread_payload);

  constexpr int kThreads = 4;
  constexpr std::uint32_t kPerThread = 25'000;

  std::vector<std::thread> publishers;
  publishers.reserve(kThreads);
  for (int thread = 0; thread < kThreads; ++thread) {
    publishers.emplace_back([&bus, thread] {
      const std::uint32_t base = static_cast<std::uint32_t>(thread) * kPerThread;
      for (std::uint32_t i = 0; i < kPerThread; ++i) {
        Payload payload{};
        payload.value = base + i + 1u;
        payload.tag = static_cast<std::uint32_t>(thread);
        bus.publish(kTestEvent, payload);
      }
    });
  }
  for (std::thread& publisher : publishers) {
    publisher.join();
  }

  // До барьера хендлеры не вызываются на потоках-публикаторах.
  REQUIRE(counter.count.load(std::memory_order_relaxed) == 0u);

  bus.dispatch();

  const std::size_t expected_count =
      static_cast<std::size_t>(kThreads) * static_cast<std::size_t>(kPerThread);
  REQUIRE(counter.count.load(std::memory_order_relaxed) == expected_count);

  // sum_t (K*t*K + K*(K+1)/2), K = kPerThread.
  const std::uint64_t k = kPerThread;
  const std::uint64_t per_thread_tail = k * (k + 1u) / 2u;
  std::uint64_t expected_sum = 0;
  for (std::uint64_t thread = 0; thread < static_cast<std::uint64_t>(kThreads); ++thread) {
    expected_sum += thread * k * k + per_thread_tail;
  }
  REQUIRE(counter.sum.load(std::memory_order_relaxed) == expected_sum);
}

TEST_CASE("EventBus: unsubscribe during idle and resubscribe", "[core][events]") {
  nd::EventBus bus;
  Counter counter;
  bus.subscribe(kTestEvent, &counter, &count_payload);

  Payload first{};
  first.value = 1;
  bus.publish(kTestEvent, first);
  bus.dispatch();
  REQUIRE(counter.count == 1u);
  REQUIRE(counter.sum == 1u);

  // Простой: между dispatch нет публикаций.
  bus.unsubscribe(kTestEvent, &counter);

  Payload second{};
  second.value = 2;
  bus.publish(kTestEvent, second);
  bus.dispatch();
  REQUIRE(counter.count == 1u);
  REQUIRE(counter.sum == 1u);

  bus.subscribe(kTestEvent, &counter, &count_payload);
  Payload third{};
  third.value = 3;
  bus.publish(kTestEvent, third);
  bus.dispatch();
  REQUIRE(counter.count == 2u);
  REQUIRE(counter.sum == 4u);
}

TEST_CASE("EventBus: payload is aligned and copied into the arena", "[core][events]") {
  nd::EventBus bus;
  AlignmentCheck check;
  bus.subscribe(kTestEvent, &check, &check_alignment);

  // Событие нечётного размера сдвигает курсор; следующий payload обязан быть
  // снова выровнен по alignof(max_align_t).
  const std::uint8_t odd[3] = {1u, 2u, 3u};
  bus.publish(kTestEvent, odd, sizeof(odd));

  Payload original{};
  original.value = 42;
  original.tag = 7;
  bus.publish(kTestEvent, original);

  // Арена копирует payload; изменение исходника после publish не влияет.
  original.value = 99;
  original.tag = 99;

  bus.dispatch();

  REQUIRE(check.calls == 2u);
  REQUIRE(check.aligned);
  REQUIRE(check.seen.value == 42u);
  REQUIRE(check.seen.tag == 7u);
}

TEST_CASE("EventBus: empty dispatch and tick markers", "[core][events]") {
  nd::EventBus bus;

  // Свежая шина без Impl: пустой барьер не должен ничего создавать/падать.
  bus.dispatch();
  bus.dispatch();

  Collector collector;
  bus.subscribe(nd::EventId::TickBegin, &collector, &collect_value);
  bus.subscribe(nd::EventId::TickEnd, &collector, &collect_value);

  bus.dispatch();
  REQUIRE(collector.values.empty());

  Payload begin{};
  begin.value = 1;
  Payload end{};
  end.value = 2;
  bus.publish(nd::EventId::TickBegin, begin);
  bus.publish(nd::EventId::TickEnd, end);
  bus.dispatch();

  REQUIRE(collector.values.size() == 2u);
  REQUIRE(collector.values[0] == 1u);
  REQUIRE(collector.values[1] == 2u);
}
