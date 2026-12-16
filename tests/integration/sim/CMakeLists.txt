# tests/integration/sim — soak-прогон стека жителя (M46-TEST-01).
#
# Зона: tests/integration/sim/** (tester, AGENTS.md §2). Файл подключается
# автоматически из tests/CMakeLists.txt (GLOB `tests/*/*/CMakeLists.txt`),
# корневой CMake и общий тестовый каркас не трогаются.
#
# Цель `tests_sim_integration` проверяет совместную работу sim-подсистем на
# длинном окне (несколько игровых дней): потребности, эмоции, тело/кровь,
# навыки, отношения, семья. Это не дубль tests/perf: перф-тест меряет бюджет
# короткого окна, а здесь проверяются инварианты состояния во времени и
# отсутствие скрытого общего состояния между экземплярами.
#
# Собирать: cmake --build build/debug --target tests_sim_integration
# Тест:     ctest --test-dir build/debug -R sim_integration --output-on-failure
#
# Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии,
# иначе встроенный mini-раннер (tests/integration/mini_test.hpp).

add_executable(tests_sim_integration test_resident_soak.cpp)

target_include_directories(
    tests_sim_integration
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/core/rng"
            "${PROJECT_SOURCE_DIR}/src/core/time"
            "${PROJECT_SOURCE_DIR}/src/sim/needs"
            "${PROJECT_SOURCE_DIR}/src/sim/mood"
            "${PROJECT_SOURCE_DIR}/src/sim/relations"
            "${PROJECT_SOURCE_DIR}/src/sim/skills"
            "${PROJECT_SOURCE_DIR}/src/sim/family"
            "${PROJECT_SOURCE_DIR}/src/entities/body"
            "${PROJECT_SOURCE_DIR}/tests/integration")

target_link_libraries(
    tests_sim_integration
    PRIVATE sim_needs sim_family entities_body core core_rng core_time)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(tests_sim_integration PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(tests_sim_integration PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(tests_sim_integration PRIVATE "${PROJECT_SOURCE_DIR}/tests/test_main.cpp")
    target_compile_definitions(tests_sim_integration PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(tests_sim_integration)

set_target_properties(
    tests_sim_integration
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests/integration")

# TIMEOUT — только аварийный предохранитель: собственный бюджет soak
# (std::clock на игровой день, Debug <= 8 s, ASAN <= 40 s) проверяется внутри
# теста и падает с внятной причиной раньше, чем ctest убьёт процесс.
add_test(NAME sim_integration COMMAND tests_sim_integration)
set_tests_properties(sim_integration PROPERTIES TIMEOUT 120
                                                      LABELS "integration;sim;soak")

# `--target tests` собирает весь набор, включая этот soak.
if(TARGET tests)
    add_dependencies(tests tests_sim_integration)
endif()
