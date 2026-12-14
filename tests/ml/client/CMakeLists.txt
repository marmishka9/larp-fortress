# tests/ml/client — тесты задачи M10-ML-01 (зона tests/ml/client/**).
#
# Цель ml_client_tests собирается отдельно и регистрируется в CTest как
# `ml_client`, чтобы `ctest -R ml_client` запускал именно эту зону.
# Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии,
# иначе встроенный mini-раннер (tests/integration/mini_test.hpp).
#
# Собирать: cmake --build build/tasks/M10-ML-01 --target ml_client ml_client_tests -j
# Тест:     ctest --test-dir build/tasks/M10-ML-01 -R ml_client --output-on-failure

add_executable(ml_client_tests test_http_ml_client.cpp test_offline_fallback.cpp)

# http_ml_client.hpp — приватный заголовок зоны (публичный API контракта —
# только include/contracts/**), поэтому путь добавляется явно. test_offline_fallback.cpp
# дополнительно проверяет DialogueService против реального HttpMlClient.
target_include_directories(
    ml_client_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include" "${PROJECT_SOURCE_DIR}/src/ml/client"
            "${PROJECT_SOURCE_DIR}/src/ml/dialogue" "${PROJECT_SOURCE_DIR}/src/ml")

target_link_libraries(ml_client_tests PRIVATE ml_client ml_dialogue)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(ml_client_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(ml_client_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(ml_client_tests PRIVATE test_main.cpp)
    target_include_directories(ml_client_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(ml_client_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

# httplib::Server в мок-сервере теста (header-only, ADR-0015). ml_client уже
# линкует httplib PUBLIC, явная зависимость — для читаемости.
if(TARGET httplib::httplib)
    target_link_libraries(ml_client_tests PRIVATE httplib::httplib)
elseif(TARGET httplib)
    target_link_libraries(ml_client_tests PRIVATE httplib)
endif()

neon_set_warnings(ml_client_tests)

set_target_properties(
    ml_client_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME ml_client COMMAND ml_client_tests)
set_tests_properties(ml_client PROPERTIES TIMEOUT 120 LABELS "unit;ml")
