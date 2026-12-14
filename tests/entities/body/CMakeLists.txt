# tests/entities/body — тесты задач M5-BODY-01 и M43-BODY-01 (тело, раны, шрамы).
#
# Зона: tests/entities/body/** (AGENTS.md §2). Подключается автоматически из
# tests/CMakeLists.txt (GLOB tests/*/*/CMakeLists.txt), общий каркас не
# трогается. Фреймворк выбирается так же, как в tests/CMakeLists.txt:
# системный/скачанный Catch2, иначе встроенный mini-раннер.
#
# Собирать: cmake --build build/tasks/M43-BODY-01 --target entities_body_tests
# Тест:     ctest --test-dir build/tasks/M43-BODY-01 -R body

add_executable(entities_body_tests test_body.cpp test_scars.cpp)

target_include_directories(
    entities_body_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/entities/body"
            "${PROJECT_SOURCE_DIR}/tests/integration")

# core/data приходят транзитивно из entities_body; дублировать их в link line
# не нужно (ld иначе предупреждает о duplicate libraries).
target_link_libraries(entities_body_tests PRIVATE entities_body)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(entities_body_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(entities_body_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(entities_body_tests PRIVATE "${PROJECT_SOURCE_DIR}/tests/test_main.cpp")
    target_compile_definitions(entities_body_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(entities_body_tests)

set_target_properties(
    entities_body_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests/entities")

add_test(NAME entities_body COMMAND entities_body_tests)
set_tests_properties(entities_body PROPERTIES TIMEOUT 120 LABELS "unit;entities")
