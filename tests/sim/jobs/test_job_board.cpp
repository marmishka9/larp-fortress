// tests/sim/jobs/test_job_board.cpp — тесты задачи M4-JOBS-01 (зона tests/sim/jobs/**).
//
// Покрытие:
//   * create -> claim -> complete: значения по умолчанию, assignee, удаление;
//   * двойной claim == false, claim с kNoEntity отклоняется;
//   * release возвращает работу в открытый пул, complete/cancel её удаляют;
//   * query по kind (Count = любые), filter (0 = любые), региону (Chebyshev,
//     radius 0 = вся карта), открытые работы и сортировка по (priority, id);
//   * пустой результат, и out очищается перед заполнением;
//   * get отсутствующей работы == nullptr, get(0) == nullptr;
//   * 10k работ: create/claim/release/complete, id монотонны и не
//     переиспользуются; память освобождается RAII (ASan-friendly);
//   * move-семантика переносит владение и оставляет источник пустым.
//
// Приоритет и filter контрактный create() не принимает, поэтому тесты зоны
// используют jobs_detail::set_priority/set_filter из src/sim/jobs/job_board.hpp
// (см. contract_request в отчёте M4-JOBS-01).

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "job_board.hpp"

#if defined(NEON_TESTS_USE_CATCH2)
#include <catch2/catch_test_macros.hpp>
#else
#include "mini_test.hpp"
#endif

namespace {

nd::EntityId worker(std::uint32_t id) {
  return static_cast<nd::EntityId>(id);
}

nd::Vec3i tile(int x, int y = 0, int z = 0) {
  return nd::Vec3i{static_cast<std::int16_t>(x), static_cast<std::int16_t>(y),
                   static_cast<std::int16_t>(z)};
}

} // namespace

TEST_CASE("sim_jobs: create/claim/complete lifecycle", "[sim_jobs]") {
  nd::JobBoard board;

  const nd::JobId id = board.create(nd::JobKind::Dig, tile(3, 4, 0));
  REQUIRE(id != 0);

  const nd::Job* job = board.get(id);
  REQUIRE(job != nullptr);
  REQUIRE(job->id == id);
  REQUIRE(job->kind == nd::JobKind::Dig);
  REQUIRE(job->target.x == 3);
  REQUIRE(job->target.y == 4);
  REQUIRE(job->target.z == 0);
  REQUIRE(job->assignee == nd::kNoEntity);
  REQUIRE(job->priority == 3);
  REQUIRE(job->filter == 0);
  REQUIRE(job->work_total == 0);
  REQUIRE(job->work_done == 0);

  // Нельзя взять работу «никем» и нельзя взять занятую второй раз.
  REQUIRE_FALSE(board.claim(id, nd::kNoEntity));
  REQUIRE(board.claim(id, worker(7)));
  REQUIRE_FALSE(board.claim(id, worker(8)));
  REQUIRE(board.get(id)->assignee == worker(7));

  board.complete(id);
  REQUIRE(board.get(id) == nullptr);

  // complete идемпотентен для уже удалённой работы.
  board.complete(id);
  REQUIRE(board.get(id) == nullptr);
}

TEST_CASE("sim_jobs: release returns a claimed job to the open pool", "[sim_jobs]") {
  nd::JobBoard board;
  const nd::JobId id = board.create(nd::JobKind::Haul, tile(1));

  REQUIRE(board.claim(id, worker(1)));
  board.release(id);

  REQUIRE(board.get(id) != nullptr);
  REQUIRE(board.get(id)->assignee == nd::kNoEntity);

  std::vector<nd::JobId> out;
  board.query(nd::JobKind::Haul, 0, nd::JobRegion{}, out);
  REQUIRE(out.size() == 1);
  REQUIRE(out[0] == id);

  // Освобождённую работу может взять другой житель.
  REQUIRE(board.claim(id, worker(2)));
  REQUIRE(board.get(id)->assignee == worker(2));

  // release открытой или отсутствующей работы — no-op, без падений.
  board.release(id);
  board.release(id);
  board.release(999999);
  REQUIRE(board.get(id)->assignee == nd::kNoEntity);
}

