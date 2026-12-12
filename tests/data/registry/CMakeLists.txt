# tests/data/registry — тесты RegistryStore и Registry view (M2-REG-01).
#
# Зона: tests/data/registry/** (AGENTS.md §2). Файл подключается автоматически
# через tests/CMakeLists.txt (GLOB tests/*/*/CMakeLists.txt).
#
# Фреймворк выбирается так же, как в tests/CMakeLists.txt: системный или
# скачанный Catch2, иначе встроенный mini-раннер.
#
# Собирать: cmake --build build/tasks/M2-REG-01 --target data_registry_tests
# Тест:     ctest --test-dir build/tasks/M2-REG-01 -R data_registry

add_executable(data_registry_tests test_registry.cpp)

target_include_directories(
    data_registry_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/data/registry")

target_link_libraries(data_registry_tests PRIVATE data_registry)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(data_registry_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(data_registry_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(data_registry_tests PRIVATE "${PROJECT_SOURCE_DIR}/tests/test_main.cpp")
    target_include_directories(data_registry_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(data_registry_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(data_registry_tests)

set_target_properties(
    data_registry_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests/data")

add_test(NAME data_registry COMMAND data_registry_tests)
set_tests_properties(data_registry PROPERTIES TIMEOUT 120 LABELS "unit;data")
