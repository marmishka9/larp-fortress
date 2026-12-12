# tests/core/time — тесты тика, календаря и скоростей (M1-TIME-01).
#
# Зона: tests/core/time/** (AGENTS.md §2). tests/CMakeLists.txt подключает
# этот файл автоматически (GLOB tests/*/*/CMakeLists.txt).
#
# Фреймворк выбирается тем же способом, что и в tests/CMakeLists.txt:
# системный/скачанный Catch2, иначе встроенный mini-раннер.

add_executable(core_time_tests test_time.cpp)

target_include_directories(
    core_time_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include" "${PROJECT_SOURCE_DIR}/src/core/time")

target_link_libraries(core_time_tests PRIVATE core_time)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(core_time_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(core_time_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(core_time_tests PRIVATE "${PROJECT_SOURCE_DIR}/tests/test_main.cpp")
    target_include_directories(core_time_tests PRIVATE "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(core_time_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(core_time_tests)

set_target_properties(
    core_time_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests/core")

add_test(NAME core_time COMMAND core_time_tests)
set_tests_properties(core_time PROPERTIES TIMEOUT 120 LABELS "unit;core")
