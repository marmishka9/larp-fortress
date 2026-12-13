#include "rng_streams.hpp"

#include <cstdint>

namespace nd {

RngStreams::RngStreams() noexcept {
  reseed(0);
}

RngStreams::RngStreams(std::uint64_t root_seed) noexcept {
  reseed(root_seed);
}

void RngStreams::reseed(std::uint64_t root_seed) noexcept {
  root_seed_ = root_seed;
  for (std::size_t i = 0; i < kRngStreamCount; ++i) {
    streams_[i] = make_stream(root_seed, static_cast<RngStreamId>(i));
  }
}

Rng RngStreams::make_stream(std::uint64_t root_seed, RngStreamId id) noexcept {
  // Фаза = база + номер потока. split_rng() размывает пару (root, phase)
  // через splitmix64, поэтому соседние потоки не коррелируют, а одинаковый
  // корень воспроизводим на любой платформе.
  const std::uint64_t phase = kRngStreamPhaseBase + static_cast<std::uint64_t>(id);
  return split_rng(root_seed, phase);
}

RngStreams::Snapshot RngStreams::snapshot() const noexcept {
  Snapshot snapshot{};
  snapshot.root_seed = root_seed_;
  for (std::size_t i = 0; i < kRngStreamCount; ++i) {
    snapshot.states[i] = streams_[i].state;
  }
  return snapshot;
}

void RngStreams::restore(const Snapshot& snapshot) noexcept {
  root_seed_ = snapshot.root_seed;
  for (std::size_t i = 0; i < kRngStreamCount; ++i) {
    streams_[i].state = snapshot.states[i];
  }
}

void RngStreams::write(Archive& out) const {
  if (!out.writing) {
    out.failed = true;
    return;
  }

  // Каждый модульный payload начинается с endian-тега (contracts/core.hpp).
  std::uint32_t tag = kArchiveEndianTag;
  std::uint32_t version = kRngStreamsFormatVersion;
  out.field(tag);
  out.field(version);

  std::uint64_t root = root_seed_;
  out.field(root);
  for (const Rng& rng : streams_) {
    std::uint64_t state = rng.state;
    out.field(state);
  }
}

bool RngStreams::read(Archive& in) {
  if (in.writing) {
    in.failed = true;
    return false;
  }

  constexpr std::size_t kPayloadBytes =
      sizeof(std::uint32_t) * 2u + sizeof(std::uint64_t) * (1u + kRngStreamCount);
  if (!in.bounds(kPayloadBytes)) {
    return false;
  }

  std::uint32_t tag = 0;
  std::uint32_t version = 0;
  in.field(tag);
  in.field(version);
  if (!in.ok() || tag != kArchiveEndianTag || version != kRngStreamsFormatVersion) {
    // Чужой/битый блок не должен применяться частично: read() не трогает
    // состояние до полного успеха.
    in.failed = true;
    return false;
  }

  Snapshot snapshot{};
  in.field(snapshot.root_seed);
  for (std::size_t i = 0; i < kRngStreamCount; ++i) {
    in.field(snapshot.states[i]);
  }
  if (!in.ok()) {
    return false;
  }

  restore(snapshot);
  return true;
}

} // namespace nd
