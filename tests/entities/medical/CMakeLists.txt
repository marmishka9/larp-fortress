# tests/entities/medical — тесты задач M7-MED-01 (медицина) и M30-MED-02
# (очередь лечения).
#
# Зона: tests/entities/medical/** (AGENTS.md §2). Подключается автоматически из
# tests/CMakeLists.txt (GLOB tests/*/*/CMakeLists.txt), общий каркас не
# трогается. Фреймворк выбирается так же, как в tests/CMakeLists.txt:
# системный/скачанный Catch2, иначе встроенный mini-раннер.
#
# Собирать: cmake --build build/tasks/M7-MED-01 --target entities_medical_tests
# Тест:     ctest --test-dir build/tasks/M7-MED-01 -R medical
#
# CTest regex `medical` должен находить оба теста: `medical` (юнит-кейсы) и
# `medical_perf` (бюджет 1000 тел × 8 ран). Перф-бинарник — отдельная цель,
# которую тянет сборка entities_medical_tests (add_dependencies), иначе после
# указанной в задаче команды сборки ctest не нашёл бы его.

# Parity-тест medical::scar_risk ↔ body::leaves_scar/scar_severity
# (M46-MED-01 review, M47-MED-FOLLOWUP) вызывает body-зону напрямую из теста,
# поэтому бинарник линкует цель entities_body, а не компилирует чужой
# body_factory.cpp сам (прецедент — tests/combat/melee/CMakeLists.txt).
# Иначе новая зависимость body_factory.cpp от соседнего TU body-зоны ломает
# медицинский тест undefined symbol. Модуль entities_medical по-прежнему body
# не включает; это только тестовая зависимость, include-путь src/entities/body
# нужен ради приватного заголовка body_factory.hpp.
add_executable(entities_medical_tests test_medical.cpp test_treatment_queue.cpp)

target_include_directories(
    entities_medical_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/entities/medical"
            "${PROJECT_SOURCE_DIR}/src/entities/body"
            "${PROJECT_SOURCE_DIR}/tests/integration")

target_link_libraries(entities_medical_tests PRIVATE entities_medical entities_body)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(entities_medical_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(entities_medical_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(entities_medical_tests PRIVATE "${PROJECT_SOURCE_DIR}/tests/test_main.cpp")
    target_compile_definitions(entities_medical_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(entities_medical_tests)

set_target_properties(
    entities_medical_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests/entities")

add_test(NAME medical COMMAND entities_medical_tests)
set_tests_properties(medical PROPERTIES TIMEOUT 120 LABELS "unit;entities")

add_executable(entities_medical_perf test_medical_perf.cpp)

target_include_directories(
    entities_medical_perf
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/entities/medical"
            "${PROJECT_SOURCE_DIR}/tests/integration")

target_link_libraries(entities_medical_perf PRIVATE entities_medical)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(entities_medical_perf PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(entities_medical_perf PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(entities_medical_perf PRIVATE "${PROJECT_SOURCE_DIR}/tests/test_main.cpp")
    target_compile_definitions(entities_medical_perf PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(entities_medical_perf)

set_target_properties(
    entities_medical_perf
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests/entities")

add_test(NAME medical_perf COMMAND entities_medical_perf)
set_tests_properties(medical_perf PROPERTIES TIMEOUT 180 LABELS "perf;entities")

add_dependencies(entities_medical_tests entities_medical_perf)