TEST_CASE("sim_jobs: cancel discards open and claimed jobs", "[sim_jobs]") {
  nd::JobBoard board;
  const nd::JobId open_id = board.create(nd::JobKind::Build, tile(0));
  const nd::JobId claimed_id = board.create(nd::JobKind::Build, tile(1));

  REQUIRE(board.claim(claimed_id, worker(3)));
  board.cancel(open_id);
  board.cancel(claimed_id);

  REQUIRE(board.get(open_id) == nullptr);
  REQUIRE(board.get(claimed_id) == nullptr);

  std::vector<nd::JobId> out;
  board.query(nd::JobKind::Count, 0, nd::JobRegion{}, out);
  REQUIRE(out.empty());

  board.cancel(999999); // отсутствующая работа — no-op
}

TEST_CASE("sim_jobs: query filters by kind and skips claimed jobs", "[sim_jobs]") {
  nd::JobBoard board;
  const nd::JobId dig = board.create(nd::JobKind::Dig, tile(0));
  const nd::JobId chop = board.create(nd::JobKind::Chop, tile(1));
  const nd::JobId build = board.create(nd::JobKind::Build, tile(2));

  std::vector<nd::JobId> out;
  board.query(nd::JobKind::Chop, 0, nd::JobRegion{}, out);
  REQUIRE(out.size() == 1);
  REQUIRE(out[0] == chop);

  board.query(nd::JobKind::Count, 0, nd::JobRegion{}, out);
  REQUIRE(out.size() == 3);
  REQUIRE(out[0] == dig);
  REQUIRE(out[1] == chop);
  REQUIRE(out[2] == build);

  board.query(nd::JobKind::Cook, 0, nd::JobRegion{}, out);
  REQUIRE(out.empty());

  // Занятая работа не попадает в выдачу, пока её не освободят.
  REQUIRE(board.claim(dig, worker(4)));
  board.query(nd::JobKind::Count, 0, nd::JobRegion{}, out);
  REQUIRE(out.size() == 2);
  REQUIRE(out[0] == chop);
  REQUIRE(out[1] == build);
  board.release(dig);
  board.query(nd::JobKind::Count, 0, nd::JobRegion{}, out);
  REQUIRE(out.size() == 3);
}

TEST_CASE("sim_jobs: query filters by uint16 mask", "[sim_jobs]") {
  nd::JobBoard board;
  const nd::JobId none = board.create(nd::JobKind::Dig, tile(0));
  const nd::JobId bit1 = board.create(nd::JobKind::Dig, tile(1));
  const nd::JobId bit2 = board.create(nd::JobKind::Dig, tile(2));
  const nd::JobId both = board.create(nd::JobKind::Dig, tile(3));

  REQUIRE(nd::jobs_detail::set_filter(board, bit1, 0x1));
  REQUIRE(nd::jobs_detail::set_filter(board, bit2, 0x2));
  REQUIRE(nd::jobs_detail::set_filter(board, both, 0x1 | 0x2));
  REQUIRE_FALSE(nd::jobs_detail::set_filter(board, 999999, 0x1));

  std::vector<nd::JobId> out;
  board.query(nd::JobKind::Count, 0, nd::JobRegion{}, out); // filter 0 = любые
  REQUIRE(out.size() == 4);

  board.query(nd::JobKind::Count, 0x1, nd::JobRegion{}, out);
  REQUIRE(out.size() == 2);
  REQUIRE(out[0] == bit1);
  REQUIRE(out[1] == both);

  board.query(nd::JobKind::Count, 0x2, nd::JobRegion{}, out);
  REQUIRE(out.size() == 2);
  REQUIRE(out[0] == bit2);
  REQUIRE(out[1] == both);

  // Маска работы 0 (none) не совпадает с ненулевым фильтром.
  board.query(nd::JobKind::Count, 0x4, nd::JobRegion{}, out);
  REQUIRE(out.empty());
  REQUIRE(none != 0);
}

