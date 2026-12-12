#pragma once

// ---------------------------------------------------------------------------
// contracts/ml.hpp
// Stability: PROVISIONAL (docs/CONTRACTS.md §1.1).
//
// Optional OpenAI-compatible ML client (docs/ML.md). ML never runs in the hot
// simulation loop: requests are queued to an IO thread, poll() is
// non-blocking, and every caller must have a deterministic fallback.
// ---------------------------------------------------------------------------

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

#include "contracts/core.hpp"

namespace nd {

// Order is part of the settings format; do not renumber.
enum class MlTask : std::uint8_t {
  CombatForecast = 0,
  ActionForecast = 1,
  EventText = 2,
  DialogueText = 3,
  EconomyHint = 4,
};

inline constexpr std::size_t kMlTaskCount = 5;

constexpr std::size_t ml_task_index(MlTask task) noexcept {
  switch (task) {
  case MlTask::CombatForecast:
    return 0;
  case MlTask::ActionForecast:
    return 1;
  case MlTask::EventText:
    return 2;
  case MlTask::DialogueText:
    return 3;
  case MlTask::EconomyHint:
    return 4;
  }
  return 0;
}

// Settings mirror of user://settings.json (data/schema/ml.schema.json,
// docs/ML.md §2). `api_key` is a secret: it is never written to saves or logs.
// `temperature` is the sampling temperature (0..2). `tasks` is indexed by
// ml_task_index() and its size (5) is part of the settings format.
// `cache` enables the session TTL cache keyed by (task, payload, model);
// `show_indicator` toggles the UI request indicator.
struct MlConfig {
  bool enabled = false;
  std::string base_url;
  std::string model;
  std::string api_key;
  std::int32_t timeout_ms = 4000;
  std::int32_t max_tokens = 300;
  float temperature = 0.7f;
  std::array<bool, kMlTaskCount> tasks{};
  bool cache = true;
  bool show_indicator = true;
};

struct MlRequest {
  MlTask task = MlTask::CombatForecast;
  std::string payload_json; // input, validated by the task schema
  Tick created_tick = 0;
};

struct MlResult {
  bool ok = false;
  std::string json;        // output, validated by the task schema
  float confidence = 0.0f; // 0..1, model-reported
  std::string error;       // empty when ok == true
};

// Implemented by ml. All methods are called from the simulation/UI thread;
// the implementation owns its IO thread and all mutable state (private Impl),
// and may be polled every tick. This contract deliberately carries no state.
class MlClient {
public:
  virtual ~MlClient() = default;

  virtual void configure(const MlConfig& cfg) = 0;
  virtual void enqueue(MlRequest req) = 0; // takes ownership of req
  virtual bool poll(MlResult& out) = 0;    // false when the queue is empty
  virtual void cancel_stale(Tick current_tick) = 0;
};

} // namespace nd
