# tests/industry/fluids — тесты труб/давления/потока (M6-FLUIDS-01).
#
# Зона: tests/industry/fluids/** (AGENTS.md §2). Подключается автоматически из
# tests/CMakeLists.txt (GLOB tests/*/*/CMakeLists.txt), общий каркас не
# трогается. Фреймворк выбирается так же, как в tests/CMakeLists.txt:
# системный/скачанный Catch2, иначе встроенный mini-раннер.
#
# Собирать: cmake --build build/tasks/M6-FLUIDS-01 --target industry_fluids_tests
# Тест:     ctest --test-dir build/tasks/M6-FLUIDS-01 -R industry_fluids

add_executable(industry_fluids_tests test_fluids.cpp)

target_include_directories(
    industry_fluids_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/industry/fluids"
            "${PROJECT_SOURCE_DIR}/tests/integration")

# industry/core/data приходят транзитивно из industry_fluids.
target_link_libraries(industry_fluids_tests PRIVATE industry_fluids)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(industry_fluids_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(industry_fluids_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(industry_fluids_tests PRIVATE "${PROJECT_SOURCE_DIR}/tests/test_main.cpp")
    target_compile_definitions(industry_fluids_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(industry_fluids_tests)

set_target_properties(
    industry_fluids_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests/industry")

add_test(NAME industry_fluids COMMAND industry_fluids_tests)
set_tests_properties(industry_fluids PROPERTIES TIMEOUT 120 LABELS "unit;industry;perf")
