#pragma once

// ---------------------------------------------------------------------------
// src/core/prof/prof.hpp — профилирование систем и бюджеты (M1-PROF-01/02).
//
// Зона: src/core/prof/** (AGENTS.md §2).
//
// Что здесь:
//   * SystemBudget — бюджет системы из SystemDesc: wall-time на вызов
//     (`budget_ms`) и суммарный CPU на тик (`max_cpu_ms`), docs/PERFORMANCE.md §2;
//   * Profiler — регистрация систем, ручные `begin`/`end`, запись замеров и
//     накопление p50/p95/p99 по кольцевому буферу фиксированной ёмкости;
//   * дерево зон (M1-PROF-02): register_zone()/register_zone_path() задают
//     иерархию, zone_begin()/zone_end() ведут стек, total_ms включает детей, а
//     self_ms — собственное время зоны;
//   * ScopedZone — RAII-зона с накладными расходами < kScopeOverheadBudgetNs:
//     индекс зоны кэшируется в scope, поиск по строке в горячем пути не нужен;
//   * ScopedTimer — RAII-таймер на std::chrono::steady_clock; по умолчанию
//     просто измеряет интервал, с Profiler — пишет замер на разрушении;
//   * to_csv()/to_json()/zones_to_csv()/zones_to_json() — отчёт для bench, без
//     сторонних зависимостей.
//
// Вложенные зоны:
//
//   const auto tick = prof.register_zone_path("tick");
//   const auto needs = prof.register_zone_path("tick/system.needs");
//   {
//     ScopedZone outer(prof, tick);
//     { ScopedZone inner(prof, needs); needs_system(); }
//   }
//   // tick.total_ms >= needs.total_ms, tick.self_ms не включает needs.total_ms.
//
// Интеграция с контрактом sim.hpp (SystemDesc/Scheduler) намеренно оставлена
// снаружи: профилировщик принимает имя и SystemBudget, а Scheduler подключит
// его позже, не меняя этот заголовок:
//
//   Profiler prof;
//   const auto idx = prof.register_system(desc.name,
//                                         SystemBudget{desc.budget_ms, desc.max_cpu_ms});
//   // вокруг вызова системы:
//   { ScopedTimer t(prof, desc.name); desc.fn(ctx, desc.user); }
//
// Потокобезопасность: Profiler и ScopedTimer не синхронизированы. Профиль
// собирается на потоке-диспетчере (барьер тика), как и в контракте Scheduler.
// ---------------------------------------------------------------------------

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace nd {

// Ёмкость кольца замеров по умолчанию. 1024 покрывает задачу «1000 записей»
// без вытеснения; при переполнении старые замеры вытесняются новыми.
inline constexpr std::size_t kDefaultProfilerRing = 1024;

// Бюджет накладных расходов пары zone_begin()/zone_end() сверх двух чтений
// steady_clock (M1-PROF-02). Проверяется тестом [core_prof][perf].
inline constexpr double kScopeOverheadBudgetNs = 50.0;

// Стартовая ёмкость стека зон. Глубина больше — редкость; при переполнении
// vector вырастет, но это уже не горячий путь.
inline constexpr std::size_t kDefaultZoneStackDepth = 64;

// Бюджеты системы — те же единицы, что и в SystemDesc (миллисекунды).
// valid() требует оба поля: CI-гейт запрещает систему без бюджета
// (docs/PERFORMANCE.md §2, tasks/M1_core.yaml M1-PROF-01).
struct SystemBudget {
  float budget_ms = 0.0f;  // wall-time на один вызов системы
  float max_cpu_ms = 0.0f; // суммарный CPU-бюджет на тик

  constexpr bool valid() const noexcept {
    return budget_ms > 0.0f && max_cpu_ms > 0.0f;
  }
};

// Неизменяемый снимок статистики одной системы. Проценты считаются по текущему
// содержимому кольца; samples — сколько замеров в кольце, total — сколько всего
// записано за время жизни Profiler.
struct SystemReport {
  std::string name;
  SystemBudget budget{};
  std::size_t samples = 0;
  std::size_t total = 0;
  double last_ms = 0.0;
  double mean_ms = 0.0;
  double max_ms = 0.0;
  double p50_ms = 0.0;
  double p95_ms = 0.0;
  double p99_ms = 0.0;
  bool has_budget = false;
  bool budget_exceeded = false; // хотя бы один замер в кольце превысил budget_ms
};

// Снимок статистики одной зоны дерева. total_ms — inclusive (включает
// вложенные зоны), self_ms — exclusive (собственное время без детей). depth 0
// у корня, path строится через '/' при регистрации.
struct ZoneReport {
  std::string name;
  std::string path;
  std::size_t parent = static_cast<std::size_t>(-1);
  std::uint32_t depth = 0;
  std::size_t calls = 0;
  double total_ms = 0.0;
  double self_ms = 0.0;
  double mean_ms = 0.0;
  double max_ms = 0.0;
  double last_ms = 0.0;
};

// Сборщик замеров по системам. Кольцо на каждую систему выделяется один раз в
// register_system(); запись замера не аллоцирует (в отличие от reports()).
class Profiler {
public:
  using SystemIndex = std::size_t;
  static constexpr SystemIndex kInvalidSystem = static_cast<SystemIndex>(-1);
  using ZoneIndex = std::size_t;
  static constexpr ZoneIndex kInvalidZone = static_cast<ZoneIndex>(-1);

  explicit Profiler(std::size_t ring_capacity = kDefaultProfilerRing);

  // Регистрирует систему и возвращает её индекс. Повторная регистрация с тем же
  // именем не создаёт дубликат, а обновляет бюджет (накопленные замеры
  // сохраняются). Пустое/нулевое имя — kInvalidSystem.
  SystemIndex register_system(const char* name, SystemBudget budget);

  // Поиск без регистрации. Возвращает kInvalidSystem, если имя не найдено.
  SystemIndex find_system(const char* name) const noexcept;

  std::size_t system_count() const noexcept {
    return systems_.size();
  }
  const char* system_name(SystemIndex index) const noexcept;

  // Сбрасывает замеры и статистику зон, сохраняя регистрации и бюджеты.
  void clear() noexcept;

  // Ручная инструментация: begin() запоминает момент старта, end() пишет
  // прошедшее время в кольцо. end() без begin() — no-op.
  void begin(SystemIndex index) noexcept;
  void end(SystemIndex index) noexcept;
  void begin(const char* name);
  void end(const char* name);

  // Прямая запись замера. name-вариант при неизвестном имени регистрирует
  // систему с пустым бюджетом (её пометит systems_missing_budget()).
  void record(SystemIndex index, double elapsed_ms) noexcept;
  void record(const char* name, double elapsed_ms);

  bool has_budget(SystemIndex index) const noexcept;
  bool budget_exceeded(SystemIndex index) const noexcept;
  bool budget_exceeded(const char* name) const noexcept;
  bool any_budget_exceeded() const noexcept;
  bool all_budgets_present() const noexcept;
  std::vector<std::string> systems_missing_budget() const;

  SystemReport report(SystemIndex index) const;
  std::vector<SystemReport> reports() const;

  // --- дерево зон (M1-PROF-02) --------------------------------------------
  // Регистрирует зону с одним сегментом имени. parent == kInvalidZone — корень.
  // Повторная регистрация того же path возвращает существующий индекс.
  ZoneIndex register_zone(const char* name, ZoneIndex parent = kInvalidZone);
  // Регистрирует путь "tick/system.needs", создавая недостающих родителей.
  // Пустые сегменты ("a//b") пропускаются. Возвращает индекс листа.
  ZoneIndex register_zone_path(const char* path);
  // Поиск по полному path без регистрации.
  ZoneIndex find_zone(const char* path) const noexcept;
  std::size_t zone_count() const noexcept {
    return zones_.size();
  }
  const char* zone_path(ZoneIndex index) const noexcept;
  const char* zone_name(ZoneIndex index) const noexcept;

  // Стек активных зон. Пары begin/end обязаны быть вложенными (LIFO): RAII
  // ScopedZone гарантирует это. end() не для верхней зоны — no-op.
  void zone_begin(ZoneIndex index) noexcept;
  void zone_end(ZoneIndex index) noexcept;
  std::size_t zone_depth() const noexcept {
    return zone_stack_.size();
  }
  std::size_t peak_zone_depth() const noexcept {
    return peak_zone_depth_;
  }

  ZoneReport zone_report(ZoneIndex index) const;
  std::vector<ZoneReport> zone_reports() const;

  // Экспорт дерева зон. CSV — по строке на зону; JSON — валидный документ
  // {"zones":[...]}, который to_json() встраивает в общий отчёт.
  std::string zones_to_csv() const;
  std::string zones_to_json() const;

  // Отчёты для bench. Формат стабилен и не тянет внешних зависимостей.
  // rss_kb — пиковый RSS процесса (getrusage); 0, если платформа не умеет.
  std::string to_csv() const;
  std::string to_json() const;

  std::size_t ring_capacity() const noexcept {
    return ring_capacity_;
  }

private:
  struct State {
    std::string name;
    SystemBudget budget{};
    std::vector<double> ring;
    std::size_t head = 0;  // следующая ячейка на запись
    std::size_t count = 0; // валидных замеров в кольце (<= ring.size())
    std::size_t total = 0; // всего записано за время жизни
    double last_ms = 0.0;
    double max_ms = 0.0; // максимум за всё время (учитывает вытесненные замеры)
    std::chrono::steady_clock::time_point begin_time{};
    bool timing = false;
  };

  // Дерево зон: регистрация отдельно от стека, чтобы путь считался один раз.
  struct ZoneState {
    std::string name;
    std::string path;
    ZoneIndex parent = kInvalidZone;
    std::uint32_t depth = 0;
    std::size_t calls = 0;
    double total_ms = 0.0; // inclusive
    double self_ms = 0.0;  // exclusive
    double last_ms = 0.0;
    double max_ms = 0.0;
  };

  struct ZoneFrame {
    ZoneIndex zone = kInvalidZone;
    std::chrono::steady_clock::time_point start{};
    double child_ms = 0.0; // суммарное inclusive-время вложенных зон
  };

  SystemIndex ensure_system(const char* name);

  std::size_t ring_capacity_;
  std::vector<State> systems_;
  std::vector<ZoneState> zones_;
  std::vector<ZoneFrame> zone_stack_;
  std::size_t peak_zone_depth_ = 0;
};

// RAII-зона дерева. Индекс кэшируется, поэтому вход/выход не ищут строку и не
// аллоцируют (M1-PROF-02, бюджет накладных — kScopeOverheadBudgetNs).
// Вложенность выражается естественно: время ребёнка вычитается из self_ms
// родителя, а из total_ms родителя — нет.
class ScopedZone {
public:
  ScopedZone() noexcept = default;
  ScopedZone(Profiler& profiler, Profiler::ZoneIndex zone) noexcept
      : profiler_(&profiler), zone_(zone) {
    profiler_->zone_begin(zone_);
  }
  ~ScopedZone() {
    end();
  }

  ScopedZone(const ScopedZone&) = delete;
  ScopedZone& operator=(const ScopedZone&) = delete;
  ScopedZone(ScopedZone&&) = delete;
  ScopedZone& operator=(ScopedZone&&) = delete;

  // Явно закрывает зону; повторный вызов идемпотентен.
  void end() noexcept {
    if (profiler_ != nullptr) {
      profiler_->zone_end(zone_);
      profiler_ = nullptr;
      zone_ = Profiler::kInvalidZone;
    }
  }

  bool active() const noexcept {
    return profiler_ != nullptr;
  }

  Profiler::ZoneIndex index() const noexcept {
    return zone_;
  }

private:
  Profiler* profiler_ = nullptr;
  Profiler::ZoneIndex zone_ = Profiler::kInvalidZone;
};

// RAII-таймер. Без аргументов измеряет интервал, который можно забрать через
// stop()/elapsed_ms(). С Profiler записывает замер в систему `system` на
// разрушении (или при явном stop()). Повторный stop() идемпотентен. Вариант с
// SystemIndex не ищет систему по имени — предпочтителен в горячем пути.
class ScopedTimer {
public:
  ScopedTimer() noexcept;
  ScopedTimer(Profiler& profiler, const char* system) noexcept;
  ScopedTimer(Profiler& profiler, Profiler::SystemIndex system) noexcept;
  ~ScopedTimer();

  ScopedTimer(const ScopedTimer&) = delete;
  ScopedTimer& operator=(const ScopedTimer&) = delete;
  ScopedTimer(ScopedTimer&&) = delete;
  ScopedTimer& operator=(ScopedTimer&&) = delete;

  // Останавливает таймер (если ещё идет), при необходимости пишет замер и
  // возвращает прошедшие миллисекунды.
  double stop() noexcept;

  // Прошедшие миллисекунды: измеренные после stop() или текущие до него.
  double elapsed_ms() const noexcept;

  bool stopped() const noexcept {
    return stopped_;
  }

  // Перезапускает таймер с тем же Profiler/именем системы.
  void reset() noexcept;

private:
  std::chrono::steady_clock::time_point start_;
  Profiler* profiler_ = nullptr;
  const char* system_ = nullptr;
  Profiler::SystemIndex system_index_ = Profiler::kInvalidSystem;
  double elapsed_ms_ = 0.0;
  bool stopped_ = false;
};

} // namespace nd
