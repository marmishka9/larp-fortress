# Цель sim_food (M5-FOOD-01, M28-FOOD-02): склад еды, блюда, столовая, приём
# пищи и модель грядки (crop.cpp).
#
# Зона файлов: src/sim/food/** (AGENTS.md §2). src/sim/CMakeLists.txt подключает
# этот файл автоматически (neon_add_module_subdirs) и линкует sim_food в модуль
# sim; отдельная цель позволяет собирать зону, не трогая src/sim/sim.cpp и
# чужие подзоны.
#
# Собирать: cmake --build build/tasks/M5-FOOD-01 --target sim_food
#
# Зависимости: core (DefId/EntityId) и neon_deps (EnTT через contracts/core.hpp).
# Заголовки sim.hpp/data.hpp видны через include/contracts/**; sim_needs не
# линкуется: пересчёт Hunger 0..100 <-> байт 0..255 сделан локально, чтобы зона
# не зависела от кода другой подзоны.

add_library(sim_food STATIC food.cpp crop.cpp)

target_include_directories(
    sim_food
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts" "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(sim_food PUBLIC core neon_deps)

neon_set_warnings(sim_food)

set_target_properties(sim_food PROPERTIES FOLDER "modules/sim")
