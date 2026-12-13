# tests/data/loader — тесты загрузчика JSON-дефов (M2-LOAD-01) и hot reload
# (M2-DATA-03).
#
# Зона: tests/data/loader/** (AGENTS.md §2). Файл подключается автоматически
# через tests/CMakeLists.txt (GLOB tests/*/*/CMakeLists.txt); корневой CMake и
# tests/CMakeLists.txt не трогаются.
#
# Фреймворк выбирается так же, как в tests/CMakeLists.txt: системный или
# скачанный Catch2, иначе встроенный mini-раннер.
#
# NEON_PROJECT_SOURCE_DIR нужен тестам, чтобы находить data/** относительно
# корня репозитория (ctest может запускаться из любого каталога).
# NEON_LOADER_FIXTURES — корень фикстур этой зоны.

add_executable(data_loader_tests test_def_loader.cpp test_hot_reload.cpp)

target_include_directories(
    data_loader_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/data/loader"
            "${PROJECT_SOURCE_DIR}/src/data/registry"
            "${PROJECT_SOURCE_DIR}/src/data/tags")

target_link_libraries(data_loader_tests PRIVATE data_loader)

target_compile_definitions(
    data_loader_tests
    PRIVATE NEON_PROJECT_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
            NEON_LOADER_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(data_loader_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(data_loader_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(data_loader_tests PRIVATE test_main.cpp)
    target_include_directories(data_loader_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(data_loader_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(data_loader_tests)

set_target_properties(
    data_loader_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests/data")

add_test(NAME data_loader COMMAND data_loader_tests)
set_tests_properties(data_loader PROPERTIES TIMEOUT 120 LABELS "unit;data")
