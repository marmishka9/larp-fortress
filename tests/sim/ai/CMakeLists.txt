# tests/sim/ai — тесты задачи M5-AI-01 (зона tests/sim/ai/**).
#
# Цель sim_ai_tests собирается отдельно и регистрируется в CTest как `sim_ai`,
# чтобы `ctest -R sim_ai` запускал именно эту зону.
# Фреймворк выбирается так же, как в tests/CMakeLists.txt: Catch2 при наличии,
# иначе встроенный mini-раннер (tests/integration/mini_test.hpp).
#
# `world` нужен тестам plan_path: PathService создаёт PathSearch, который
# хранит World, а реализация World::~World/World::chunk лежит в цели world.
# sim_ai линкует только world_path (фабрику поиска), поэтому World
# подключается здесь явно.

add_executable(sim_ai_tests
    test_utility_ai.cpp
    test_schedule.cpp
    test_perf.cpp)

# Заголовки зоны (utility_ai.hpp/schedule.hpp/ai_types.hpp) плюс приватные
# заголовки подзон sim, к которым обращаются тесты.
target_include_directories(
    sim_ai_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include"
            "${PROJECT_SOURCE_DIR}/src/sim/ai"
            "${PROJECT_SOURCE_DIR}/src/sim/needs"
            "${PROJECT_SOURCE_DIR}/src/sim/mood"
            "${PROJECT_SOURCE_DIR}/src/sim/jobs"
            "${PROJECT_SOURCE_DIR}/src/sim/relations"
            "${PROJECT_SOURCE_DIR}/src/world/path")

target_link_libraries(sim_ai_tests PRIVATE sim_ai world)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(sim_ai_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(sim_ai_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(sim_ai_tests PRIVATE test_main.cpp)
    target_include_directories(sim_ai_tests PRIVATE
                               "${PROJECT_SOURCE_DIR}/tests/integration")
    target_compile_definitions(sim_ai_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(sim_ai_tests)

set_target_properties(
    sim_ai_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests")

add_test(NAME sim_ai COMMAND sim_ai_tests)
set_tests_properties(sim_ai PROPERTIES TIMEOUT 180 LABELS "unit;sim;perf")
