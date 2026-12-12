# tests/integration/core — интеграционные и стресс-тесты ядра (M1-TESTS-01).
#
# Зона: tests/integration/core/** (tester, AGENTS.md §2). Файл подключается
# автоматически из tests/CMakeLists.txt (GLOB `tests/*/*/CMakeLists.txt`),
# корневой CMake и общий тестовый каркас не трогаются (AGENTS.md §2).
#
# Цель `tests_core_integration` покрывает совместную работу всех подмодулей
# ядра: ECS, Clock, Rng, EventBus, TaskPool, Profiler. Каждый тест зоны
# проверяет инварианты на стыке модулей, а не внутренности одного из них
# (внутренности живут в tests/core/<module>/ у владельцев зон).
#
# Собирать: cmake --build build/tasks/M1-TESTS-01 --target tests_core_integration
# Тест:     ctest --test-dir build/tasks/M1-TESTS-01 -R core_integration
#
# Бюджеты приходят из конфигурации (AGENTS.md §7 и правило «бенчмарк не должен
# зависеть от машины в абсолютных числах»): значения ниже — гейт из
# tasks/M1_core.yaml, CI может переопределить их через -D.

set(NEON_CORE_TICK_BUDGET_MS
    "2.0"
    CACHE STRING "Бюджет одного тика с 1000 dummy-сущностями, мс (гейт M1)")
set(NEON_CORE_EMPTY_TICK_BUDGET_MS
    "1.0"
    CACHE STRING "Бюджет пустого тика, мс (гейт M1)")

add_executable(tests_core_integration test_core_integration.cpp)

# src/core/<sub> — заголовки своей зоны: интеграционный тест вправе подключать
# их все, потому что он проверяет именно совместную работу подмодулей.
target_include_directories(
    tests_core_integration
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/core/ecs"
            "${PROJECT_SOURCE_DIR}/src/core/tasks"
            "${PROJECT_SOURCE_DIR}/src/core/time"
            "${PROJECT_SOURCE_DIR}/src/core/rng"
            "${PROJECT_SOURCE_DIR}/src/core/prof"
            "${PROJECT_SOURCE_DIR}/tests/integration")

target_link_libraries(
    tests_core_integration
    PRIVATE core
            core_ecs
            core_tasks
            core_time
            core_rng
            core_events
            core_prof)

target_compile_definitions(
    tests_core_integration
    PRIVATE NEON_CORE_TICK_BUDGET_MS=${NEON_CORE_TICK_BUDGET_MS}
            NEON_CORE_EMPTY_TICK_BUDGET_MS=${NEON_CORE_EMPTY_TICK_BUDGET_MS})

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(tests_core_integration PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(tests_core_integration PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(tests_core_integration PRIVATE "${PROJECT_SOURCE_DIR}/tests/test_main.cpp")
    target_compile_definitions(tests_core_integration PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(tests_core_integration)

set_target_properties(
    tests_core_integration
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests/integration")

add_test(NAME core_integration COMMAND tests_core_integration)
set_tests_properties(core_integration PROPERTIES TIMEOUT 300 LABELS "integration;core;stress")
