# tests/save/world — тесты задачи M3-SAVE-01 (зона tests/save/world/**).
#
# Цель save_world_tests собирается отдельно и регистрируется в CTest как
# `save_world`, чтобы `ctest -R save_world` запускал именно эту зону.
# Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии,
# иначе встроенный mini-раннер (tests/integration/mini_test.hpp).
#
# Тест линкует только цель save_world: её PUBLIC include-каталог отдаёт
# "world_serializer.hpp", а PUBLIC-зависимости — контракты и world/core.

add_executable(save_world_tests test_world_serializer.cpp)

target_include_directories(save_world_tests PRIVATE "${PROJECT_SOURCE_DIR}/include")

target_link_libraries(save_world_tests PRIVATE save_world)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(save_world_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(save_world_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(save_world_tests PRIVATE test_main.cpp)
    target_include_directories(save_world_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(save_world_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(save_world_tests)

set_target_properties(
    save_world_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME save_world COMMAND save_world_tests)
set_tests_properties(save_world PROPERTIES TIMEOUT 180 LABELS "unit;save")
