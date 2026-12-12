# tests/spike/e2e — e2e-проверка спайка (SPK-E2E-01).
#
# Зона: tests/spike/e2e/** (AGENTS.md §2, tester). Подключается автоматически
# из tests/CMakeLists.txt (GLOB tests/*/*/CMakeLists.txt), общий каркас не
# трогается; выбор Catch2 / mini-раннер наследуется из NEON_TESTS_USE_CATCH2.
#
# Тест — чёрный ящик: запускает CLI `spike` и проверяет кадр, копание, тики,
# save/load и коды возврата. Путь к бинарнику приходит аргументом
# ($<TARGET_FILE:spike>), поэтому тот же тест работает и в ASan-сборке:
#   cmake --preset asan && ctest --test-dir build/asan -R spike_e2e
#
# main.cpp свой в обоих режимах (см. его шапку): путь к spike — argv[1],
# а не compile-define, иначе Catch2 увидел бы путь как test spec.
#
# Собирать: cmake --build build/tasks/SPK-E2E-01 --target spike spike_e2e
# Тест:     ctest --test-dir build/tasks/SPK-E2E-01 -R spike_e2e --output-on-failure

add_executable(spike_e2e test_spike_e2e.cpp main.cpp)

target_include_directories(
    spike_e2e
    PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${PROJECT_SOURCE_DIR}/tests/integration")

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(spike_e2e PRIVATE Catch2::Catch2)
    target_compile_definitions(spike_e2e PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_compile_definitions(spike_e2e PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(spike_e2e)

set_target_properties(
    spike_e2e
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin" FOLDER "tests")

# Тест регистрируется только если цель spike существует (зона SPK-CORE-01
# собирается в том же дереве; без неё e2e проверять нечего).
if(TARGET spike)
    add_dependencies(spike_e2e spike)
    add_test(NAME spike_e2e COMMAND spike_e2e "$<TARGET_FILE:spike>")
    set_tests_properties(spike_e2e PROPERTIES TIMEOUT 120 LABELS "e2e;spike")
else()
    message(STATUS "spike_e2e: цели spike нет — e2e-тест не зарегистрирован")
endif()
