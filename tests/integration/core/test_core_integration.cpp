// tests/integration/core/test_core_integration.cpp — интеграционные и
// стресс-тесты ядра (M1-TESTS-01).
//
// Зона: tests/integration/core/** (tester, AGENTS.md §2).
//
// Что проверяем (гейт tasks/M1_core.yaml, M1-TESTS-01):
//   * 1000 dummy-сущностей через nd::ecs::Ecs переживают 1000 тиков Clock,
//     не теряют компонентов и укладываются в бюджет тика из конфигурации;
//     метрики p50/p95/p99 снимает сам nd::Profiler, поэтому тест заодно
//     проверяет и его;
//   * пустой тик (advance часов без систем) укладывается в свой бюджет;
//   * nd::Rng воспроизводим по сиду и не делит состояние между фазами;
//   * EventBus: publish/dispatch доставляет payload, lifetime = тик (второй
//     dispatch тех же данных не повторяет), unsubscribe снимает подписку,
//     арены рабочих потоков сливаются на барьере;
//   * TaskPool выполняет 4 задачи, барьер wait_all переиспользуем;
//   * Profiler считает проценты, видит бюджет и системы без бюджета;
//   * destroy/clear ECS не оставляют живых сущностей (утечки ловит ASan/LSan
//     в смоук-прогоне tests/tools/core).
//
// Тесты не используют сеть, сон и внешнее время: только steady_clock для
// длительности операций. Все ожидания детерминированы, поэтому тест не
// флейкает: бюджет тика проверяется по минимуму прогонов, а проценты — по
// метрикам profiler'а.

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <thread>
#include <vector>

#include "contracts/core.hpp"
#include "contracts/entities.hpp"
#include "contracts/sim.hpp"

#include "ecs.hpp"
#include "prof.hpp"
#include "rng.hpp"
#include "time.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

// Бюджеты приходят из CMake (tests/integration/core/CMakeLists.txt), значения
// по умолчанию совпадают с гейтом tasks/M1_core.yaml. Fallback нужен, чтобы
// файл собирался и при ручной компиляции без CMake.
#ifndef NEON_CORE_TICK_BUDGET_MS
#define NEON_CORE_TICK_BUDGET_MS 2.0
#endif
#ifndef NEON_CORE_EMPTY_TICK_BUDGET_MS
#define NEON_CORE_EMPTY_TICK_BUDGET_MS 1.0
#endif

