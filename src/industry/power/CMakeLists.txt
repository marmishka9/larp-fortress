# Цель industry_power (M6-POWER-01): энергосеть.
#
# Зона файла: src/industry/power/** (AGENTS.md §2). Подключается автоматически
# из src/industry/CMakeLists.txt через neon_add_module_subdirs(industry).
#
# Собирать: cmake --build build/tasks/M6-POWER-01 --target industry_power
# Видимые заголовки: include/contracts/** и EnTT (neon_deps).
# Межмодульные включения — только include/contracts/**, не src/<module>/**.

add_library(industry_power STATIC power_grid.cpp power_system.cpp)

target_include_directories(
    industry_power
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts" "${CMAKE_CURRENT_SOURCE_DIR}")

# industry нужен для символов контракта (PowerNode/PowerGrid/Machine).
# Цикл industry <-> industry_power допустим для STATIC-библиотек: модульная
# библиотека агрегирует свои субмодули (cmake/NeonDepthsModule.cmake).
target_link_libraries(industry_power PUBLIC neon_deps PRIVATE core data)

neon_set_warnings(industry_power)

set_target_properties(industry_power PROPERTIES FOLDER "modules/industry")