TEST_CASE("sim_jobs: query filters by Chebyshev region", "[sim_jobs]") {
  nd::JobBoard board;
  const nd::JobId origin = board.create(nd::JobKind::Dig, tile(0, 0, 0));
  const nd::JobId near = board.create(nd::JobKind::Dig, tile(5, -5, 1));
  const nd::JobId far = board.create(nd::JobKind::Dig, tile(20, 0, 0));
  const nd::JobId high = board.create(nd::JobKind::Dig, tile(0, 0, 10));

  std::vector<nd::JobId> out;

  // radius 0 == вся карта.
  nd::JobRegion unbounded;
  board.query(nd::JobKind::Count, 0, unbounded, out);
  REQUIRE(out.size() == 4);

  // Граница включительно: Chebyshev == radius ещё попадает.
  nd::JobRegion square{tile(0, 0, 0), 5};
  board.query(nd::JobKind::Count, 0, square, out);
  REQUIRE(out.size() == 2);
  REQUIRE(out[0] == origin);
  REQUIRE(out[1] == near);

  nd::JobRegion tight{tile(0, 0, 0), 4};
  board.query(nd::JobKind::Count, 0, tight, out);
  REQUIRE(out.size() == 1);
  REQUIRE(out[0] == origin);

  nd::JobRegion around_far{tile(20, 0, 0), 2};
  board.query(nd::JobKind::Count, 0, around_far, out);
  REQUIRE(out.size() == 1);
  REQUIRE(out[0] == far);

  // Ось z учитывается так же, как x и y.
  nd::JobRegion tall{tile(0, 0, 0), 10};
  board.query(nd::JobKind::Count, 0, tall, out);
  REQUIRE(out.size() == 3); // origin, near, high; far вне радиуса
  REQUIRE(out[0] == origin);
  REQUIRE(out[1] == near);
  REQUIRE(out[2] == high);

  nd::JobRegion far_region{tile(100, 100, 100), 1};
  board.query(nd::JobKind::Count, 0, far_region, out);
  REQUIRE(out.empty());
}

TEST_CASE("sim_jobs: query sorts by (priority, id) and clamps priority", "[sim_jobs]") {
  nd::JobBoard board;
  const nd::JobId low = board.create(nd::JobKind::Dig, tile(0));    // id N
  const nd::JobId high_a = board.create(nd::JobKind::Dig, tile(1)); // id N+1
  const nd::JobId mid = board.create(nd::JobKind::Dig, tile(2));    // id N+2
  const nd::JobId high_b = board.create(nd::JobKind::Dig, tile(3)); // id N+3

  REQUIRE(nd::jobs_detail::set_priority(board, low, 5));
  REQUIRE(nd::jobs_detail::set_priority(board, high_a, 1));
  REQUIRE(nd::jobs_detail::set_priority(board, mid, 3));
  REQUIRE(nd::jobs_detail::set_priority(board, high_b, 1));
  REQUIRE_FALSE(nd::jobs_detail::set_priority(board, 999999, 1));

  // Приоритет зажимается в 1..5.
  REQUIRE(nd::jobs_detail::set_priority(board, mid, 0));
  REQUIRE(board.get(mid)->priority == 1);
  REQUIRE(nd::jobs_detail::set_priority(board, mid, 250));
  REQUIRE(board.get(mid)->priority == 5);
  REQUIRE(nd::jobs_detail::set_priority(board, mid, 3));
  REQUIRE(board.get(mid)->priority == 3);

  std::vector<nd::JobId> out;
  board.query(nd::JobKind::Count, 0, nd::JobRegion{}, out);
  REQUIRE(out.size() == 4);
  // Приоритет 1: high_a (меньший id) раньше high_b; затем mid (3), затем low (5).
  REQUIRE(out[0] == high_a);
  REQUIRE(out[1] == high_b);
  REQUIRE(out[2] == mid);
  REQUIRE(out[3] == low);
}

TEST_CASE("sim_jobs: empty results clear the output vector", "[sim_jobs]") {
  // Свежая доска ещё не выделила Impl — query обязан вернуть пусто, а не упасть.
  nd::JobBoard board;
  std::vector<nd::JobId> out{777, 888};
  board.query(nd::JobKind::Count, 0, nd::JobRegion{}, out);
  REQUIRE(out.empty());

  const nd::JobId id = board.create(nd::JobKind::Smooth, tile(0));
  REQUIRE(board.claim(id, worker(1)));

  out.assign(2, 42);
  board.query(nd::JobKind::Count, 0, nd::JobRegion{}, out);
  REQUIRE(out.empty());

  board.query(nd::JobKind::Dig, 0, nd::JobRegion{}, out);
  REQUIRE(out.empty());
}

TEST_CASE("sim_jobs: get returns nullptr for missing ids", "[sim_jobs]") {
  nd::JobBoard board;
  REQUIRE(board.get(0) == nullptr);
  REQUIRE(board.get(1) == nullptr);

  const nd::JobId id = board.create(nd::JobKind::Repair, tile(0));
  REQUIRE(board.get(id) != nullptr);
  REQUIRE(board.get(id + 1u) == nullptr);

  board.complete(id);
  REQUIRE(board.get(id) == nullptr);
}