namespace {

constexpr int kEntities = 1000;
constexpr int kTicks = 1000;

// Сцена интеграционного тика: реестр и стабильный порядок дескрипторов.
struct Scene {
  nd::ecs::Ecs ecs;
  std::vector<nd::EntityId> ids;
  std::uint64_t sink = 0;
};

Scene make_scene(int count) {
  Scene scene;
  scene.ids.reserve(static_cast<std::size_t>(count));
  for (int i = 0; i < count; ++i) {
    const nd::EntityId entity = scene.ecs.create();

    nd::Position position{};
    position.tile.x = static_cast<std::int16_t>(i % 64);
    position.tile.y = static_cast<std::int16_t>((i * 7) % 64);
    position.tile.z = 0;
    scene.ecs.emplace<nd::Position>(entity, position);

    nd::Needs needs{};
    needs.hunger = static_cast<std::uint8_t>(255 - (i % 200));
    needs.thirst = static_cast<std::uint8_t>(255 - (i % 120));
    scene.ecs.emplace<nd::Needs>(entity, needs);

    nd::Mood mood{};
    mood.stress = static_cast<std::int16_t>(i % 100);
    mood.mood = static_cast<std::int16_t>((i % 201) - 100);
    scene.ecs.emplace<nd::Mood>(entity, mood);

    scene.ids.push_back(entity);
  }
  return scene;
}

// Один игровой шаг систем: движения, потребности, настроение. Никаких
// аллокаций и обращений к ECS по одному дескриптору — только плотные view.
void update_entities(nd::ecs::Ecs& ecs, nd::Tick tick, std::uint64_t& sink) {
  const bool step_forward = (tick & 1u) == 0u;
  std::uint64_t local = 0;
  ecs.for_each<nd::Position, nd::Needs, nd::Mood>(
      [step_forward, &local](nd::EntityId, nd::Position& position, nd::Needs& needs,
                             nd::Mood& mood) {
        position.tile.x =
            static_cast<std::int16_t>(position.tile.x + (step_forward ? 1 : -1));
        needs.hunger = static_cast<std::uint8_t>(needs.hunger == 0u ? 255u : needs.hunger - 1u);
        mood.stress = static_cast<std::int16_t>((mood.stress + 1) % 101);
        local += static_cast<std::uint64_t>(position.tile.x & 0x7FFF);
        local += static_cast<std::uint64_t>(needs.hunger);
        local += static_cast<std::uint64_t>(mood.stress);
      });
  sink += local;
}

struct TickMetrics {
  double min_ms = 0.0;
  double p50_ms = 0.0;
  double p95_ms = 0.0;
  double p99_ms = 0.0;
  double mean_ms = 0.0;
};

// Прогоняет `ticks` тиков, каждый тик меряет steady_clock и записывает замер в
// Profiler: проценты считает профилировщик, а не тест. Минимум нужен для
// проверки бюджета — он не зависит от фоновой нагрузки машины.
TickMetrics run_entity_ticks(Scene& scene, int ticks, const char* system_name) {
  nd::Profiler profiler(static_cast<std::size_t>(ticks));
  const nd::Profiler::SystemIndex index =
      profiler.register_system(system_name, nd::SystemBudget{NEON_CORE_TICK_BUDGET_MS,
                                                            NEON_CORE_TICK_BUDGET_MS});
  double min_ms = std::numeric_limits<double>::max();
  for (int tick = 0; tick < ticks; ++tick) {
    const auto start = std::chrono::steady_clock::now();
    update_entities(scene.ecs, static_cast<nd::Tick>(tick), scene.sink);
    const auto stop = std::chrono::steady_clock::now();
    const double elapsed_ms = std::chrono::duration<double, std::milli>(stop - start).count();
    profiler.record(index, elapsed_ms);
    if (elapsed_ms < min_ms) {
      min_ms = elapsed_ms;
    }
  }

  const nd::SystemReport report = profiler.report(index);
  TickMetrics metrics;
  metrics.min_ms = min_ms;
  metrics.p50_ms = report.p50_ms;
  metrics.p95_ms = report.p95_ms;
  metrics.p99_ms = report.p99_ms;
  metrics.mean_ms = report.mean_ms;
  return metrics;
}

// Пустой тик: только продвижение часов, без систем. Это гейт «пустой тик < 1 мс».
TickMetrics run_empty_ticks(int ticks) {
  nd::Clock clock{};
  nd::Profiler profiler(static_cast<std::size_t>(ticks));
  const nd::Profiler::SystemIndex index = profiler.register_system(
      "empty_tick", nd::SystemBudget{NEON_CORE_EMPTY_TICK_BUDGET_MS,
                                     NEON_CORE_EMPTY_TICK_BUDGET_MS});
  double min_ms = std::numeric_limits<double>::max();
  for (int tick = 0; tick < ticks; ++tick) {
    const auto start = std::chrono::steady_clock::now();
    nd::advance(clock, 1);
    const auto stop = std::chrono::steady_clock::now();
    const double elapsed_ms = std::chrono::duration<double, std::milli>(stop - start).count();
    profiler.record(index, elapsed_ms);
    if (elapsed_ms < min_ms) {
      min_ms = elapsed_ms;
    }
  }

  const nd::SystemReport report = profiler.report(index);
  TickMetrics metrics;
  metrics.min_ms = min_ms;
  metrics.p50_ms = report.p50_ms;
  metrics.p95_ms = report.p95_ms;
  metrics.p99_ms = report.p99_ms;
  metrics.mean_ms = report.mean_ms;
  return metrics;
}

void print_metrics(const char* label, const TickMetrics& metrics, int ticks) {
  std::printf("core_integration: %s ticks=%d min=%.4f p50=%.4f p95=%.4f p99=%.4f mean=%.4f ms\n",
              label, ticks, metrics.min_ms, metrics.p50_ms, metrics.p95_ms, metrics.p99_ms,
              metrics.mean_ms);
}

// Приёмник событий: счётчики и хеш порядка доставки. Handler вызывается только
// на потоке dispatch(), поэтому поля не атомарные.
struct EventRecorder {
  int calls = 0;
  std::uint64_t sum = 0;
  std::uint64_t order_hash = 1469598103934665603ULL; // FNV-1a offset basis
  std::size_t payload_bytes = 0;
  nd::Tick last = 0;
};

void on_tick_begin(void* owner, const void* payload, std::size_t size) {
  auto* recorder = static_cast<EventRecorder*>(owner);
  ++recorder->calls;
  if (payload != nullptr && size == sizeof(nd::Tick)) {
    nd::Tick value = 0;
    std::memcpy(&value, payload, sizeof(value));
    recorder->sum += value;
    recorder->last = value;
    recorder->order_hash = (recorder->order_hash ^ value) * 1099511628211ULL;
  }
}

void on_save_requested(void* owner, const void* payload, std::size_t size) {
  (void)payload; // SaveRequested не несёт данных; важны только счётчик и размер
  auto* recorder = static_cast<EventRecorder*>(owner);
  ++recorder->calls;
  recorder->payload_bytes += size;
}

// Счётчик задач TaskPool; контекст живёт на стеке теста до wait_all().
struct TaskCounter {
  std::atomic<int> calls{0};
};

void count_task(void* context) {
  auto* counter = static_cast<TaskCounter*>(context);
  counter->calls.fetch_add(1, std::memory_order_relaxed);
}

std::atomic<int> g_no_context_calls{0};
std::atomic<int> g_null_contexts{0};

void count_no_context(void* context) {
  if (context == nullptr) {
    g_null_contexts.fetch_add(1, std::memory_order_relaxed);
  }
  g_no_context_calls.fetch_add(1, std::memory_order_relaxed);
}

// Один publish с payload-Tick: используется и в многопоточном сценарии арен.
void publish_tick(nd::EventBus& bus, nd::Tick tick) {
  bus.publish(nd::EventId::TickEnd, tick);
}

} // namespace

