# tests/data/tags — тесты TagTable и TagIndex (M2-TAGS-01/02).
#
# Зона: tests/data/tags/** (AGENTS.md §2). Файл подключается автоматически
# через tests/CMakeLists.txt (`tests/*/*/CMakeLists.txt`); корневой CMake и
# tests/CMakeLists.txt не трогаются.
#
# Фреймворк выбирается так же, как в tests/CMakeLists.txt: системный или
# скачанный Catch2, иначе встроенный mini-раннер.

add_executable(data_tags_tests test_tag_table.cpp test_tag_index.cpp)

target_include_directories(
    data_tags_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include" "${PROJECT_SOURCE_DIR}/src/data/tags")

target_link_libraries(data_tags_tests PRIVATE data_tags)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(data_tags_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(data_tags_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(data_tags_tests PRIVATE "${PROJECT_SOURCE_DIR}/tests/test_main.cpp")
    target_include_directories(data_tags_tests PRIVATE "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(data_tags_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(data_tags_tests)

set_target_properties(
    data_tags_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME data_tags COMMAND data_tags_tests)
set_tests_properties(data_tags PROPERTIES TIMEOUT 120 LABELS "unit;data")
