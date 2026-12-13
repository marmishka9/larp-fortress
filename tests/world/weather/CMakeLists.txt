# tests/world/weather — тесты погоды (M9-WEATHER-01).
#
# Зона: tests/world/weather/** (AGENTS.md §2). Подключается автоматически из
# tests/CMakeLists.txt (GLOB tests/*/*/CMakeLists.txt), общий каркас не
# трогается. Фреймворк выбирается так же, как в tests/CMakeLists.txt:
# системный/скачанный Catch2, иначе встроенный mini-раннер.
#
# `world_weather` линкуется явно; `world` не нужен — погода не работает с
# World/Tile (её API читают другие системы через weather.hpp).
#
# Собирать: cmake --build build/tasks/M9-WEATHER-01 --target world_weather_tests
# Тест:     ctest --test-dir build/tasks/M9-WEATHER-01 -R weather

add_executable(world_weather_tests test_weather.cpp)

target_include_directories(
    world_weather_tests
    PRIVATE "${PROJECT_SOURCE_DIR}/include" "${PROJECT_SOURCE_DIR}/src/world/weather"
            "${PROJECT_SOURCE_DIR}/tests/integration")

target_link_libraries(world_weather_tests PRIVATE world_weather)

if(NEON_TESTS_USE_CATCH2)
    target_link_libraries(world_weather_tests PRIVATE Catch2::Catch2WithMain)
    target_compile_definitions(world_weather_tests PRIVATE NEON_TESTS_USE_CATCH2=1)
else()
    target_sources(world_weather_tests PRIVATE test_main.cpp)
    target_compile_definitions(world_weather_tests PRIVATE NEON_TESTS_MINI_RUNNER=1)
endif()

neon_set_warnings(world_weather_tests)

set_target_properties(
    world_weather_tests
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests/world")

add_test(NAME weather COMMAND world_weather_tests)
set_tests_properties(weather PROPERTIES TIMEOUT 180 LABELS "unit;world;perf")

# --- перф-тест M9-WEATHER-01 ----------------------------------------------
# 10k тиков < 5 мс Debug. Отдельный main без Catch2, чтобы бюджет проверялся и
# при fallback-раннере. Зависимость гарантирует, что сборка world_weather_tests
# собирает и перф-бинарник (иначе `ctest -R weather` упал бы без него).
add_executable(world_weather_perf weather_perf.cpp)

target_include_directories(world_weather_perf
                           PRIVATE "${PROJECT_SOURCE_DIR}/include"
                                   "${PROJECT_SOURCE_DIR}/src/world/weather")

target_link_libraries(world_weather_perf PRIVATE world_weather)

neon_set_warnings(world_weather_perf)

set_target_properties(
    world_weather_perf
    PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
               FOLDER "tests/world")

add_test(NAME weather_perf COMMAND world_weather_perf)
set_tests_properties(weather_perf PROPERTIES TIMEOUT 120 LABELS "bench;world;perf")

add_dependencies(world_weather_tests world_weather_perf)
