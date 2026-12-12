# Цель модуля «world» (T0.9): собирается отдельно от остальных зон.
#
# Зона файла: src/world/** (AGENTS.md §2). Корневой CMakeLists.txt
# подключает этот файл автоматически (file(GLOB src/*/CMakeLists.txt)).
#
# Собирать: cmake --build build/debug --target world
# Видимые заголовки: include/contracts/** и EnTT (neon_deps).
# Межмодульные включения из src/<module>/** запрещены (AGENTS.md §2).

add_library(world STATIC world.cpp)

target_include_directories(
    world
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts" "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(world PUBLIC neon_deps)

neon_set_warnings(world)

set_target_properties(world PROPERTIES FOLDER "modules")

include("${PROJECT_SOURCE_DIR}/cmake/NeonDepthsModule.cmake")
neon_add_module_subdirs(world)