TEST_CASE("core_integration: 1000 entities survive 1000 ticks", "[core_integration][stress]") {
  Scene scene = make_scene(kEntities);
  REQUIRE(scene.ecs.size() == static_cast<std::size_t>(kEntities));

  const TickMetrics metrics = run_entity_ticks(scene, kTicks, "ecs_1000_mixed");
  print_metrics("ecs_1000_mixed", metrics, kTicks);

  // Все сущности живы, компоненты не потеряны, значения в допустимых
  // диапазонах — это инвариант горячих пулов после тысячи шагов.
  //
  // Позиции: шаг +1 на чётном тике и -1 на нечётном, то есть за 1000 тиков
  // смещение возвращается к исходному. Сумма итоговых x равна сумме стартовых
  // (i % 64) по 1000 сущностям — это проверяет и сохранность компонентов, и
  // отсутствие «дрейфа» от чужого состояния.
  const std::uint64_t expected_x_sum = 31020; // sum(i % 64, i = 0..999)
  CHECK(scene.ecs.size() == static_cast<std::size_t>(kEntities));
  std::size_t visited = 0;
  std::uint64_t x_sum = 0;
  bool mood_valid = true;
  scene.ecs.for_each<nd::Position, nd::Needs, nd::Mood>(
      [&visited, &x_sum, &mood_valid](nd::EntityId, nd::Position& position, nd::Needs&,
                                      nd::Mood& mood) {
        ++visited;
        x_sum += static_cast<std::uint64_t>(static_cast<std::uint16_t>(position.tile.x));
        if (mood.stress < 0 || mood.stress > 100) {
          mood_valid = false;
        }
      });
  CHECK(visited == static_cast<std::size_t>(kEntities));
  CHECK(x_sum == expected_x_sum);
  CHECK(mood_valid);
  CHECK(scene.sink > 0);

  // Бюджет берём по минимуму тиков: загрузка машины не должна делать тест
  // флейком. Значение — из конфигурации (NEON_CORE_TICK_BUDGET_MS).
  CHECK(metrics.min_ms < NEON_CORE_TICK_BUDGET_MS);
  // Проценты монотонны: обратное означало бы баг профилировщика, а тест на
  // стыке модулей обязан это заметить.
  CHECK(metrics.min_ms <= metrics.p50_ms);
  CHECK(metrics.p50_ms <= metrics.p95_ms);
  CHECK(metrics.p95_ms <= metrics.p99_ms);
  CHECK(metrics.mean_ms >= metrics.min_ms);

  // После работы сохраняется инвариант часов из контракта на 1000 тиков.
  nd::Clock clock{};
  nd::advance(clock, static_cast<nd::Tick>(kTicks));
  CHECK(clock.tick == static_cast<nd::Tick>(kTicks));
  CHECK(clock.tick_in_day == static_cast<std::uint32_t>(kTicks));
  CHECK(clock.day == 1);
}

