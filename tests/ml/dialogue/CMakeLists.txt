# tests/ml/dialogue — тесты задачи M10-ML-04 (зона tests/ml/dialogue/**).
#
# Цель ml_dialogue_tests собирается отдельно и регистрируется в CTest как
# `ml_dialogue`, чтобы `ctest -R ml_dialogue` запускал именно эту зону.
# Сеть не используется: MlClient подменяется фейком в тесте, cpp-httplib не
# подключается.
#
# Собирать: cmake --build build/tasks/M10-ML-04 --target ml_dialogue ml_dialogue_tests -j
# Тест:     ctest --test-dir build/tasks/M10-ML-04 -R ml_dialogue --output-on-failure

add_executable(ml_dialogue_tests test_dialogue_service.cpp test_ml_config.cpp)

# dialogue_service.hpp — публичный заголовок зоны src/ml/dialogue/**;
# ml_config.hpp — общие хелперы нормализации зоны src/ml/**.
target_include_directories(
    ml_dialogue_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include" "${PROJECT_SOURCE_DIR}/src/ml/dialogue"
            "${PROJECT_SOURCE_DIR}/src/ml")

target_link_libraries(ml_dialogue_tests PRIVATE ml_dialogue)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(ml_dialogue_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(ml_dialogue_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(ml_dialogue_tests PRIVATE test_main.cpp)
    target_include_directories(ml_dialogue_tests PRIVATE "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(ml_dialogue_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(ml_dialogue_tests)

set_target_properties(
    ml_dialogue_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME ml_dialogue COMMAND ml_dialogue_tests)
set_tests_properties(ml_dialogue PROPERTIES TIMEOUT 120 LABELS "unit;ml")
