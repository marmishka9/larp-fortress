#include "prof.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iomanip>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#if defined(__APPLE__) || defined(__linux__) || defined(__unix__)
#include <sys/resource.h>
#endif

namespace nd {
namespace {

// Процентиль по уже отсортированному массиву с линейной интерполяцией между
// соседними отсчётами. Для пустого входа — 0. Монотонность по q гарантирует
// p50 <= p95 <= p99.
double percentile_sorted(const std::vector<double>& sorted, double q) {
  if (sorted.empty()) {
    return 0.0;
  }
  const double clamped = q < 0.0 ? 0.0 : (q > 1.0 ? 1.0 : q);
  const double pos = clamped * static_cast<double>(sorted.size() - 1);
  const auto lo = static_cast<std::size_t>(pos);
  const std::size_t hi = lo + 1 < sorted.size() ? lo + 1 : lo;
  const double frac = pos - static_cast<double>(lo);
  return sorted[lo] + (sorted[hi] - sorted[lo]) * frac;
}

// Экранирование строки для JSON. Имена систем обычно простые, но кавычки и
// управляющие символы не должны ломать документ.
std::string json_escape(const std::string& in) {
  std::string out;
  out.reserve(in.size());
  for (char c : in) {
    switch (c) {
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
      if (static_cast<unsigned char>(c) < 0x20u) {
        char buffer[7];
        std::snprintf(buffer, sizeof(buffer), "\\u%04x",
                      static_cast<unsigned>(static_cast<unsigned char>(c)));
        out += buffer;
      } else {
        out += c;
      }
      break;
    }
  }
  return out;
}

// Поле CSV: при необходимости оборачиваем в кавычки и удваиваем кавычки.
std::string csv_field(const std::string& value) {
  if (value.find_first_of(",\"\n\r") == std::string::npos) {
    return value;
  }
  std::string out;
  out.reserve(value.size() + 2);
  out += '"';
  for (char c : value) {
    if (c == '"') {
      out += '"';
    }
    out += c;
  }
  out += '"';
  return out;
}

// Пиковый RSS процесса в килобайтах. Единственный источник «RSS» в отчёте:
// getrusage есть в POSIX, внешних зависимостей не требует.
//   * macOS: ru_maxrss в байтах;
//   * Linux/прочие Unix: ru_maxrss в килобайтах.
std::uint64_t current_rss_kb() {
#if defined(__APPLE__)
  struct rusage usage{};
  if (getrusage(RUSAGE_SELF, &usage) == 0) {
    return static_cast<std::uint64_t>(usage.ru_maxrss) / 1024u;
  }
  return 0;
#elif defined(__linux__) || defined(__unix__)
  struct rusage usage{};
  if (getrusage(RUSAGE_SELF, &usage) == 0) {
    return static_cast<std::uint64_t>(usage.ru_maxrss);
  }
  return 0;
#else
  return 0;
#endif
}

// Пишет JSON-массив зон. parent — path родителя или пустая строка для корня;
// сами отчёты берутся готовыми, чтобы не считать снимок дважды.
void append_zone_array(std::ostringstream& out, const Profiler& profiler) {
  const std::vector<ZoneReport> zones = profiler.zone_reports();
  out << '[';
  for (std::size_t i = 0; i < zones.size(); ++i) {
    if (i != 0) {
      out << ',';
    }
    const ZoneReport& row = zones[i];
    const std::string parent =
        row.parent == Profiler::kInvalidZone ? std::string{} : zones[row.parent].path;
    out << "{\"path\":\"" << json_escape(row.path) << "\"";
    out << ",\"name\":\"" << json_escape(row.name) << "\"";
    out << ",\"parent\":\"" << json_escape(parent) << "\"";
    out << ",\"depth\":" << row.depth;
    out << ",\"calls\":" << row.calls;
    out << ",\"total_ms\":" << row.total_ms;
    out << ",\"self_ms\":" << row.self_ms;
    out << ",\"mean_ms\":" << row.mean_ms;
    out << ",\"max_ms\":" << row.max_ms;
    out << ",\"last_ms\":" << row.last_ms;
    out << '}';
  }
  out << ']';
}

} // namespace

Profiler::Profiler(std::size_t ring_capacity)
    : ring_capacity_(ring_capacity == 0 ? 1 : ring_capacity) {
  zone_stack_.reserve(kDefaultZoneStackDepth);
}

Profiler::SystemIndex Profiler::register_system(const char* name, SystemBudget budget) {
  if (name == nullptr || name[0] == '\0') {
    return kInvalidSystem;
  }
  const SystemIndex existing = find_system(name);
  if (existing != kInvalidSystem) {
    systems_[existing].budget = budget;
    return existing;
  }
  State state;
  state.name = name;
  state.budget = budget;
  state.ring.assign(ring_capacity_, 0.0);
  systems_.push_back(std::move(state));
  return systems_.size() - 1;
}

Profiler::SystemIndex Profiler::ensure_system(const char* name) {
  const SystemIndex existing = find_system(name);
  if (existing != kInvalidSystem) {
    return existing;
  }
  return register_system(name, SystemBudget{});
}

Profiler::SystemIndex Profiler::find_system(const char* name) const noexcept {
  if (name == nullptr) {
    return kInvalidSystem;
  }
  for (std::size_t i = 0; i < systems_.size(); ++i) {
    if (systems_[i].name == name) {
      return i;
    }
  }
  return kInvalidSystem;
}

const char* Profiler::system_name(SystemIndex index) const noexcept {
  if (index >= systems_.size()) {
    return "";
  }
  return systems_[index].name.c_str();
}

void Profiler::clear() noexcept {
  for (State& state : systems_) {
    state.head = 0;
    state.count = 0;
    state.total = 0;
    state.last_ms = 0.0;
    state.max_ms = 0.0;
    state.begin_time = std::chrono::steady_clock::time_point{};
    state.timing = false;
  }
  for (ZoneState& zone : zones_) {
    zone.calls = 0;
    zone.total_ms = 0.0;
    zone.self_ms = 0.0;
    zone.last_ms = 0.0;
    zone.max_ms = 0.0;
  }
  zone_stack_.clear();
  peak_zone_depth_ = 0;
}

void Profiler::begin(SystemIndex index) noexcept {
  if (index >= systems_.size()) {
    return;
  }
  State& state = systems_[index];
  state.begin_time = std::chrono::steady_clock::now();
  state.timing = true;
}

void Profiler::end(SystemIndex index) noexcept {
  if (index >= systems_.size()) {
    return;
  }
  State& state = systems_[index];
  if (!state.timing) {
    return;
  }
  const auto now = std::chrono::steady_clock::now();
  const double elapsed_ms =
      std::chrono::duration<double, std::milli>(now - state.begin_time).count();
  state.timing = false;
  record(index, elapsed_ms);
}

void Profiler::begin(const char* name) {
  const SystemIndex index = ensure_system(name);
  if (index != kInvalidSystem) {
    begin(index);
  }
}

void Profiler::end(const char* name) {
  const SystemIndex index = find_system(name);
  if (index != kInvalidSystem) {
    end(index);
  }
}

void Profiler::record(SystemIndex index, double elapsed_ms) noexcept {
  if (index >= systems_.size()) {
    return;
  }
  State& state = systems_[index];
  if (state.ring.empty()) {
    state.ring.assign(ring_capacity_, 0.0);
  }
  state.ring[state.head] = elapsed_ms;
  state.head = (state.head + 1) % state.ring.size();
  if (state.count < state.ring.size()) {
    ++state.count;
  }
  ++state.total;
  state.last_ms = elapsed_ms;
  if (elapsed_ms > state.max_ms) {
    state.max_ms = elapsed_ms;
  }
}

void Profiler::record(const char* name, double elapsed_ms) {
  const SystemIndex index = ensure_system(name);
  if (index != kInvalidSystem) {
    record(index, elapsed_ms);
  }
}

bool Profiler::has_budget(SystemIndex index) const noexcept {
  if (index >= systems_.size()) {
    return false;
  }
  return systems_[index].budget.valid();
}

bool Profiler::budget_exceeded(SystemIndex index) const noexcept {
  if (index >= systems_.size()) {
    return false;
  }
  const State& state = systems_[index];
  if (!state.budget.valid()) {
    return false;
  }
  return state.max_ms > static_cast<double>(state.budget.budget_ms);
}

bool Profiler::budget_exceeded(const char* name) const noexcept {
  return budget_exceeded(find_system(name));
}

bool Profiler::any_budget_exceeded() const noexcept {
  for (std::size_t i = 0; i < systems_.size(); ++i) {
    if (budget_exceeded(i)) {
      return true;
    }
  }
  return false;
}

bool Profiler::all_budgets_present() const noexcept {
  for (const State& state : systems_) {
    if (!state.budget.valid()) {
      return false;
    }
  }
  return true;
}

std::vector<std::string> Profiler::systems_missing_budget() const {
  std::vector<std::string> missing;
  for (const State& state : systems_) {
    if (!state.budget.valid()) {
      missing.push_back(state.name);
    }
  }
  return missing;
}

SystemReport Profiler::report(SystemIndex index) const {
  SystemReport result;
  if (index >= systems_.size()) {
    return result;
  }
  const State& state = systems_[index];
  result.name = state.name;
  result.budget = state.budget;
  result.samples = state.count;
  result.total = state.total;
  result.last_ms = state.last_ms;
  result.max_ms = state.max_ms;
  result.has_budget = state.budget.valid();

  std::vector<double> sorted;
  sorted.reserve(state.count);
  double sum = 0.0;
  for (std::size_t i = 0; i < state.count; ++i) {
    const double value = state.ring[i];
    sorted.push_back(value);
    sum += value;
  }
  if (!sorted.empty()) {
    result.mean_ms = sum / static_cast<double>(sorted.size());
  }
  std::sort(sorted.begin(), sorted.end());
  result.p50_ms = percentile_sorted(sorted, 0.50);
  result.p95_ms = percentile_sorted(sorted, 0.95);
  result.p99_ms = percentile_sorted(sorted, 0.99);
  result.budget_exceeded =
      result.has_budget && result.max_ms > static_cast<double>(state.budget.budget_ms);
  return result;
}

std::vector<SystemReport> Profiler::reports() const {
  std::vector<SystemReport> result;
  result.reserve(systems_.size());
  for (std::size_t i = 0; i < systems_.size(); ++i) {
    result.push_back(report(i));
  }
  return result;
}

Profiler::ZoneIndex Profiler::register_zone(const char* name, ZoneIndex parent) {
  if (name == nullptr || name[0] == '\0') {
    return kInvalidZone;
  }
  if (parent != kInvalidZone && parent >= zones_.size()) {
    parent = kInvalidZone;
  }

  std::string path;
  if (parent != kInvalidZone) {
    path = zones_[parent].path;
    path += '/';
  }
  path += name;

  for (std::size_t i = 0; i < zones_.size(); ++i) {
    if (zones_[i].path == path) {
      return i;
    }
  }

  ZoneState zone;
  zone.name = name;
  zone.path = std::move(path);
  zone.parent = parent;
  zone.depth = parent == kInvalidZone ? 0u : zones_[parent].depth + 1u;
  zones_.push_back(std::move(zone));
  return zones_.size() - 1;
}

Profiler::ZoneIndex Profiler::register_zone_path(const char* path) {
  if (path == nullptr || path[0] == '\0') {
    return kInvalidZone;
  }
  ZoneIndex parent = kInvalidZone;
  const char* begin = path;
  for (;;) {
    const char* slash = std::strchr(begin, '/');
    const std::size_t length =
        slash == nullptr ? std::strlen(begin) : static_cast<std::size_t>(slash - begin);
    if (length != 0) {
      const std::string segment(begin, length);
      parent = register_zone(segment.c_str(), parent);
      if (parent == kInvalidZone) {
        return kInvalidZone;
      }
    }
    if (slash == nullptr) {
      break;
    }
    begin = slash + 1;
  }
  return parent;
}

Profiler::ZoneIndex Profiler::find_zone(const char* path) const noexcept {
  if (path == nullptr || path[0] == '\0') {
    return kInvalidZone;
  }
  for (std::size_t i = 0; i < zones_.size(); ++i) {
    if (zones_[i].path == path) {
      return i;
    }
  }
  return kInvalidZone;
}

const char* Profiler::zone_path(ZoneIndex index) const noexcept {
  if (index >= zones_.size()) {
    return "";
  }
  return zones_[index].path.c_str();
}

const char* Profiler::zone_name(ZoneIndex index) const noexcept {
  if (index >= zones_.size()) {
    return "";
  }
  return zones_[index].name.c_str();
}

void Profiler::zone_begin(ZoneIndex index) noexcept {
  if (index >= zones_.size()) {
    return;
  }
  ZoneFrame frame;
  frame.zone = index;
  frame.start = std::chrono::steady_clock::now();
  zone_stack_.push_back(frame);
  if (zone_stack_.size() > peak_zone_depth_) {
    peak_zone_depth_ = zone_stack_.size();
  }
}

void Profiler::zone_end(ZoneIndex index) noexcept {
  if (zone_stack_.empty()) {
    return;
  }
  ZoneFrame& frame = zone_stack_.back();
  if (frame.zone != index) {
    return; // нарушение LIFO: замер не пишем, стек не ломаем
  }
  const auto now = std::chrono::steady_clock::now();
  const double elapsed_ms = std::chrono::duration<double, std::milli>(now - frame.start).count();
  const double child_ms = frame.child_ms;
  const double self_ms = elapsed_ms > child_ms ? elapsed_ms - child_ms : 0.0;

  ZoneState& zone = zones_[index];
  ++zone.calls;
  zone.last_ms = elapsed_ms;
  zone.total_ms += elapsed_ms;
  zone.self_ms += self_ms;
  if (elapsed_ms > zone.max_ms) {
    zone.max_ms = elapsed_ms;
  }

  zone_stack_.pop_back();
  if (!zone_stack_.empty()) {
    zone_stack_.back().child_ms += elapsed_ms;
  }
}

ZoneReport Profiler::zone_report(ZoneIndex index) const {
  ZoneReport result;
  if (index >= zones_.size()) {
    return result;
  }
  const ZoneState& zone = zones_[index];
  result.name = zone.name;
  result.path = zone.path;
  result.parent = zone.parent;
  result.depth = zone.depth;
  result.calls = zone.calls;
  result.total_ms = zone.total_ms;
  result.self_ms = zone.self_ms;
  result.last_ms = zone.last_ms;
  result.max_ms = zone.max_ms;
  if (zone.calls != 0) {
    result.mean_ms = zone.total_ms / static_cast<double>(zone.calls);
  }
  return result;
}

std::vector<ZoneReport> Profiler::zone_reports() const {
  std::vector<ZoneReport> result;
  result.reserve(zones_.size());
  for (std::size_t i = 0; i < zones_.size(); ++i) {
    result.push_back(zone_report(i));
  }
  return result;
}

std::string Profiler::zones_to_csv() const {
  std::ostringstream out;
  out << std::fixed << std::setprecision(6);
  out << "path,name,parent,depth,calls,total_ms,self_ms,mean_ms,max_ms,last_ms\n";
  for (std::size_t i = 0; i < zones_.size(); ++i) {
    const ZoneReport row = zone_report(i);
    const std::string parent = row.parent == kInvalidZone ? std::string{} : zones_[row.parent].path;
    out << csv_field(row.path) << ',' << csv_field(row.name) << ',' << csv_field(parent) << ','
        << row.depth << ',' << row.calls << ',' << row.total_ms << ',' << row.self_ms << ','
        << row.mean_ms << ',' << row.max_ms << ',' << row.last_ms << '\n';
  }
  return out.str();
}

std::string Profiler::zones_to_json() const {
  std::ostringstream out;
  out << std::fixed << std::setprecision(6);
  out << "{\"zones\":";
  append_zone_array(out, *this);
  out << '}';
  return out.str();
}

std::string Profiler::to_csv() const {
  std::ostringstream out;
  out << std::fixed << std::setprecision(6);
  out << "name,p50_ms,p95_ms,p99_ms,mean_ms,max_ms,last_ms,samples,total,"
         "budget_ms,max_cpu_ms,has_budget,budget_exceeded,rss_kb\n";

  const std::uint64_t rss_kb = current_rss_kb();
  for (std::size_t i = 0; i < systems_.size(); ++i) {
    const SystemReport row = report(i);
    out << csv_field(row.name) << ',' << row.p50_ms << ',' << row.p95_ms << ',' << row.p99_ms << ','
        << row.mean_ms << ',' << row.max_ms << ',' << row.last_ms << ',' << row.samples << ','
        << row.total << ',' << static_cast<double>(row.budget.budget_ms) << ','
        << static_cast<double>(row.budget.max_cpu_ms) << ',' << (row.has_budget ? 1 : 0) << ','
        << (row.budget_exceeded ? 1 : 0) << ',' << rss_kb << '\n';
  }
  return out.str();
}

std::string Profiler::to_json() const {
  std::ostringstream out;
  out << std::fixed << std::setprecision(6);
  out << "{\"rss_kb\":" << current_rss_kb() << ",\"systems\":[";
  for (std::size_t i = 0; i < systems_.size(); ++i) {
    if (i != 0) {
      out << ',';
    }
    const SystemReport row = report(i);
    out << "{\"name\":\"" << json_escape(row.name) << "\"";
    out << ",\"p50_ms\":" << row.p50_ms;
    out << ",\"p95_ms\":" << row.p95_ms;
    out << ",\"p99_ms\":" << row.p99_ms;
    out << ",\"mean_ms\":" << row.mean_ms;
    out << ",\"max_ms\":" << row.max_ms;
    out << ",\"last_ms\":" << row.last_ms;
    out << ",\"samples\":" << row.samples;
    out << ",\"total\":" << row.total;
    out << ",\"budget_ms\":" << static_cast<double>(row.budget.budget_ms);
    out << ",\"max_cpu_ms\":" << static_cast<double>(row.budget.max_cpu_ms);
    out << ",\"has_budget\":" << (row.has_budget ? "true" : "false");
    out << ",\"budget_exceeded\":" << (row.budget_exceeded ? "true" : "false");
    out << '}';
  }
  out << "],\"zones\":";
  append_zone_array(out, *this);
  out << '}';
  return out.str();
}

ScopedTimer::ScopedTimer() noexcept : start_(std::chrono::steady_clock::now()) {}

ScopedTimer::ScopedTimer(Profiler& profiler, const char* system) noexcept
    : start_(std::chrono::steady_clock::now()), profiler_(&profiler), system_(system) {}

ScopedTimer::ScopedTimer(Profiler& profiler, Profiler::SystemIndex system) noexcept
    : start_(std::chrono::steady_clock::now()), profiler_(&profiler), system_index_(system) {}

ScopedTimer::~ScopedTimer() {
  stop();
}

double ScopedTimer::stop() noexcept {
  if (stopped_) {
    return elapsed_ms_;
  }
  const auto now = std::chrono::steady_clock::now();
  elapsed_ms_ = std::chrono::duration<double, std::milli>(now - start_).count();
  stopped_ = true;
  if (profiler_ != nullptr) {
    if (system_index_ != Profiler::kInvalidSystem) {
      profiler_->record(system_index_, elapsed_ms_);
    } else if (system_ != nullptr) {
      profiler_->record(system_, elapsed_ms_);
    }
  }
  return elapsed_ms_;
}

double ScopedTimer::elapsed_ms() const noexcept {
  if (stopped_) {
    return elapsed_ms_;
  }
  const auto now = std::chrono::steady_clock::now();
  return std::chrono::duration<double, std::milli>(now - start_).count();
}

void ScopedTimer::reset() noexcept {
  start_ = std::chrono::steady_clock::now();
  elapsed_ms_ = 0.0;
  stopped_ = false;
}

} // namespace nd