TEST_CASE("core_integration: empty tick stays under budget", "[core_integration][budget]") {
  const TickMetrics metrics = run_empty_ticks(kTicks);
  print_metrics("empty_tick", metrics, kTicks);

  CHECK(metrics.min_ms < NEON_CORE_EMPTY_TICK_BUDGET_MS);
  CHECK(metrics.p95_ms >= metrics.p50_ms);

  // Полный календарный проход: 1200 тиков = день, 336 дней = год.
  nd::Clock clock{};
  nd::advance(clock, nd::ticks_per_day);
  CHECK(clock.tick_in_day == 0);
  CHECK(clock.day == 2);
  CHECK(clock.month == 1);

  nd::advance(clock, nd::ticks_per_year - nd::ticks_per_day);
  CHECK(clock.year == 2);
  CHECK(clock.month == 1);
  CHECK(clock.day == 1);
  CHECK(clock.tick_in_day == 0);
}

TEST_CASE("core_integration: rng is reproducible and phase-isolated", "[core_integration]") {
  nd::Rng first = nd::seed_from_u64(0x5EED1234ULL);
  nd::Rng second = nd::seed_from_u64(0x5EED1234ULL);
  bool streams_equal = true;
  for (int i = 0; i < 64; ++i) {
    if (first.next_u32() != second.next_u32()) {
      streams_equal = false;
    }
  }
  CHECK(streams_equal);

  nd::Rng other = nd::seed_from_u64(0x5EED1235ULL);
  nd::Rng baseline = nd::seed_from_u64(0x5EED1234ULL);
  bool differs = false;
  for (int i = 0; i < 16; ++i) {
    if (other.next_u32() != baseline.next_u32()) {
      differs = true;
    }
  }
  CHECK(differs);

  // Диапазоны: next_float в [0, 1), range() включительно с обоих концов.
  nd::Rng floats = nd::seed_from_u64(7);
  bool floats_in_range = true;
  for (int i = 0; i < 4096; ++i) {
    const float value = floats.next_float();
    if (!(value >= 0.0f && value < 1.0f)) {
      floats_in_range = false;
    }
  }
  CHECK(floats_in_range);

  nd::Rng ints = nd::seed_from_u64(11);
  bool ints_in_range = true;
  bool saw_low = false;
  bool saw_high = false;
  for (int i = 0; i < 4096; ++i) {
    const int value = ints.range(-5, 5);
    if (value < -5 || value > 5) {
      ints_in_range = false;
    }
    saw_low = saw_low || value == -5;
    saw_high = saw_high || value == 5;
  }
  CHECK(ints_in_range);
  CHECK(saw_low);
  CHECK(saw_high);
  CHECK(ints.range(3, 3) == 3);

  // Разные фазы одного корневого сида дают разные потоки.
  nd::Rng phase0 = nd::split_rng(0xABCDEFULL, 0);
  nd::Rng phase1 = nd::split_rng(0xABCDEFULL, 1);
  bool phases_differ = false;
  for (int i = 0; i < 16; ++i) {
    if (phase0.next_u32() != phase1.next_u32()) {
      phases_differ = true;
    }
  }
  CHECK(phases_differ);
}

