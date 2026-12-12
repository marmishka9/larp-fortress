# tests/modding/mods — тесты загрузчика JSON-модов (M10-MODS-01).
#
# Зона: tests/modding/mods/** (AGENTS.md §2). Файл подключается автоматически
# через tests/CMakeLists.txt (GLOB tests/*/*/CMakeLists.txt); корневой CMake и
# tests/CMakeLists.txt не трогаются.
#
# Фреймворк выбирается так же, как в tests/CMakeLists.txt: системный или
# скачанный Catch2, иначе встроенный mini-раннер.
#
# NEON_MODS_FIXTURES — корень фикстур этой зоны.
#
# Собирать: cmake --build build/tasks/M10-MODS-01 --target modding_mods_tests
# Тест:     ctest --test-dir build/tasks/M10-MODS-01 -R modding_mods

add_executable(modding_mods_tests test_mod_loader.cpp)

target_include_directories(
    modding_mods_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/modding/mods"
            "${PROJECT_SOURCE_DIR}/src/data/registry"
            "${PROJECT_SOURCE_DIR}/src/data/tags")

target_link_libraries(modding_mods_tests PRIVATE modding_mods)

target_compile_definitions(modding_mods_tests
                           PRIVATE NEON_MODS_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(modding_mods_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(modding_mods_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(modding_mods_tests PRIVATE "${PROJECT_SOURCE_DIR}/tests/test_main.cpp")
    target_include_directories(modding_mods_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(modding_mods_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(modding_mods_tests)

set_target_properties(
    modding_mods_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests/modding")

add_test(NAME modding_mods COMMAND modding_mods_tests)
set_tests_properties(modding_mods PROPERTIES TIMEOUT 120 LABELS "unit;modding")
