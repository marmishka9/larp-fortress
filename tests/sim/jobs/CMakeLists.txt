# tests/sim/jobs — тесты задачи M4-JOBS-01 (зона tests/sim/jobs/**).
#
# Цель sim_jobs_tests собирается отдельно и регистрируется в CTest как
# `sim_jobs`, чтобы `ctest -R sim_jobs` запускал именно эту зону.
# Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии,
# иначе встроенный mini-раннер (tests/integration/mini_test.hpp).

add_executable(sim_jobs_tests test_job_board.cpp)

# src/sim/jobs — приватный заголовок зоны (jobs_detail-обёртки); он не входит в
# include/contracts/**, поэтому путь добавляется явно.
target_include_directories(
    sim_jobs_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/sim/jobs")

target_link_libraries(sim_jobs_tests PRIVATE sim_jobs)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(sim_jobs_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(sim_jobs_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(sim_jobs_tests PRIVATE test_main.cpp)
    target_include_directories(sim_jobs_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(sim_jobs_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(sim_jobs_tests)

set_target_properties(
    sim_jobs_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME sim_jobs COMMAND sim_jobs_tests)
set_tests_properties(sim_jobs PROPERTIES TIMEOUT 120 LABELS "unit;sim")
