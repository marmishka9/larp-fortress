# tests/ui_bridge — тесты задачи M10-UI-BRIDGE-01 (зона tests/ui_bridge/**).
#
# Цель ui_bridge_tests собирается отдельно и регистрируется в CTest как
# `ui_bridge`, чтобы `ctest -R ui_bridge` запускал именно эту зону.
# Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии,
# иначе встроенный mini-раннер (tests/integration/mini_test.hpp).
#
# Собирать: cmake --build build/tasks/M10-UI-BRIDGE-01 --target ui_bridge ui_bridge_tests -j 2
# Тест:     ctest --test-dir build/tasks/M10-UI-BRIDGE-01 -R ui_bridge --output-on-failure

add_executable(ui_bridge_tests test_sim_api.cpp)

# ui_bridge.hpp — заголовок зоны (публичный API контракта — только
# include/contracts/**), поэтому путь добавляется явно.
target_include_directories(
    ui_bridge_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include" "${PROJECT_SOURCE_DIR}/src/ui_bridge")

target_link_libraries(ui_bridge_tests PRIVATE ui_bridge)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(ui_bridge_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(ui_bridge_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(ui_bridge_tests PRIVATE "${PROJECT_SOURCE_DIR}/tests/test_main.cpp")
    target_include_directories(ui_bridge_tests PRIVATE "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(ui_bridge_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(ui_bridge_tests)

set_target_properties(
    ui_bridge_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests/ui_bridge")

add_test(NAME ui_bridge COMMAND ui_bridge_tests)
set_tests_properties(ui_bridge PROPERTIES TIMEOUT 120 LABELS "unit;ui_bridge")
