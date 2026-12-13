# tests/ml/classify — тесты задач M10-ML-02/M10-ML-03 (зона tests/ml/classify/**).
#
# Цель ml_classify_tests собирается отдельно и регистрируется в CTest как
# `ml_classify`, чтобы `ctest -R ml_classify` запускал именно эту зону.
# Сеть не используется: MlClient подменяется фейком в тесте, cpp-httplib не
# подключается. Роутер команд покрыт test_command_router.cpp (в т.ч. чистый
# путь route_command() вообще без MlClient).
#
# Собирать: cmake --build build/tasks/M10-ML-03 --target ml_classify ml_classify_tests -j
# Тест:     ctest --test-dir build/tasks/M10-ML-03 -R ml_classify --output-on-failure

add_executable(ml_classify_tests test_intent_classifier.cpp test_command_router.cpp)

# intent_classifier.hpp/command_router.hpp — публичные заголовки зоны
# src/ml/classify/**.
target_include_directories(
    ml_classify_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include" "${PROJECT_SOURCE_DIR}/src/ml/classify")

target_link_libraries(ml_classify_tests PRIVATE ml_classify)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(ml_classify_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(ml_classify_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(ml_classify_tests PRIVATE test_main.cpp)
    target_include_directories(ml_classify_tests PRIVATE "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(ml_classify_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(ml_classify_tests)

set_target_properties(
    ml_classify_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME ml_classify COMMAND ml_classify_tests)
set_tests_properties(ml_classify PROPERTIES TIMEOUT 120 LABELS "unit;ml")
