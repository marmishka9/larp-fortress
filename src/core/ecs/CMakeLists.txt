# Цель core_ecs (M1-ECS-01): обёртка EnTT + горячие пулы.
#
# Зона файла: src/core/ecs/** (AGENTS.md §2). Подключается автоматически из
# src/core/CMakeLists.txt через neon_add_module_subdirs(core).
#
# Собирать: cmake --build build/tasks/M1-ECS-01 --target core_ecs
# Видимые заголовки: include/contracts/** и EnTT (neon_deps).
# Межмодульные включения из src/<module>/** запрещены; ENTT приходит как
# header-only зависимость через neon_deps.

add_library(core_ecs STATIC ecs.cpp)

target_include_directories(
    core_ecs
    PUBLIC "${PROJECT_SOURCE_DIR}/include"
    PRIVATE "${PROJECT_SOURCE_DIR}/include/contracts" "${CMAKE_CURRENT_SOURCE_DIR}")

target_link_libraries(core_ecs PUBLIC neon_deps)

neon_set_warnings(core_ecs)

set_target_properties(core_ecs PROPERTIES FOLDER "modules/core")
