# tests/modding/lua — тесты задачи M10-LUA-01 (зона tests/modding/lua/**).
#
# Цель modding_lua_tests собирается отдельно и регистрируется в CTest как
# `modding_lua`, чтобы `ctest -R modding_lua` запускал именно эту зону.
# Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии,
# иначе встроенный mini-раннер (tests/integration/mini_test.hpp).
#
# Собирать: cmake --build build/tasks/M10-LUA-01 --target modding_lua modding_lua_tests -j
# Тест:     ctest --test-dir build/tasks/M10-LUA-01 -R modding_lua --output-on-failure

add_executable(modding_lua_tests test_lua_mod_host.cpp)

# lua_mod_host.hpp — приватный заголовок зоны (публичный API контракта —
# только include/contracts/**), поэтому путь добавляется явно.
target_include_directories(
    modding_lua_tests PRIVATE "${PROJECT_SOURCE_DIR}/include"
                              "${PROJECT_SOURCE_DIR}/src/modding/lua")

target_link_libraries(modding_lua_tests PRIVATE modding_lua)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(modding_lua_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(modding_lua_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(modding_lua_tests PRIVATE test_main.cpp)
    target_include_directories(modding_lua_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(modding_lua_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(modding_lua_tests)

set_target_properties(
    modding_lua_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME modding_lua COMMAND modding_lua_tests)
set_tests_properties(modding_lua PROPERTIES TIMEOUT 120 LABELS "unit;modding")
