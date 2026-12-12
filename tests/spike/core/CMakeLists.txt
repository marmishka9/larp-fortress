# tests/spike/core — unit-тесты тонкого среза (SPK-CORE-01).
#
# Зона: tests/spike/core/** (AGENTS.md §2). Подключается автоматически из
# tests/CMakeLists.txt (GLOB tests/*/*/CMakeLists.txt), общий каркас не
# трогается. Выбор Catch2 / mini-раннер наследуется переменной
# NEON_TESTS_USE_CATCH2 из tests/CMakeLists.txt.
#
# Собирать: cmake --build build/tasks/SPK-CORE-01 --target spike_core_tests
# Тест:     ctest --test-dir build/tasks/SPK-CORE-01 -R spike_core

add_executable(spike_core_tests test_spike_core.cpp)

target_include_directories(
    spike_core_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/src/spike"
            "${PROJECT_SOURCE_DIR}/tests/integration")

target_link_libraries(spike_core_tests PRIVATE spike_core)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(spike_core_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(spike_core_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(spike_core_tests PRIVATE test_main.cpp)
    target_compile_definitions(spike_core_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(spike_core_tests)

set_target_properties(
    spike_core_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME spike_core COMMAND spike_core_tests)
set_tests_properties(spike_core PROPERTIES TIMEOUT 120 LABELS "unit;spike")