TEST_CASE("sim_jobs: 10k jobs keep ids stable and release everything", "[sim_jobs]") {
  constexpr std::uint32_t kCount = 10000;
  nd::JobBoard board;

  std::vector<nd::JobId> ids;
  ids.reserve(kCount);
  for (std::uint32_t i = 0; i < kCount; ++i) {
    ids.push_back(board.create(nd::JobKind::Dig, tile(static_cast<int>(i % 100))));
  }

  // id строго монотонны: дублей и переиспользования нет.
  for (std::size_t i = 1; i < ids.size(); ++i) {
    REQUIRE(ids[i] > ids[i - 1]);
  }

  for (std::uint32_t i = 0; i < kCount; ++i) {
    REQUIRE(nd::jobs_detail::set_priority(board, ids[i], static_cast<std::uint8_t>(1 + i % 5)));
  }

  for (std::uint32_t i = 0; i < kCount; ++i) {
    REQUIRE(board.claim(ids[i], worker(i + 1)));
  }
  REQUIRE_FALSE(board.claim(ids[0], worker(1)));

  // Каждую 7-ю освобождаем, каждую 3-ю завершаем.
  for (std::uint32_t i = 0; i < kCount; ++i) {
    if (i % 7 == 0) {
      board.release(ids[i]);
    }
  }
  std::uint32_t open_expected = 0;
  for (std::uint32_t i = 0; i < kCount; ++i) {
    if (i % 3 == 0) {
      board.complete(ids[i]);
    } else if (i % 7 == 0) {
      ++open_expected;
    }
  }

  std::uint32_t present = 0;
  for (std::uint32_t i = 0; i < kCount; ++i) {
    const nd::Job* job = board.get(ids[i]);
    if (i % 3 == 0) {
      REQUIRE(job == nullptr);
    } else {
      REQUIRE(job != nullptr);
      ++present;
    }
  }
  REQUIRE(present == kCount - (kCount + 2) / 3);

  std::vector<nd::JobId> out;
  board.query(nd::JobKind::Count, 0, nd::JobRegion{}, out);
  REQUIRE(out.size() == open_expected);
  for (std::size_t j = 0; j < out.size(); ++j) {
    const nd::Job* job = board.get(out[j]);
    REQUIRE(job != nullptr);
    REQUIRE(job->assignee == nd::kNoEntity);
  }
  // Сортировка по (priority, id) на большой выборке.
  for (std::size_t j = 1; j < out.size(); ++j) {
    const nd::Job* prev = board.get(out[j - 1]);
    const nd::Job* cur = board.get(out[j]);
    REQUIRE(prev != nullptr);
    REQUIRE(cur != nullptr);
    const bool ordered =
        prev->priority < cur->priority || (prev->priority == cur->priority && prev->id < cur->id);
    REQUIRE(ordered);
  }

  for (std::uint32_t i = 0; i < kCount; ++i) {
    board.complete(ids[i]); // идемпотентно для уже удалённых
  }
  for (std::uint32_t i = 0; i < kCount; ++i) {
    REQUIRE(board.get(ids[i]) == nullptr);
  }
  board.query(nd::JobKind::Count, 0, nd::JobRegion{}, out);
  REQUIRE(out.empty());

  // После массового удаления новые id продолжают монотонный ряд.
  const nd::JobId last_old = ids.back();
  for (std::uint32_t i = 0; i < 100; ++i) {
    const nd::JobId fresh = board.create(nd::JobKind::Haul, tile(static_cast<int>(i)));
    REQUIRE(fresh > last_old);
  }
  board.query(nd::JobKind::Haul, 0, nd::JobRegion{}, out);
  REQUIRE(out.size() == 100);
}

TEST_CASE("sim_jobs: move transfers ownership and leaves the source empty", "[sim_jobs]") {
  nd::JobBoard source;
  const nd::JobId id = source.create(nd::JobKind::Chop, tile(2));

  nd::JobBoard moved(std::move(source));
  REQUIRE(source.get(id) == nullptr);
  REQUIRE(moved.get(id) != nullptr);
  REQUIRE(moved.get(id)->kind == nd::JobKind::Chop);

  nd::JobBoard assigned;
  assigned = std::move(moved);
  REQUIRE(moved.get(id) == nullptr);
  REQUIRE(assigned.get(id) != nullptr);

  // Перемещённый-из объект снова пригоден: создаём новую работу.
  const nd::JobId next = source.create(nd::JobKind::Study, tile(0));
  REQUIRE(next != 0);
  REQUIRE(source.get(next) != nullptr);
}