TEST_CASE("core_integration: event bus delivers payload for one tick", "[core_integration]") {
  nd::EventBus bus;
  EventRecorder recorder;
  bus.subscribe(nd::EventId::TickBegin, &recorder, &on_tick_begin);

  bus.publish(nd::EventId::TickBegin, static_cast<nd::Tick>(1));
  bus.publish(nd::EventId::TickBegin, static_cast<nd::Tick>(2));
  bus.publish(nd::EventId::TickBegin, static_cast<nd::Tick>(4));
  bus.dispatch();

  CHECK(recorder.calls == 3);
  CHECK(recorder.sum == 7);
  CHECK(recorder.last == 4);
  const std::uint64_t hash_first_tick = recorder.order_hash;

  // Payload живёт ровно один тик: повторный dispatch без publish ничего не
  // доставляет.
  bus.dispatch();
  CHECK(recorder.calls == 3);
  CHECK(recorder.order_hash == hash_first_tick);

  // Null payload с ненулевым размером — ошибка вызывающего: событие
  // отбрасывается, процесс не падает.
  bus.publish(nd::EventId::TickBegin, nullptr, sizeof(nd::Tick));
  bus.dispatch();
  CHECK(recorder.calls == 3);

  // unsubscribe снимает подписку этого owner'а.
  bus.unsubscribe(nd::EventId::TickBegin, &recorder);
  bus.publish(nd::EventId::TickBegin, static_cast<nd::Tick>(8));
  bus.dispatch();
  CHECK(recorder.calls == 3);

  // Событие без подписчиков не мешает другим id.
  EventRecorder save_recorder;
  bus.subscribe(nd::EventId::SaveRequested, &save_recorder, &on_save_requested);
  bus.publish(nd::EventId::SaveRequested, nullptr, 0);
  bus.dispatch();
  CHECK(save_recorder.calls == 1);
  CHECK(save_recorder.payload_bytes == 0u);
}

TEST_CASE("core_integration: event bus merges worker arenas", "[core_integration][threads]") {
  nd::EventBus bus;
  EventRecorder recorder;
  bus.subscribe(nd::EventId::TickEnd, &recorder, &on_tick_begin);

  constexpr int kThreads = 4;
  constexpr int kPerThread = 250;
  std::array<std::thread, kThreads> workers;
  for (int t = 0; t < kThreads; ++t) {
    workers[static_cast<std::size_t>(t)] = std::thread([&bus, t] {
      for (int i = 0; i < kPerThread; ++i) {
        publish_tick(bus, static_cast<nd::Tick>(t * kPerThread + i));
      }
    });
  }
  for (std::thread& worker : workers) {
    worker.join();
  }

  bus.dispatch();
  CHECK(recorder.calls == kThreads * kPerThread);
  CHECK(recorder.sum == static_cast<std::uint64_t>(kThreads * kPerThread - 1) *
                           static_cast<std::uint64_t>(kThreads * kPerThread) / 2u);

  // Повторный барьер без publish ничего не доставляет.
  bus.dispatch();
  CHECK(recorder.calls == kThreads * kPerThread);
}

TEST_CASE("core_integration: task pool runs four tasks", "[core_integration][threads]") {
  g_no_context_calls.store(0);
  g_null_contexts.store(0);

  nd::TaskPool pool(2); // фиксированное число воркеров — без зависимости от машины
  std::array<TaskCounter, 4> counters{};

  for (std::size_t i = 0; i < counters.size(); ++i) {
    pool.submit(count_task, &counters[i]);
  }
  pool.wait_all();

  for (const TaskCounter& counter : counters) {
    CHECK(counter.calls.load(std::memory_order_relaxed) == 1);
  }

  // Барьер идемпотентен, пул переиспользуется после wait_all().
  pool.wait_all();
  for (std::size_t i = 0; i < counters.size(); ++i) {
    pool.submit(count_task, &counters[i]);
  }
  pool.wait_all();
  for (const TaskCounter& counter : counters) {
    CHECK(counter.calls.load(std::memory_order_relaxed) == 2);
  }

  // Вариант submit без context: контракт обещает не-null context.
  pool.submit(count_no_context);
  pool.wait_all();
  CHECK(g_no_context_calls.load(std::memory_order_relaxed) == 1);
  CHECK(g_null_contexts.load(std::memory_order_relaxed) == 0);
}

