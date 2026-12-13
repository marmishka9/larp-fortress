# tests/combat/threat — тесты задачи M7-THREAT-02 (зона tests/combat/threat/**).
#
# Цель combat_threat_tests собирается отдельно и регистрируется в CTest как
# `combat_threat`, чтобы `ctest -R combat_threat` запускал именно эту зону.
# tests/CMakeLists.txt подключает этот файл автоматически через glob
# `tests/*/*/CMakeLists.txt`; общий файл не трогается.
# Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии,
# иначе встроенный mini-раннер (tests/integration/mini_test.hpp).

add_executable(combat_threat_tests
    test_threat.cpp
    test_threat_perf.cpp)

# threat.hpp — публичный заголовок подзоны; он не входит в include/contracts,
# поэтому путь добавляется явно.
target_include_directories(
    combat_threat_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include" "${PROJECT_SOURCE_DIR}/src/combat/threat")

target_link_libraries(combat_threat_tests PRIVATE combat_threat)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(combat_threat_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(combat_threat_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(combat_threat_tests PRIVATE test_main.cpp)
    target_include_directories(combat_threat_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(combat_threat_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(combat_threat_tests)

set_target_properties(
    combat_threat_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME combat_threat COMMAND combat_threat_tests)
set_tests_properties(combat_threat PROPERTIES TIMEOUT 180 LABELS "unit;combat")
