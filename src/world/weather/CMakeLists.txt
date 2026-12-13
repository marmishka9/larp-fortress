# Цель world_weather (M9-WEATHER-01): сезоны, ветер, осадки и температура.
#
# Зона файла: src/world/weather/** (AGENTS.md §2). Родительский
# src/world/CMakeLists.txt подключает подкаталог через neon_add_module_subdirs()
# и линкует цель в `world`, поэтому общий файл не трогается.
#
# Зависимости: core (Tick, Vec2f, Rng, kBaseTickHz) и neon_deps (EnTT из
# contracts/core.hpp). `world` в target_link_libraries НЕ линкуем: `world`
# агрегирует world_weather, обратная ссылка дала бы цикл (как у world_fire и
# world_gas). Тест линкует `world_weather world`.
#
# Собирать: cmake --build build/tasks/M9-WEATHER-01 --target world_weather

add_library(world_weather STATIC weather.cpp)

target_include_directories(
    world_weather
    PUBLIC "${PROJECT_SOURCE_DIR}/include" "${CMAKE_CURRENT_SOURCE_DIR}"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts")

target_link_libraries(world_weather PUBLIC core neon_deps)

neon_set_warnings(world_weather)

set_target_properties(world_weather PROPERTIES FOLDER "modules/world")