TEST_CASE("core_integration: profiler reports percentiles and budgets", "[core_integration]") {
  nd::Profiler profiler(64);
  const nd::Profiler::SystemIndex movement =
      profiler.register_system("movement", nd::SystemBudget{2.0f, 4.0f});
  REQUIRE(movement != nd::Profiler::kInvalidSystem);
  CHECK(profiler.has_budget(movement));
  CHECK(profiler.all_budgets_present());

  // 100 замеров в кольцо на 64: samples ограничены ёмкостью, total — нет.
  for (int i = 0; i < 100; ++i) {
    profiler.record(movement, 0.01 * static_cast<double>(i));
  }
  const nd::SystemReport report = profiler.report(movement);
  CHECK(report.name == "movement");
  CHECK(report.samples == 64u);
  CHECK(report.total == 100u);
  CHECK(report.has_budget);
  CHECK(report.max_ms > 0.98);
  CHECK(report.p50_ms <= report.p95_ms);
  CHECK(report.p95_ms <= report.p99_ms);
  CHECK(report.last_ms > 0.98);
  CHECK(profiler.system_count() == 1u);

  // Бюджет нарушен: замер больше budget_ms.
  const nd::Profiler::SystemIndex hot =
      profiler.register_system("hot", nd::SystemBudget{0.5f, 0.5f});
  profiler.record(hot, 1.0);
  CHECK(profiler.budget_exceeded(hot));
  CHECK(profiler.any_budget_exceeded());

  // Система без бюджета: CI-гейт должен её видеть.
  profiler.record("adhoc", 0.2);
  CHECK_FALSE(profiler.has_budget(profiler.find_system("adhoc")));
  CHECK_FALSE(profiler.all_budgets_present());
  CHECK(profiler.systems_missing_budget().size() == 1u);

  // Отчёты для bench: стабильные заголовки CSV и поля JSON.
  const std::string csv = profiler.to_csv();
  CHECK(csv.find("name,p50_ms,p95_ms,p99_ms") != std::string::npos);
  CHECK(csv.find("rss_kb") != std::string::npos);
  CHECK(csv.find("movement") != std::string::npos);
  const std::string json = profiler.to_json();
  CHECK(json.find("\"p95_ms\"") != std::string::npos);
  CHECK(json.find("\"movement\"") != std::string::npos);
}

TEST_CASE("core_integration: ecs create/destroy leaves no live entities",
          "[core_integration][leaks]") {
  nd::ecs::Ecs ecs;
  for (int round = 0; round < 3; ++round) {
    std::vector<nd::EntityId> ids;
    ids.reserve(static_cast<std::size_t>(kEntities));
    for (int i = 0; i < kEntities; ++i) {
      const nd::EntityId entity = ecs.create();
      ecs.emplace<nd::Position>(entity, nd::Position{});
      ecs.emplace<nd::Needs>(entity, nd::Needs{});
      ids.push_back(entity);
    }
    CHECK(ecs.size() == static_cast<std::size_t>(kEntities));
    for (const nd::EntityId entity : ids) {
      ecs.destroy(entity);
    }
    CHECK(ecs.size() == 0u);
    for (const nd::EntityId entity : ids) {
      CHECK_FALSE(ecs.alive(entity));
    }
  }

  // clear() сбрасывает всё разом; сырое значение дескриптора переживает
  // round-trip, но оживлять его через entity_from_value() нельзя.
  const nd::EntityId survivor = ecs.create();
  ecs.emplace<nd::Mood>(survivor, nd::Mood{});
  const std::uint32_t raw = nd::ecs::entity_value(survivor);
  CHECK(nd::ecs::entity_from_value(raw) == survivor);
  ecs.clear();
  CHECK(ecs.size() == 0u);
  CHECK_FALSE(ecs.alive(survivor));
}