// --- M30-JOBS-02: захват, освобождение, истечение, выдача -----------------

TEST_CASE("sim_jobs: claim helper is exclusive and claimant tracks the owner", "[sim_jobs]") {
  nd::JobBoard board;
  const nd::JobId id = board.create(nd::JobKind::Dig, tile(0));

  REQUIRE(nd::jobs_detail::claimant(board, id) == nd::kNoEntity);
  REQUIRE_FALSE(nd::jobs_detail::claim(board, id, nd::kNoEntity));
  REQUIRE(nd::jobs_detail::claim(board, id, worker(1)));
  REQUIRE(nd::jobs_detail::claimant(board, id) == worker(1));

  // Занятую работу не отдаёт ни другому жителю, ни повторно тому же.
  REQUIRE_FALSE(nd::jobs_detail::claim(board, id, worker(2)));
  REQUIRE_FALSE(nd::jobs_detail::claim(board, id, worker(1)));
  REQUIRE(nd::jobs_detail::claimant(board, id) == worker(1));

  // Занятая работа не попадает в открытый пул.
  std::vector<nd::JobId> out;
  board.query(nd::JobKind::Count, 0, nd::JobRegion{}, out);
  REQUIRE(out.empty());

  REQUIRE(nd::jobs_detail::release(board, id));
  REQUIRE(nd::jobs_detail::claimant(board, id) == nd::kNoEntity);
  REQUIRE_FALSE(nd::jobs_detail::release(board, id)); // уже свободна

  // После release работу может взять другой житель.
  REQUIRE(nd::jobs_detail::claim(board, id, worker(2)));
  REQUIRE(board.get(id)->assignee == worker(2));

  const nd::JobId missing = 999999;
  REQUIRE_FALSE(nd::jobs_detail::claim(board, missing, worker(3)));
  REQUIRE(nd::jobs_detail::claimant(board, missing) == nd::kNoEntity);
  REQUIRE_FALSE(nd::jobs_detail::release(board, missing));
}

TEST_CASE("sim_jobs: tick_claims expires stale claims without removing the job", "[sim_jobs]") {
  nd::JobBoard board;
  const nd::JobId a = board.create(nd::JobKind::Dig, tile(0));
  const nd::JobId b = board.create(nd::JobKind::Chop, tile(1));
  const nd::JobId open = board.create(nd::JobKind::Haul, tile(2));

  nd::jobs_detail::tick_claims(board, 10, 100); // now = 10
  REQUIRE(nd::jobs_detail::claim(board, a, worker(1)));
  REQUIRE(nd::jobs_detail::claim(board, b, worker(2)));

  nd::jobs_detail::tick_claims(board, 50, 100); // прожили 40 < 100
  REQUIRE(nd::jobs_detail::claimant(board, a) == worker(1));
  REQUIRE(nd::jobs_detail::claimant(board, b) == worker(2));

  nd::jobs_detail::tick_claims(board, 109, 100); // прожили 99 < 100
  REQUIRE(nd::jobs_detail::claimant(board, a) == worker(1));

  nd::jobs_detail::tick_claims(board, 110, 100); // ровно 100 -> истечение
  REQUIRE(nd::jobs_detail::claimant(board, a) == nd::kNoEntity);
  REQUIRE(nd::jobs_detail::claimant(board, b) == nd::kNoEntity);
  // Работа не удалена: она снова открыта и её можно взять.
  REQUIRE(board.get(a) != nullptr);
  REQUIRE(board.get(b) != nullptr);
  REQUIRE(board.get(open)->assignee == nd::kNoEntity);
  REQUIRE(nd::jobs_detail::claim(board, a, worker(3)));
  REQUIRE(nd::jobs_detail::claimant(board, a) == worker(3));

  // release сбрасывает claim tick, а повторный захват отсчитывает срок заново.
  REQUIRE(nd::jobs_detail::release(board, a));
  nd::jobs_detail::tick_claims(board, 200, 100); // now = 200
  REQUIRE(nd::jobs_detail::claim(board, a, worker(4)));
  REQUIRE(nd::jobs_detail::release(board, a));
  REQUIRE(nd::jobs_detail::claim(board, a, worker(5))); // claim tick = 200
  nd::jobs_detail::tick_claims(board, 299, 100);        // 99 < 100
  REQUIRE(nd::jobs_detail::claimant(board, a) == worker(5));
  nd::jobs_detail::tick_claims(board, 300, 100); // 100 -> истечение
  REQUIRE(nd::jobs_detail::claimant(board, a) == nd::kNoEntity);

  // timeout == 0 освобождает захват немедленно.
  REQUIRE(nd::jobs_detail::claim(board, a, worker(6)));
  nd::jobs_detail::tick_claims(board, 300, 0);
  REQUIRE(nd::jobs_detail::claimant(board, a) == nd::kNoEntity);
}

