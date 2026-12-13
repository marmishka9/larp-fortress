// tests/sim/memorial/test_memorial_perf.cpp — перф-бюджет M5-MEMORIAL-01
// (зона tests/sim/memorial/**).
//
// 1000 могил и 1000 скорбящих должны укладываться в 1 мс Debug (acceptance
// задачи). Замер включает 1000 add_grave и один compute_grief по 1000
// mourner'ам; подготовка входных данных — вне замера.

#include <chrono>
#include <cstdint>
#include <vector>

#include "memorial.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

nd::EntityId entity(std::uint32_t raw) {
  return static_cast<nd::EntityId>(raw);
}

} // namespace

TEST_CASE("sim_memorial: 1000 graves and mourners under 1 ms", "[sim_memorial][perf]") {
  constexpr std::uint32_t kCount = 1000;

  std::vector<nd::Grave> graves(kCount);
  for (std::uint32_t i = 0; i < kCount; ++i) {
    graves[i].deceased = entity(i + 1);
    graves[i].name = "Mourner";
    graves[i].year = i;
    graves[i].cause = static_cast<nd::GraveCause>(i % 6u);
    graves[i].site = i;
  }

  std::vector<nd::Mourner> mourners(kCount);
  for (std::uint32_t i = 0; i < kCount; ++i) {
    mourners[i].who = entity(kCount + i + 1);
    mourners[i].bond = static_cast<nd::GriefBond>(i % 3u);
  }

  nd::MemorialSystem memorial(kCount);
  std::vector<nd::GriefDelta> grief;

  const auto start = std::chrono::steady_clock::now();
  for (std::uint32_t i = 0; i < kCount; ++i) {
    memorial.add_grave(graves[i]);
  }
  memorial.compute_grief(nd::kNoEntity, mourners.data(), mourners.size(), grief);
  const auto elapsed =
      std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();

  REQUIRE(memorial.size() == kCount);
  REQUIRE(grief.size() == kCount);
  REQUIRE(elapsed < 1.0);
}
