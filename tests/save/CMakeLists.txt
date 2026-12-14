# tests/save — тесты задачи M3-SAVE-02 (зона tests/save/**).
#
# Цель save_tests собирается отдельно и регистрируется в CTest как `save`,
# чтобы `ctest -R save` запускал эту зону (а `-R save_world` — подзону мира).
# Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии,
# иначе встроенный mini-раннер (tests/integration/mini_test.hpp).
#
# Тест линкует только цель save: её PUBLIC include-каталоги отдают "save.hpp"
# и "contracts/save.hpp", PUBLIC-зависимости — core, EnTT и Threads.

add_executable(save_tests test_save.cpp test_archive_helpers.cpp)

find_package(Threads REQUIRED)

target_include_directories(save_tests PRIVATE "${PROJECT_SOURCE_DIR}/include")

target_link_libraries(save_tests PRIVATE save Threads::Threads)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(save_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(save_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(save_tests PRIVATE test_main.cpp)
    target_include_directories(save_tests PRIVATE "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(save_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(save_tests)

set_target_properties(
    save_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests/save")

add_test(NAME save COMMAND save_tests)
set_tests_properties(save PROPERTIES TIMEOUT 180 LABELS "unit;save")