TEST_CASE("sim_jobs: next_for picks the best open job by priority and filter", "[sim_jobs]") {
  nd::JobBoard board;
  const nd::JobId low = board.create(nd::JobKind::Dig, tile(0));
  const nd::JobId high_a = board.create(nd::JobKind::Dig, tile(1));
  const nd::JobId high_b = board.create(nd::JobKind::Chop, tile(2));
  const nd::JobId mid = board.create(nd::JobKind::Build, tile(3));

  REQUIRE(nd::jobs_detail::set_priority(board, low, 5));
  REQUIRE(nd::jobs_detail::set_priority(board, high_a, 1));
  REQUIRE(nd::jobs_detail::set_priority(board, high_b, 1));
  REQUIRE(nd::jobs_detail::set_priority(board, mid, 2));
  REQUIRE(nd::jobs_detail::set_filter(board, high_a, 0x1));
  REQUIRE(nd::jobs_detail::set_filter(board, high_b, 0x2));
  REQUIRE(nd::jobs_detail::set_filter(board, mid, 0x1 | 0x2));

  // Без маски: приоритет 1, при равенстве — меньший id.
  REQUIRE(nd::jobs_detail::next_for(board, worker(1), 0) == high_a);
  REQUIRE(nd::jobs_detail::next_for(board, worker(1), 0x1) == high_a);
  REQUIRE(nd::jobs_detail::next_for(board, worker(1), 0x2) == high_b);
  REQUIRE(nd::jobs_detail::next_for(board, worker(1), 0x4) == 0);

  // Занятые работы пропускаются.
  REQUIRE(nd::jobs_detail::claim(board, high_a, worker(1)));
  REQUIRE(nd::jobs_detail::next_for(board, worker(2), 0) == high_b);
  REQUIRE(nd::jobs_detail::claim(board, high_b, worker(2)));
  REQUIRE(nd::jobs_detail::next_for(board, worker(3), 0) == mid);
  REQUIRE(nd::jobs_detail::claim(board, mid, worker(3)));
  REQUIRE(nd::jobs_detail::next_for(board, worker(4), 0) == low);
  REQUIRE(nd::jobs_detail::claim(board, low, worker(4)));
  REQUIRE(nd::jobs_detail::next_for(board, worker(5), 0) == 0);

  nd::JobBoard empty;
  REQUIRE(nd::jobs_detail::next_for(empty, worker(1), 0) == 0);
}

TEST_CASE("sim_jobs: 10k claims stay within the debug budget", "[sim_jobs]") {
  constexpr std::uint32_t kCount = 10000;
  nd::JobBoard board;

  std::vector<nd::JobId> ids;
  ids.reserve(kCount);
  for (std::uint32_t i = 0; i < kCount; ++i) {
    ids.push_back(board.create(nd::JobKind::Dig, tile(static_cast<int>(i % 100))));
  }

  const auto start = std::chrono::steady_clock::now();
  std::uint32_t claimed = 0;
  for (std::uint32_t i = 0; i < kCount; ++i) {
    if (nd::jobs_detail::claim(board, ids[i], worker(i + 1))) {
      ++claimed;
    }
  }
  const auto elapsed = std::chrono::steady_clock::now() - start;

  REQUIRE(claimed == kCount);
  REQUIRE(nd::jobs_detail::claimant(board, ids[0]) == worker(1));
  REQUIRE_FALSE(nd::jobs_detail::claim(board, ids[0], worker(2)));
  const double elapsed_ms = std::chrono::duration<double, std::milli>(elapsed).count();
  REQUIRE(elapsed_ms < 2.0);

  for (std::uint32_t i = 0; i < kCount; ++i) {
    REQUIRE(nd::jobs_detail::release(board, ids[i]));
  }
  for (std::uint32_t i = 0; i < kCount; ++i) {
    REQUIRE(nd::jobs_detail::claimant(board, ids[i]) == nd::kNoEntity);
  }
}
